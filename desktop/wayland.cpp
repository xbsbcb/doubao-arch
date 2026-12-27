#include "wayland.hpp"
#include "paint.hpp"
#include "settings.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <poll.h>
#include <systemd/sd-daemon.h>
#include <glib.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace db {
static volatile sig_atomic_t ending=0;
static volatile sig_atomic_t childExited=0;
static void reapLater(int){childExited=1;}
static void stop(int){ending=1;}
static bool modifier(xkb_keysym_t sym){
    return (sym>=XKB_KEY_Shift_L&&sym<=XKB_KEY_Hyper_R)||
        sym==XKB_KEY_ISO_Level3_Shift||sym==XKB_KEY_Num_Lock||sym==XKB_KEY_Mode_switch;
}
Session::Session(string root):paths_(std::move(root)),converter_(paths_),dictation_(paths_),compose_(converter_,true),toolkit_(converter_,paths_){
    trace_=getenv("DOUBAO_ARCH_TEST_EVENTS")!=nullptr;
    compose_.display=[this](const PanelView &v,const string &s,int cursor){
        noticeUntil_=0;
        // Chromium caches the last rectangle across focus changes, even
        // when another client replaced the compositor's anchor. An actual
        // composition is needed when a no-op transaction produced no rect.
        // Finish that composition normally, including cancellation.
        if(!app_.chat()||preedit_||(!s.empty()&&!panel_.hasCaret()&&!panel_.fixed()))preedit(s,cursor);
        if(v.choices&&!v.choices->items.empty()){
            panel_.draw(v);
            if(trace_)fprintf(stderr,"panel sent\n");
        }else if(compose_.lookupPending()){
            if(app_.chat()&&!s.empty())panel_.stageReading(v.preedit);
        }else{
            panel_.hide();
        }
    };
    compose_.commit=[this](const string &s){commit(s);};
    compose_.onFailure=[this]{fail("keyboard worker did not answer");};
    panel_.click=[this](int i){
        if(enabled_&&!compose_.lookupPending()&&(compose_.composing()||compose_.suggesting()))
            compose_.pickVisible(i);
    };
    panel_.page=[this](int i){
        if(enabled_&&!compose_.lookupPending())compose_.turnPage(i);
    };
}
void Session::fail(const char *reason){
    fprintf(stderr,"Doubao Arch: %s\n",reason);
    failed_=quit_=true;
}
void Session::init(){
    Choices check;
    if(!converter_.query("nihao",check)||check.items.empty()||check.items.front().word!="你好")
        throw std::runtime_error("keyboard startup check failed");
    converter_.primeInitials();
    xkb_=xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    display_=wl_display_connect(nullptr);
    if(!xkb_||!display_)throw std::runtime_error("Wayland connection failed");
    registry_=wl_display_get_registry(display_);
    static const wl_registry_listener globals={
        [](void *data,wl_registry *reg,uint32_t n,const char *iface,uint32_t ver){
            auto &s=*static_cast<Session*>(data);
            auto bind=[&](const wl_interface &type,uint32_t max){
                return wl_registry_bind(reg,n,&type,std::min(ver,max));
            };
            if(!strcmp(iface,"wl_compositor")&&ver>=4)
                s.comp_=(wl_compositor*)bind(wl_compositor_interface,6);
            else if(!strcmp(iface,"zwlr_layer_shell_v1"))
                s.panel_.bindLayerShell(reg,n,ver);
            else if(!strcmp(iface,"wl_shm"))s.shm_=(wl_shm*)bind(wl_shm_interface,1);
            else if(!strcmp(iface,"wl_seat")&&!s.seat_&&ver>=5){
                s.seat_=(wl_seat*)bind(wl_seat_interface,8);s.seatName_=n;
            } else if(!strcmp(iface,"zwp_input_method_manager_v2"))
                s.manager_=(zwp_input_method_manager_v2*)bind(zwp_input_method_manager_v2_interface,1);
            else if(!strcmp(iface,"zwp_virtual_keyboard_manager_v1"))
                s.vkManager_=(zwp_virtual_keyboard_manager_v1*)bind(zwp_virtual_keyboard_manager_v1_interface,1);
        },
        [](void *data,wl_registry *,uint32_t name){
            auto &s=*static_cast<Session*>(data);
            if(s.seatName_==name)s.fail("keyboard seat removed");
        }
    };
    wl_registry_add_listener(registry_,&globals,this);
    if(wl_display_roundtrip(display_)<0||!comp_||!shm_||!seat_||!manager_||!vkManager_)
        throw std::runtime_error("missing input-method-v2, virtual-keyboard-v1, seat or wl_shm");
    static const wl_seat_listener seatEvents={
        [](void *p,wl_seat *seat,uint32_t caps){
            auto &s=*static_cast<Session*>(p);
            s.hasKeyboard_=caps&WL_SEAT_CAPABILITY_KEYBOARD;
            s.panel_.pointer(seat,caps&WL_SEAT_CAPABILITY_POINTER);
            if(!s.hasKeyboard_)s.dropGrab();else if(s.enabled_)s.startGrab();
        },
        [](void*,wl_seat*,const char*){}
    };
    wl_seat_add_listener(seat_,&seatEvents,this);
    keyboard_=zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(vkManager_,seat_);
    ime_=zwp_input_method_manager_v2_get_input_method(manager_,seat_);
    panel_.setup(comp_,shm_,ime_);
    static const zwp_input_method_v2_listener imEvents={
        .activate=[](void *p,zwp_input_method_v2*){
            auto &s=*static_cast<Session*>(p);
            s.pendingActive_=s.focusChange_=true;
            s.panel_.resetCaret();s.previousBytes_=0;
            s.hints_=s.purpose_=0;s.decimal_=false;s.caret_={};s.focusFeedback_=false;s.echoSize_=s.echoHash_=0;
        },
        .deactivate=[](void *p,zwp_input_method_v2*){
            auto &s=*static_cast<Session*>(p);s.focusChange_=true;s.pendingActive_=false;
        },
        .surrounding_text=[](void *p,zwp_input_method_v2*,const char *text,uint32_t cursor,uint32_t anchor){
            auto &s=*static_cast<Session*>(p);
            string_view value(text);
            if(s.focusChange_&&s.pendingActive_)s.focusFeedback_=true;
            if(s.echoSize_&&cursor==anchor&&cursor<=value.size()&&cursor>=s.echoSize_&&
                std::hash<string_view>{}(value.substr(cursor-s.echoSize_,s.echoSize_))==s.echoHash_)
                s.echoSize_=s.echoHash_=0;
            s.decimal_=cursor && cursor<=value.size() && text[cursor-1]>='0'&&text[cursor-1]<='9';
            if(!s.focusChange_&&!s.inserted_.empty()){
                // GTK may report the empty post-focus state until the first
                // IM edit. Establish the boundaries from the first echo of our
                // own exact draft, never from an arbitrary earlier selection.
                if(!s.anchored_&&cursor==anchor&&cursor<=value.size()&&cursor>=s.inserted_.size()&&
                    value.substr(cursor-s.inserted_.size(),s.inserted_.size())==s.inserted_){
                    const size_t before=cursor-s.inserted_.size();
                    s.start_.before=before;s.start_.after=value.size()-cursor;
                    s.start_.left=std::hash<string_view>{}(value.substr(0,before));
                    s.start_.right=std::hash<string_view>{}(value.substr(cursor));
                    s.anchored_=true;
                }
                bool confirmed=s.start_.confirms(value,cursor,anchor,s.inserted_);
                if(s.acknowledged_&&!confirmed)s.changedDuringVoice_=true;
                s.acknowledged_=confirmed;
                if(s.trace_)fprintf(stderr,"draft confirmed=%d\n",confirmed);
            }
            if(s.trace_)fprintf(stderr,"caret count=%zu cursor=%u anchor=%u prior=%zu/%zu inserted=%zu\n",
                    value.size(),cursor,anchor,s.start_.before,s.start_.after,s.inserted_.size());
            s.previousBytes_=0;
            if(cursor==anchor&&cursor&&cursor<=value.size()){
                auto end=value.data()+cursor;
                auto start=g_utf8_find_prev_char(value.data(),end);
                if(start){
                    auto ch=g_utf8_get_char_validated(start,end-start);
                    if((ch>=0x20&&ch<0x7f)||(ch>=0x3400&&ch<=0x9fff))
                        s.previousBytes_=unsigned(end-start);
                }
            }
            s.caret_.capture(value,cursor,anchor);
        },
        .text_change_cause=[](void *p,zwp_input_method_v2*,uint32_t cause){
            static_cast<Session*>(p)->externalEdit_=cause==1;
        },
        .content_type=[](void *p,zwp_input_method_v2*,uint32_t hints,uint32_t purpose){
            auto &s=*static_cast<Session*>(p);s.hints_=hints;s.purpose_=purpose;
        },
        .done=[](void *p,zwp_input_method_v2*){static_cast<Session*>(p)->updateFocus();},
        .unavailable=[](void *p,zwp_input_method_v2*){static_cast<Session*>(p)->fail("input-method seat unavailable");}
    };
    zwp_input_method_v2_add_listener(ime_,&imEvents,this);
    if(wl_display_roundtrip(display_)<0 || !hasKeyboard_ || quit_)throw std::runtime_error("Wayland seat unavailable");
    if(wl_display_roundtrip(display_)<0 || quit_)throw std::runtime_error("Wayland input initialization failed");
}
Session::~Session(){
    cancel();dropGrab();
    panel_.release();
    if(keyboard_)zwp_virtual_keyboard_v1_destroy(keyboard_);
    if(ime_)zwp_input_method_v2_destroy(ime_);
    if(manager_)zwp_input_method_manager_v2_destroy(manager_);
    if(vkManager_)zwp_virtual_keyboard_manager_v1_destroy(vkManager_);
    if(seat_)wl_seat_release(seat_);
    if(shm_)wl_shm_destroy(shm_);
    if(comp_)wl_compositor_destroy(comp_);
    if(registry_)wl_registry_destroy(registry_);
    if(display_){wl_display_flush(display_);wl_display_disconnect(display_);}
    if(state_)xkb_state_unref(state_);
    if(keymap_)xkb_keymap_unref(keymap_);
    if(xkb_)xkb_context_unref(xkb_);
}
void Session::updateFocus(){
    ++serial_;
    // text-input-v3 content hints hidden_text, sensitive_data, and numeric purposes.
    bool block=(hints_&0xc0)||purpose_==8||purpose_==9||purpose_==2||purpose_==3||purpose_==4;
    bool permit=pendingActive_&&!block;
    if(focusChange_||permit!=enabled_){
        cancel();
        dropGrab();
        preedit_=false;lastPreedit_.clear();
        enabled_=permit;active_=pendingActive_;
        warmedOnFocus_=false;app_.begin(enabled_);
        if(enabled_)toolkit_.suspend();
        if(enabled_&&hasKeyboard_)startGrab();
        if(trace_)fprintf(stderr,"focus active=%d eligible=%d\n",active_,enabled_);
    }else if(enabled_&&dictation_.running()){
        if(changedDuringVoice_||(externalEdit_&&!acknowledged_)){
            abortDraft(false);cancel();
        }else if(finalUntil_&&acknowledged_){
            auto text=std::move(waitingFinal_);finalUntil_=0;
            finishDraft(text,waitingMore_);
        }
    }
    changedDuringVoice_=false;externalEdit_=false;focusChange_=false;
}
void Session::startGrab(){
    if(quit_||ending||grab_||!enabled_||!hasKeyboard_)return;
    grab_=zwp_input_method_v2_grab_keyboard(ime_);
    static const zwp_input_method_keyboard_grab_v2_listener listener={
        .keymap=[](void *p,auto *g,uint32_t format,int fd,uint32_t size){
            static_cast<Session*>(p)->map(format,fd,size);
        },
        .key=[](void *p,auto *,uint32_t,uint32_t t,uint32_t key,uint32_t state){
            static_cast<Session*>(p)->input({state==WL_KEYBOARD_KEY_STATE_PRESSED?Input::Press:Input::Release,t,key});
        },
        .modifiers=[](void *p,auto *,uint32_t,uint32_t a,uint32_t b,uint32_t c,uint32_t g){
            static_cast<Session*>(p)->input({Input::Modifiers,a,b,c,g});
        },
        .repeat_info=[](void *p,auto *,int32_t rate,int32_t delay){
            auto &s=*static_cast<Session*>(p);s.repeatRate_=std::clamp(rate,0,60);s.repeatDelay_=std::clamp(delay,150,2000);
        }
    };
    zwp_input_method_keyboard_grab_v2_add_listener(grab_,&listener,this);
}
void Session::dropGrab(){
    deferred_.clear();
    // A launcher can gain keyboard focus between Alt press and release.
    // Virtual-keyboard state survives releasing the input-method grab.
    // End momentary modifiers here and apply the new physical snapshot on
    // acquisition. Keep Caps Lock and the selected layout intact.
    if(keyboard_&&keymap_&&(dep_||latched_))
        zwp_virtual_keyboard_v1_modifiers(keyboard_,0,0,locked_,layout_);
    delayedAlt_=0;altTime_=0;dep_=latched_=0;
    repeatArrow_=repeatLauncher_=false;
    eaten_.clear();repeatWhen_=altWhen_=0;holdCode_=0;shift_=0;
    if(grab_){zwp_input_method_keyboard_grab_v2_release(grab_);grab_=nullptr;}
}
void Session::map(uint32_t format,int fd,uint32_t size){
    if(format!=WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1||size<2||size>16*1024*1024){
        close(fd);fail("unsupported keyboard map");return;
    }
    auto *mem=static_cast<const char*>(mmap(nullptr,size,PROT_READ,MAP_PRIVATE,fd,0));
    if(mem==MAP_FAILED){close(fd);fail("keyboard map unavailable");return;}
    const size_t len=size-(mem[size-1]==0);
    if(keymap_&&keymapText_==string_view(mem,len)){
        munmap(const_cast<char*>(mem),size);close(fd);
        // New grabs always send a modifier snapshot. Avoid recompiling and
        // re-publishing an unchanged keyboard layout to the entire desktop.
        xkb_state_update_mask(state_,0,0,locked_,0,0,layout_);
        if(trace_)fprintf(stderr,"keymap reused\n");
        return;
    }
    keymapText_.assign(mem,len);
    auto *keymap=xkb_keymap_new_from_buffer(xkb_,mem,len,XKB_KEYMAP_FORMAT_TEXT_V1,XKB_KEYMAP_COMPILE_NO_FLAGS);
    munmap(const_cast<char*>(mem),size);
    auto *state=keymap?xkb_state_new(keymap):nullptr;
    if(!state){if(keymap)xkb_keymap_unref(keymap);close(fd);fail("keyboard layout unsupported");return;}
    zwp_virtual_keyboard_v1_keymap(keyboard_,format,fd,size);close(fd);
    if(state_)xkb_state_unref(state_);
    if(keymap_)xkb_keymap_unref(keymap_);
    state_=state;keymap_=keymap;
    auto mod=xkb_keymap_mod_get_index(keymap_,XKB_MOD_NAME_ALT);
    altMask_=mod<32?1u<<mod:0;
    if(trace_)fprintf(stderr,"keymap ready\n");
}
void Session::modifiers(uint32_t a,uint32_t b,uint32_t c,uint32_t g){
    if(!state_)return;
    xkb_state_update_mask(state_,a,b,c,0,0,g);
    dep_=a;latched_=b;locked_=c;layout_=g;
    sendModifiers();
}
void Session::sendModifiers(){
    const uint32_t mask=delayedAlt_?~altMask_:~0u;
    zwp_virtual_keyboard_v1_modifiers(keyboard_,dep_&mask,latched_&mask,locked_,layout_);
}
void Session::passDelayedAlt(){
    if(!delayedAlt_)return;
    // A second key turned this into a chord. Restore Alt before its partner
    // so Alt+Arrow and other shortcuts do not wait for the hold timer.
    auto code=delayedAlt_;
    delayedAlt_=0;holdCode_=0;altWhen_=0;eaten_.erase(code);
    zwp_virtual_keyboard_v1_key(keyboard_,altTime_,code,1);
    sendModifiers();
}
void Session::clearDelayedAlt(){
    if(!delayedAlt_)return;
    delayedAlt_=0;altTime_=0;
    // A modifiers event follows release. Do not propagate its old Alt bit.
    dep_&=~altMask_;latched_&=~altMask_;
    sendModifiers();
}
void Session::preedit(const string &s,int pos) {
    if(!enabled_||(!preedit_&&s.empty()))return;
    // A completed asynchronous lookup often changes only the candidate list.
    if(preedit_&&lastPreedit_==s&&lastPreeditPos_==pos)return;
    lastPreedit_=s;
    lastPreeditPos_=pos;
    zwp_input_method_v2_set_preedit_string(ime_,s.c_str(),pos,pos);
    zwp_input_method_v2_commit(ime_,serial_);
    preedit_=!s.empty();
}
void Session::commit(const string &text){
    if(!enabled_||focusChange_)return;
    if(!dictation_.running())panel_.hide();
    if(!text.empty()){
        previousBytes_=0;
        if(app_.chat()&&!dictation_.running())panel_.invalidateCaret();
        echoSize_=text.size();
        echoHash_=std::hash<string_view>{}(text);
    }
    noticeUntil_=0;
    if(preedit_)zwp_input_method_v2_set_preedit_string(ime_,"",0,0);
    preedit_=false;
    lastPreedit_.clear();
    // text-input-v3 limits a single string to 4000 bytes.
    string_view remaining(text);
    do{
        size_t n=std::min<size_t>(remaining.size(),3900);
        while(n<remaining.size()&&n&&(remaining[n]&0xc0)==0x80)--n;
        if(!n&&!remaining.empty())break;
        if(n)zwp_input_method_v2_commit_string(ime_,string(remaining.substr(0,n)).c_str());
        zwp_input_method_v2_commit(ime_,serial_);
        remaining.remove_prefix(n);
    }while(!remaining.empty());
    if(trace_)fprintf(stderr,"commit bytes=%zu\n",text.size());
}
void Session::Anchor::capture(string_view text,size_t cursor,size_t selection){
    *this={};
    if(cursor!=selection||cursor>text.size()||
       (cursor<text.size()&&(text[cursor]&0xc0)==0x80))return;
    // Keep enough space for live text in the protocol's 4000-byte window.
    if(text.size()>1000)return;
    valid=true;before=cursor;after=text.size()-cursor;
    left=std::hash<string_view>{}(text.substr(0,cursor));
    right=std::hash<string_view>{}(text.substr(cursor));
}
bool Session::Anchor::confirms(string_view text,size_t cursor,size_t selection,string_view inserted)const{
    if(!valid||cursor!=selection||cursor!=before+inserted.size()||text.size()!=cursor+after)return false;
    return text.substr(before,inserted.size())==inserted&&
        std::hash<string_view>{}(text.substr(0,before))==left&&
        std::hash<string_view>{}(text.substr(cursor))==right;
}
void Session::updateDraft(const string &draft){
    if(!enabled_||focusChange_||draft.empty()||draft.size()>2900||draft==inserted_)return;
    if(!start_.valid){
        preedit(draft,int(draft.size()));
        if(trace_)fprintf(stderr,"inline preedit bytes=%zu\n",draft.size());
        return;
    }
    if(!inserted_.empty()&&!acknowledged_)return;
    // Append common-prefix continuations without replacing the whole field.
    size_t same=0;
    while(same<inserted_.size()&&same<draft.size()&&draft[same]==inserted_[same])++same;
    while(same&&same<draft.size()&&(draft[same]&0xc0)==0x80)--same;
    if(same<inserted_.size())zwp_input_method_v2_delete_surrounding_text(ime_,inserted_.size()-same,0);
    auto suffix=draft.substr(same);
    if(!suffix.empty())zwp_input_method_v2_commit_string(ime_,suffix.c_str());
    zwp_input_method_v2_commit(ime_,serial_);
    inserted_=draft;acknowledged_=false;
    if(trace_)fprintf(stderr,"inline committed bytes=%zu\n",draft.size());
}
void Session::abortDraft(bool undo){
    if(enabled_&&!focusChange_&&undo&&acknowledged_&&!inserted_.empty()){
        zwp_input_method_v2_delete_surrounding_text(ime_,inserted_.size(),0);
        zwp_input_method_v2_commit(ime_,serial_);
    }
    if(dictation_.inlineText&&preedit_&&enabled_&&!focusChange_)preedit("",0);
    inserted_.clear();waitingFinal_.clear();start_={};
    acknowledged_=anchored_=false;changedDuringVoice_=false;finalUntil_=0;
}
void Session::finishDraft(const string &text,bool more){
    if(!inserted_.empty()&&!acknowledged_){
        // Wait briefly for the application to echo the last draft. Never
        // delete another field's text or guess how many backspaces to send.
        waitingFinal_=text;waitingMore_=more;finalUntil_=clockMs()+650;return;
    }
    if(acknowledged_&&!inserted_.empty())
        zwp_input_method_v2_delete_surrounding_text(ime_,inserted_.size(),0);
    bool replace=!inserted_.empty();
    inserted_.clear();start_={};acknowledged_=anchored_=false;finalUntil_=0;
    waitingMore_=false;
    if(!more)dictation_.close();
    else dictation_.draft.clear();
    if(!text.empty()){commit(text);compose_.remember(text);}
    else{
        if(replace)zwp_input_method_v2_commit(ime_,serial_);
        preedit("",0);notice("没有听清，请再试一次",1600);
    }
}
void Session::cancel(){
    abortDraft(false);
    dictation_.close();compose_.reset();panel_.hide();
    noticeUntil_=repeatWhen_=altWhen_=0;holdCode_=0;shift_=0;
}
void Session::notice(const string &msg,int duration){
    if(!enabled_)return;
    PanelView view;view.status=msg;view.busy=dictation_.running();
    panel_.draw(view);
    noticeUntil_=duration?clockMs()+duration:0;
}
void Session::toggle(){
    if(compose_.composing())compose_.literal();
    compose_.forget();
    if(dictation_.running())cancel();
    chinese_=!chinese_;
    if(chinese_&&app_.chat())refreshChatCaret();
    notice(chinese_?"中文  ·  豆包":"英文  ·  ABC",750);
}
void Session::talk(bool hold){
    if(!enabled_||compose_.composing()||dictation_.running())return;
    start_=caret_;anchored_=false;
    // Chromium's text-input-v3 path can echo the previous transaction only.
    // The client's preedit is the live dictation span and is replaced by one
    // final commit. No document deletion or caret acknowledgement is needed.
    if(app_.chat()||!focusFeedback_||echoSize_)start_={};
    if(trace_)fprintf(stderr,"voice route=%s chat=%d initial_feedback=%d\n",
        start_.valid?"document":"preedit",app_.chat(),focusFeedback_);
    if(trace_)fprintf(stderr,"voice anchor %zu/%zu valid=%d\n",start_.before,start_.after,start_.valid);
    auto hints=compose_.voiceHints();
    compose_.dismiss();
    if(!dictation_.start(hold,hints)){notice("语音输入启动失败");return;}
    notice("正在打开麦克风…",0);
}
void Session::stopTalking(){
    if(!dictation_.running()||dictation_.stopping)return;
    if(!dictation_.finish()){cancel();notice("语音输入已中断");return;}
    showVoice();
}
void Session::showVoice(){
    PanelView v;v.hold=dictation_.hold;v.level=dictation_.level;v.seconds=dictation_.seconds;
    v.preview=dictation_.preview;v.draft=dictation_.draft;v.busy=dictation_.stopping;
    panel_.draw(v);noticeUntil_=0;
}
void Session::receive(int fd){
    if(fd<0||fd!=dictation_.fd()||!enabled_||focusChange_)return;
    std::array<char,17000> data{};
    ssize_t n=recv(fd,data.data(),data.size()-1,MSG_DONTWAIT|MSG_TRUNC);
    if(n<0&&(errno==EAGAIN||errno==EINTR))return;
    if(n<=0||n>=ssize_t(data.size())){cancel();notice("语音输入已中断");return;}
    string msg(data.data()+1,n-1);
    if(!g_utf8_validate(msg.data(),msg.size(),nullptr)){cancel();return;}
    if(data[0]=='L'||data[0]=='R'||data[0]=='P'){
        if(dictation_.stopping)return;
        if(data[0]=='L')sscanf(msg.c_str(),"%d %d",&dictation_.seconds,&dictation_.level);
        if(data[0]=='R'){dictation_.preview=msg=="preview";dictation_.inlineText=msg=="inline";}
        if(data[0]=='P'){
            dictation_.draft=msg;
            if(dictation_.inlineText)updateDraft(msg);
            if(trace_)fprintf(stderr,"local preview bytes=%zu\n",msg.size());
        }
        showVoice();
    }else if(data[0]=='B'){
        // A full confirmed prefix has reached the live preedit size budget.
        // Replace just this span and continue in a fresh client preedit.
        if(!msg.empty())finishDraft(msg,true);
    }else if(data[0]=='D'){
        if(!msg.empty()){commit(msg);compose_.remember(msg);}
    }else if(data[0]=='T'){
        abortDraft(true);dictation_.close();panel_.hide();
    }else if(data[0]=='S'){
        dictation_.draining();showVoice();
    }else if(data[0]=='E'){
        abortDraft(false);dictation_.close();notice(msg,2500);
    }else if(data[0]=='F'){
        finishDraft(msg);
    }
}
void Session::input(Input event){
    if(!deferred_.empty()||!deliver(event))deferred_.push_back(event);
}
bool Session::deliver(Input event){
    if(event.kind==Input::Modifiers){
        modifiers(event.a,event.b,event.c,event.d);
        return true;
    }
    const bool down=event.kind==Input::Press;
    if(down&&state_&&enabled_&&!focusChange_&&compose_.lookupPending()){
        const auto sym=xkb_state_key_get_one_sym(state_,event.b+8);
        const auto &cfg=settings();
        auto mod=[&](const char *m){return xkb_state_mod_name_is_active(state_,m,XKB_STATE_MODS_EFFECTIVE)>0;};
        unsigned mods=(mod(XKB_MOD_NAME_CTRL)?4u:0u)|(mod(XKB_MOD_NAME_ALT)?8u:0u)|
                      (mod(XKB_MOD_NAME_LOGO)?64u:0u)|(mod(XKB_MOD_NAME_SHIFT)?1u:0u);
        const bool page=cfg.previous.matches(sym,mods)||cfg.next.matches(sym,mods);
        const bool select=!(mods&~1u)&&!mod(XKB_MOD_NAME_CAPS)&&!mod("Mod5")&&
                          Composition::requiresChoices(sym);
        if((page||select)&&!cfg.cancel.matches(sym,mods)&&!cfg.language.matches(sym,mods)){
            // Preserve the selection and following keys in order. Never wait
            // inside a Wayland callback or replay events into a new field.
            repeatWhen_=0;
            if(trace_)fprintf(stderr,"selection awaiting candidates\n");
            return false;
        }
    }
    key(event.a,event.b,down);
    return true;
}
void Session::checkCandidates(){
    compose_.checkCandidates();
    if(compose_.lookupPending())return;
    while(!quit_&&!focusChange_&&!deferred_.empty()&&deliver(deferred_.front()))
        deferred_.pop_front();
}
bool Session::launcherEdit(xkb_keysym_t sym){
    if(!enabled_||focusChange_||!app_.launcher())return false;
    if(sym==XKB_KEY_BackSpace){
        if(!previousBytes_)return false;
        zwp_input_method_v2_delete_surrounding_text(ime_,previousBytes_,0);
        zwp_input_method_v2_commit(ime_,serial_);
        previousBytes_=0;
        if(trace_)fprintf(stderr,"launcher backward edit\n");
    }else{
        previousBytes_=0;
        commit(string(1,char(sym)));
        if(trace_)fprintf(stderr,"launcher text edit\n");
    }
    return true;
}
void Session::key(uint32_t time,uint32_t code,bool down) {
    if(!state_||!enabled_||focusChange_)return;
    auto sym=xkb_state_key_get_one_sym(state_,code+8);
    auto mod=[&](const char *m){return xkb_state_mod_name_is_active(state_,m,XKB_STATE_MODS_EFFECTIVE)>0;};
    const bool ctrl=mod(XKB_MOD_NAME_CTRL),alt=mod(XKB_MOD_NAME_ALT),super=mod(XKB_MOD_NAME_LOGO);
    const bool shifted=mod(XKB_MOD_NAME_SHIFT),caps=mod(XKB_MOD_NAME_CAPS);
    const auto &cfg=settings();
    unsigned mods=(ctrl?4u:0u)|(alt?8u:0u)|(super?64u:0u)|(shifted?1u:0u);
    const bool shiftKey=cfg.languageTap(sym);
    const bool holdKey=cfg.hold.matches(sym,mods);
    const bool voiceKey=cfg.toggle.matches(sym,mods);
    auto forward=[&]{
        if(down&&!modifier(sym)){
            previousBytes_=0;
            if(app_.chat())panel_.invalidateCaret();
        }
        zwp_virtual_keyboard_v1_key(keyboard_,time,code,down?1:0);
    };
    if(!down){
        if(code==repeatCode_){repeatWhen_=0;repeatArrow_=repeatLauncher_=false;}
        if(shiftKey&&shift_==code){
            if(compose_.composing()){
                compose_.literal();
                if(sym==XKB_KEY_Shift_L){chinese_=false;notice("英文  ·  ABC",750);}
            }else if(!dictation_.running())toggle();
            shift_=0;
        }
        if(holdCode_==code){
            holdCode_=0;
            altWhen_=0;
            if(dictation_.running()&&dictation_.hold)stopTalking();
        }
        if(delayedAlt_==code){
            clearDelayedAlt();
            eaten_.erase(code);return;
        }
        if(!eaten_.erase(code))forward();
        return;
    }
    // Wayland repeats are client-side. A second physical down is a new
    // stroke even if the last release went to a different focus or grab.
    eaten_.erase(code);
    repeatArrow_=repeatLauncher_=false;
    if(delayedAlt_&&code!=delayedAlt_&&!dictation_.running())passDelayedAlt();
    compose_.cancelPending();
    repeatWhen_=0;
    if(!shiftKey)shift_=0;
    if(!holdKey)altWhen_=0;
    if(shiftKey&&!ctrl&&!alt&&!super&&!dictation_.running()){
        shift_=code;forward();return;
    }
    if((cfg.cancel.matches(sym,mods)||sym==XKB_KEY_Escape)&&
       (dictation_.running()||compose_.composing()||compose_.suggesting())){
        bool talking=dictation_.running();
        if(talking)abortDraft(true);
        cancel();preedit("",0);eaten_.insert(code);
        if(talking)notice("已取消",650);
        return;
    }
    if(cfg.language.matches(sym,mods)){
        eaten_.insert(code);toggle();return;
    }
    if(voiceKey&&!compose_.composing()){
        eaten_.insert(code);
        if(dictation_.running())stopTalking();else talk(false);
        return;
    }
    if(holdKey&&!compose_.composing()&&!dictation_.running()){
        holdCode_=code;
        altWhen_=clockMs()+cfg.delay;
        if(app_.chat()&&cfg.hold.onlyModifier()&&(sym==XKB_KEY_Alt_R||sym==XKB_KEY_Alt_L)){
            // Electron toggles its menu on a bare Alt release. Keep the
            // recording gesture private, forwarding it only for a real chord.
            delayedAlt_=code;altTime_=time;eaten_.insert(code);
        }else if(cfg.hold.onlyModifier())forward();else eaten_.insert(code);
        return;
    }
    if(compose_.composing()||compose_.suggesting()){
        bool prev=cfg.previous.matches(sym,mods),next=cfg.next.matches(sym,mods);
        if(prev||next){compose_.turnPage(prev?-1:1);eaten_.insert(code);return;}
    }
    if(dictation_.running()&&!modifier(sym)){
        cancel();
        if(sym==XKB_KEY_Escape){eaten_.insert(code);notice("已取消",650);return;}
    }
    if(modifier(sym)){forward();return;}
    // Noctalia receives a layer focus during Alt+Space. Use the text
    // protocol for unmodified edits, leaving shortcuts to the application.
    if(app_.launcher()&&!ctrl&&!alt&&!super&&!mod("Mod5")&&!compose_.composing()
       &&!compose_.suggesting()&&!dictation_.running()&&
       (((!chinese_||caps||shifted)&&sym>=XKB_KEY_space&&sym<=XKB_KEY_asciitilde)||
        (!shifted&&sym==XKB_KEY_BackSpace))&&launcherEdit(sym)){
        eaten_.insert(code);
        if(repeatRate_>0){
            repeatLauncher_=true;repeatCode_=code;repeatSym_=sym;
            repeatWhen_=clockMs()+repeatDelay_;
        }
        return;
    }
    if(ctrl||super||alt||!chinese_||caps||mod("Mod5")) {
        compose_.forget();
        if(compose_.composing()){compose_.reset();compose_.show();}
        forward();return;
    }
    if((purpose_==5||purpose_==6)&&!compose_.composing()&&(sym<XKB_KEY_a||sym>XKB_KEY_z)){
        forward();return;
    }
    const bool fastArrow=app_.chat()&&mods==0&&(sym==XKB_KEY_Left||sym==XKB_KEY_Right);
    const int firstRepeat=fastArrow?std::min(repeatDelay_,300):repeatDelay_;
    if(!compose_.composing()&&sym>=XKB_KEY_a&&sym<=XKB_KEY_z){
        panel_.beginReading(app_.chat()&&cfg.fixedChatPanel);
        if(app_.chat()&&!panel_.fixed()&&!panel_.hasCaret())panel_.awaitCaret(clockMs()+48);
    }
    int64_t started=trace_?g_get_monotonic_time():0;
    bool consumed=compose_.press(sym,decimal_);
    if(trace_&&consumed)fprintf(stderr,"typed duration_us=%lld\n",static_cast<long long>(g_get_monotonic_time()-started));
    if(consumed){
        eaten_.insert(code);
        if(repeatRate_>0&&compose_.composing()&&
           (sym==XKB_KEY_BackSpace||sym==XKB_KEY_Delete||sym==XKB_KEY_Up||
            sym==XKB_KEY_Down||sym==XKB_KEY_Right||sym==XKB_KEY_Left||
            (sym>=XKB_KEY_a&&sym<=XKB_KEY_z))){
            repeatWhen_=clockMs()+firstRepeat;repeatSym_=sym;repeatCode_=code;
        }
    }else{
        forward();
        if(fastArrow&&repeatRate_>0&&firstRepeat<repeatDelay_){
            // Normal taps are forwarded immediately. For held, unmodified
            // arrows start repeating sooner in this editor alone, at the
            // compositor's own rate. Real release terminates the sequence.
            repeatArrow_=true;repeatCode_=code;arrowTime_=time;
            arrowStart_=clockMs();repeatWhen_=arrowStart_+firstRepeat;
        }
    }
}
void Session::refreshChatCaret(){
    // Chromium may publish (0,0,0,0) until its first input-method transaction.
    // An empty preedit requests a fresh caret without editing the document.
    // Never wait synchronously for a roundtrip in the keyboard path.
    if(!ime_||!enabled_||focusChange_||preedit_||compose_.composing()||dictation_.running())return;
    if(panel_.hasCaret())return;
    zwp_input_method_v2_set_preedit_string(ime_,"",0,0);
    zwp_input_method_v2_commit(ime_,serial_);
    wl_display_flush(display_);
}
void Session::pumpApp(){
    app_.pump();
    if(enabled_&&app_.chat())panel_.setOutputHeight(app_.outputHeight());
    if(enabled_&&app_.chat()&&!warmedOnFocus_){
        panel_.awaitCaret(0);
        warmedOnFocus_=true;
        if(chinese_)converter_.prepareKeyboard();
        refreshChatCaret();
    }
}
void Session::tick(){
    if(childExited){childExited=0;Child::collect();}
    int64_t now=clockMs();
    panel_.tick(now);
    if(compose_.expiry())compose_.tick(now);
    if(altWhen_&&now>=altWhen_){altWhen_=0;talk(true);}
    if(repeatWhen_&&now>=repeatWhen_) {
        repeatWhen_=0;
        if(repeatLauncher_&&repeatRate_&&!latched_&&!dictation_.running()&&!compose_.composing()){
            if(launcherEdit(repeatSym_))repeatWhen_=now+1000/repeatRate_;
        }else if(repeatArrow_&&app_.chat()&&enabled_&&!focusChange_&&!compose_.composing()&&
           !dictation_.running()&&repeatRate_&&!dep_&&!latched_){
            auto stamp=arrowTime_+uint32_t(now-arrowStart_);
            zwp_virtual_keyboard_v1_key(keyboard_,stamp,repeatCode_,0);
            zwp_virtual_keyboard_v1_key(keyboard_,stamp,repeatCode_,1);
            repeatWhen_=now+1000/repeatRate_;
        }else if(enabled_&&compose_.composing()&&repeatRate_){
            compose_.press(repeatSym_,decimal_);
            if(compose_.composing())repeatWhen_=now+1000/repeatRate_;
        }
    }
    if(noticeUntil_&&now>=noticeUntil_){noticeUntil_=0;panel_.hide();}
    if(finalUntil_&&now>=finalUntil_){
        abortDraft(false);dictation_.close();notice("光标位置未确认，保留草稿",2100);
    }
    if(dictation_.running()&&now>=dictation_.deadline){
        if(!dictation_.stopping)stopTalking();
        else{cancel();notice("听写定稿超时，请检查模型");}
    }
    if(now>=watchdog_){sd_notify(0,"WATCHDOG=1");watchdog_=now+3000;
        compose_.maintainTopics();converter_.releaseIdle(now);Child::collect();}
}
int Session::run(){
    signal(SIGINT,stop);signal(SIGTERM,stop);signal(SIGHUP,stop);signal(SIGPIPE,SIG_IGN);
    struct sigaction changed{};
    changed.sa_handler=reapLater;changed.sa_flags=SA_NOCLDSTOP;
    sigemptyset(&changed.sa_mask);sigaction(SIGCHLD,&changed,nullptr);
    init();
    toolkit_.open();
    prepareFonts();
    fprintf(stderr,"Doubao Arch ready · Wayland input-method-v2 · local CPU\n");
    sd_notify(0,"READY=1\nSTATUS=豆包 · 本地拼音与离线语音已就绪");
    while(!ending&&!quit_){
        if(wl_display_dispatch_pending(display_)<0){fail("display disconnected");break;}
        pumpApp();
        checkCandidates();
        tick();
        int64_t now=clockMs();toolkit_.tick(now);
        int64_t next=toolkit_.next(watchdog_);
        for(int64_t timer:{app_.expiry(),compose_.candidateExpiry(),panel_.expiry(),altWhen_,repeatWhen_,noticeUntil_,finalUntil_,dictation_.deadline,compose_.expiry()})if(timer>0)next=std::min(next,timer);
        int timeout=int(std::clamp<int64_t>(next-now,0,3000));
        std::vector<pollfd> fds={{wl_display_get_fd(display_),POLLIN,0},{finalUntil_?-1:dictation_.fd(),POLLIN,0}};
        fds.push_back({app_.fd(),POLLIN,0});
        fds.push_back({compose_.candidateFd(),POLLIN,0});
        toolkit_.descriptors(fds);
        if(wl_display_flush(display_)<0) {
            if(errno==EAGAIN)fds[0].events|=POLLOUT;
            else {fail("display flush failed");break;}
        }
        int ready=poll(fds.data(),fds.size(),timeout);
        if(ready<0){if(errno==EINTR)continue;fail("poll failed");break;}
        if(fds[0].revents&(POLLERR|POLLHUP|POLLNVAL)){fail("compositor disconnected");break;}
        if(fds[2].revents)pumpApp();
        if((fds[0].revents&POLLIN)&&wl_display_dispatch(display_)<0){fail("Wayland dispatch failed");break;}
        // Deliver text and cursor movement before processing unrelated
        // X11/D-Bus messages in the same iteration.
        if(fds[3].revents||(fds[0].revents&POLLIN))checkCandidates();
        if((fds[0].revents&POLLIN)||fds[3].revents)wl_display_flush(display_);
        // Process focus loss before any recognition already queued on the same tick.
        if(!quit_&&!toolkit_.dispatch()){fail("toolkit channel closed");break;}
        if(fds[1].revents&&!quit_)receive(fds[1].fd);
    }
    // Do not let a fast disconnect discard the final commit. In particular
    // Smithay may process the peer's disconnect before its queued requests.
    if(display_ && ime_ && !wl_display_get_error(display_)){
        if(preedit_ && enabled_ && !focusChange_)preedit("",0);
        dropGrab();
        if(wl_display_roundtrip(display_)<0)failed_=true;
    }
    sd_notify(0,"STOPPING=1");
    return failed_?1:0;
}
}
int main(int argc,char **argv){
    umask(0077);
    if(argc!=2){fprintf(stderr,"Usage: doubao-wayland RUNTIME_DIRECTORY\n");return 64;}
    try{db::Session app(argv[1]);return app.run();}
    catch(const std::exception &e){fprintf(stderr,"Doubao Arch: %s\n",e.what());return 1;}
}
