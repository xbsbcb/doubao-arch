#include "toolkit.hpp"
#include "settings.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <glib.h>
#include <stdexcept>
#include <sys/socket.h>
#include <xkbcommon/xkbcommon-keysyms.h>
namespace db {
Toolkit::Toolkit(Converter &shared,const Paths &paths):compose_(shared),speech_(paths){
    compose_.display=[this](const PanelView &view,const string &text,int cursor){
        if(!active(active_))return;
        if(!text.empty()||preedit_)active_->preedit(text,cursor);
        preedit_=!text.empty();render(view);
    };
    compose_.commit=[this](const string &value){
        if(!active(active_))return;
        if(!value.empty())active_->commit(value);
        if(preedit_)active_->preedit("",0);
        preedit_=false;render({});
    };
    compose_.onFailure=[this]{notify("拼音引擎正在恢复");};
    popup_.click=[this](int i){select(active_,i);};
    popup_.scroll=[this](int i){page(active_,i);};
}
Toolkit::~Toolkit(){
    if(active_)blur(active_,false);
    xim_.reset();bus_.reset();
}
void Toolkit::open(){
    bus_=startBus(*this);
    if(getenv("DISPLAY")){
        xim_=startXim(*this);
        if(!xim_)reconnectAt_=clockMs()+1800;
    }
}
void Toolkit::descriptors(std::vector<pollfd> &out) const {
    if(bus_)out.push_back(bus_->descriptor());
    if(xim_)out.push_back(xim_->descriptor());
    if(popup_.fd()>=0)out.push_back({popup_.fd(),POLLIN,0});
    if(speech_.fd()>=0)out.push_back({speech_.fd(),POLLIN,0});
}
bool Toolkit::dispatch(){
    if(bus_&&!bus_->dispatch())return false;
    if(xim_&&!xim_->dispatch()){
        xim_.reset();reconnectAt_=clockMs()+1800;
    }
    popup_.drain();
    if(speech_.running())receive();
    return true;
}
int64_t Toolkit::next(int64_t n)const{
    for(int64_t t:{holdAt_,noticeUntil_,reconnectAt_,compose_.expiry(),speech_.deadline})
        if(t)n=std::min(n,t);
    return n;
}
void Toolkit::tick(int64_t now){
    if(reconnectAt_&&now>=reconnectAt_){
        xim_=startXim(*this);reconnectAt_=xim_?0:now+4500;
    }
    if(!active_)return;
    if(active_->blocked){blur(active_);return;}
    if(compose_.expiry())compose_.tick(now);
    compose_.maintainTopics();
    if(holdAt_&&now>=holdAt_){holdAt_=0;talk(true);}
    if(noticeUntil_&&now>=noticeUntil_)render({});
    if(speech_.running()&&now>=speech_.deadline){
        if(!speech_.stopping)finish();
        else{clear(true);notify("听写定稿超时，请检查模型");}
    }
}
void Toolkit::render(const PanelView &v){
    noticeUntil_=0;
    if(!active(active_)||active_->panel(v)){popup_.hide();return;}
    popup_.show(v,active_->caret,active_->scale);
}
void Toolkit::notify(const string &text,int ms){
    PanelView v;v.status=text;v.busy=speech_.running();render(v);
    if(ms)noticeUntil_=clockMs()+ms;
}
void Toolkit::clear(bool send){
    speech_.close();compose_.reset();popup_.hide();
    if(send&&active_){
        if(preedit_)active_->preedit("",0);
        active_->panel({});
    }
    decimal_=preedit_=false;noticeUntil_=holdAt_=0;shift_=held_=0;
}
void Toolkit::focus(Target *t){
    if(t==active_)return;
    if(active_)blur(active_);
    if(t&&!t->blocked)active_=t;
}
void Toolkit::blur(Target *t,bool send){
    if(t!=active_)return;
    clear(send);active_=nullptr;
}
void Toolkit::reset(Target *t){if(t==active_)clear(true);}
void Toolkit::reposition(Target *t){if(active(t))popup_.reposition(t->caret);}
void Toolkit::page(Target *t,int amount){if(active(t))compose_.turnPage(amount);}
void Toolkit::select(Target *t,int index){
    if(active(t)&&(compose_.composing()||compose_.suggesting()))compose_.pickVisible(index);
}
void Toolkit::talk(bool held){
    if(!active(active_)||compose_.composing())return;
    if(speech_.running()){finish();return;}
    auto hints=compose_.voiceHints();
    compose_.dismiss();
    if(!speech_.start(held,hints)){notify("语音输入启动失败");return;}
    notify("正在打开麦克风…",0);
}
void Toolkit::finish(){
    if(!speech_.running()||speech_.stopping)return;
    if(!speech_.finish()){speech_.close();notify("语音已中断");return;}
    showVoice();
}
void Toolkit::showVoice(){
    PanelView v;v.hold=speech_.hold;v.level=speech_.level;v.seconds=speech_.seconds;
    v.preview=speech_.preview;v.draft=speech_.draft;v.busy=speech_.stopping;render(v);
}
void Toolkit::receive(){
    if(!active(active_)){speech_.close();return;}
    std::array<char,17000> b{};
    auto n=recv(speech_.fd(),b.data(),b.size()-1,MSG_DONTWAIT|MSG_TRUNC);
    if(n<0&&(errno==EAGAIN||errno==EINTR))return;
    if(n<=0||n>=ssize_t(b.size())||!g_utf8_validate(b.data()+1,n-1,nullptr)){
        clear(true);notify("语音已中断");return;
    }
    string text(b.data()+1,n-1);
    if(*b.data()=='E'||*b.data()=='F'){
        if(preedit_){active_->preedit("",0);preedit_=false;}
        speech_.close();render({});
        if(b[0]=='E')notify(text,2100);
        else if(text.empty())notify("没有听清，请再试一次",1600);
        else{active_->commit(text);compose_.remember(text);}
    }else if(b[0]=='D'||b[0]=='B'){
        if(b[0]=='B'){
            if(preedit_){active_->preedit("",0);preedit_=false;}
            speech_.draft.clear();
        }
        if(!text.empty()){active_->commit(text);compose_.remember(text);}
    }else if(b[0]=='T'){
        if(preedit_){active_->preedit("",0);preedit_=false;}
        speech_.close();render({});
    }else if(b[0]=='S'){
        speech_.draining();showVoice();
    }else if(!speech_.stopping){
        if(b[0]=='L')sscanf(text.c_str(),"%d %d",&speech_.seconds,&speech_.level);
        if(b[0]=='R'){
            speech_.inlineText=text=="inline"&&active_->supportsInline();
            speech_.preview=text=="preview"||(text=="inline"&&!speech_.inlineText);
        }
        if(b[0]=='P'){
            speech_.draft=text;
            if(speech_.inlineText){
                active_->preedit(text,int(text.size()));preedit_=!text.empty();
                if(getenv("DOUBAO_ARCH_TEST_EVENTS"))fprintf(stderr,"inline preedit bytes=%zu\n",text.size());
            }
            if(getenv("DOUBAO_ARCH_TEST_EVENTS"))fprintf(stderr,"local preview bytes=%zu\n",text.size());
        }
        showVoice();
    }
}
bool Toolkit::key(Target *t,xkb_keysym_t sym,unsigned state,bool up){
    if(!active(t)||!sym)return false;
    const auto &cfg=settings();
    unsigned mods=(state&77)|((state&(1u<<26))?64:0);
    const bool shift=cfg.languageTap(sym);
    auto toggle=[&]{
        if(compose_.composing())compose_.literal();
        compose_.forget();
        if(speech_.running())clear(true);
        t->english=!t->english;
        notify(t->english?"英文  ·  ABC":"中文  ·  豆包",750);
    };
    if(up){
        if(held_&&(sym==held_||cfg.hold.released(sym))){
            held_=0;holdAt_=0;
            if(speech_.running()&&speech_.hold){finish();return true;}
        }else if(shift_==sym&&shift){
            shift_=0;
            if(compose_.composing()){
                compose_.literal();if(sym==XKB_KEY_Shift_L)t->english=true;
            }else if(!speech_.running())toggle();
            return true;
        }
        return false;
    }
    compose_.cancelPending();holdAt_=0;
    if(!shift)shift_=0;
    if(shift&&!(mods&76)){shift_=sym;return false;}
    if((sym==XKB_KEY_Escape||cfg.cancel.matches(sym,mods))&&
       (speech_.running()||compose_.composing()||compose_.suggesting())){
        clear(true);return true;
    }
    if(cfg.language.matches(sym,mods)){toggle();return true;}
    if(cfg.hold.matches(sym,mods)&&!compose_.composing()&&!speech_.running()){
        held_=sym;holdAt_=clockMs()+cfg.delay;
        return !cfg.hold.onlyModifier();
    }
    if(cfg.toggle.matches(sym,mods)&&!compose_.composing()){
        if(!(state&(1u<<31)))talk(false);
        return true;
    }
    if(compose_.composing()||compose_.suggesting()){
        const bool prev=cfg.previous.matches(sym,mods);
        if(prev||cfg.next.matches(sym,mods)){compose_.turnPage(prev?-1:1);return true;}
    }
    if((sym>=XKB_KEY_Shift_L&&sym<=XKB_KEY_Hyper_R)||sym==XKB_KEY_ISO_Level3_Shift||
       sym==XKB_KEY_Num_Lock||sym==XKB_KEY_Mode_switch)return false;
    if(speech_.running())clear(true);
    if(t->english||(mods&76)||(state&2)){compose_.forget();return false;}
    if(noticeUntil_)render({});
    bool consumed=compose_.press(sym,decimal_);
    decimal_=sym>=XKB_KEY_0&&sym<=XKB_KEY_9&&!consumed;
    return consumed;
}
}
