// Toolkit input protocols. All requests are served in the Wayland event loop,
// and all replies containing text are unicast to the context's creator.
#include "toolkit.hpp"
#include <systemd/sd-bus.h>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <glib.h>
#include <map>
#include <stdexcept>
#include <sys/random.h>

namespace db {
namespace {
constexpr auto METHOD="org.fcitx.Fcitx.InputMethod1";
constexpr auto CONTEXT="org.fcitx.Fcitx.InputContext1";
constexpr auto LEGACY="org.fcitx.Fcitx.InputContext";
constexpr auto IBUS="org.freedesktop.IBus.InputContext";
constexpr auto CONTROLLER="org.fcitx.Fcitx.Controller1";
constexpr uint64_t SENSITIVE=(1ULL<<3)|(1ULL<<8)|(1ULL<<13)|(1ULL<<14)|(1ULL<<36)|(1ULL<<40);
constexpr uint64_t CLIENT_UI=1ULL<<39;
using Message=std::unique_ptr<sd_bus_message,decltype(&sd_bus_message_unref)>;

void formatted(sd_bus_message *m,const string &s){
    sd_bus_message_open_container(m,'a',"(si)");
    if(!s.empty())sd_bus_message_append(m,"(si)",s.c_str(),8);
    sd_bus_message_close_container(m);
}
void ibusText(sd_bus_message *m,const string &s){
    sd_bus_message_append(m,"v","(sa{sv}sv)","IBusText",0,s.c_str(),"(sa{sv}av)","IBusAttrList",0,0);
}
enum class Type{Modern,Legacy,IBus};
struct Context final:Target{
    Toolkit &keys;
    sd_bus *bus;
    string owner,path;
    Type type;
    uint64_t caps=0;
    bool focused=false,relative=false,disabled=false;
    sd_bus_message *batch=nullptr;
    Context(Toolkit &k,sd_bus *b,string sender,string p,Type t):
        keys(k),bus(b),owner(std::move(sender)),path(std::move(p)),type(t){}
    ~Context()override{keys.blur(this,false);}
    const char *interface()const{return type==Type::Modern?CONTEXT:type==Type::Legacy?LEGACY:IBUS;}
    Message signal(const char *member){
        sd_bus_message *m=nullptr;
        if(sd_bus_message_new_signal(bus,&m,path.c_str(),interface(),member)<0)return {nullptr,sd_bus_message_unref};
        if(sd_bus_message_set_destination(m,owner.c_str())<0)m=sd_bus_message_unref(m);
        return {m,sd_bus_message_unref};
    }
    void send(Message &m){if(m)sd_bus_send(bus,m.get(),nullptr);}
    bool supportsInline()const override{return type==Type::IBus||(caps&18);}
    void commit(const string &value)override{
        if(batch){
            sd_bus_message_append(batch,"(uv)",0u,"s",value.c_str());
        }else if(type==Type::IBus){
            auto m=signal("CommitText");if(m)ibusText(m.get(),value);send(m);
        }else{
            auto m=signal("CommitString");if(m)sd_bus_message_append(m.get(),"s",value.c_str());send(m);
        }
    }
    void preedit(const string &text,int pos)override{
        if(type==Type::IBus){
            auto m=signal("UpdatePreeditText");if(!m)return;
            ibusText(m.get(),text);
            auto at=g_utf8_strlen(text.data(),std::clamp<int>(pos,0,int(text.size())));
            sd_bus_message_append(m.get(),"ub",unsigned(at),int(!text.empty()));send(m);
            return;
        }
        if(!(caps&18))return;
        if(batch){
            sd_bus_message_open_container(batch,'r',"uv");
            sd_bus_message_append(batch,"u",1u);
            sd_bus_message_open_container(batch,'v',"(a(si)i)");
            sd_bus_message_open_container(batch,'r',"a(si)i");
            formatted(batch,text);sd_bus_message_append(batch,"i",pos);
            for(int i=0;i<3;i++)sd_bus_message_close_container(batch);
            return;
        }
        auto m=signal("UpdateFormattedPreedit");if(!m)return;
        formatted(m.get(),text);sd_bus_message_append(m.get(),"i",pos);send(m);
    }
    bool panel(const PanelView &v)override{
        // Clients with relative Wayland coordinates draw at their own caret.
        if(type!=Type::Modern||!(caps&CLIENT_UI))return false;
        auto msg=signal("UpdateClientSideUI");auto *m=msg.get();if(!m)return false;
        string aux=v.status;
        if(v.level>=0){
            char timer[32];snprintf(timer,sizeof timer,"●  %02d:%02d  ",v.seconds/60,v.seconds%60);
            aux=timer;
            for(int i=0;i<std::clamp(v.level,0,8);++i)aux+="▌";
            aux+=v.busy?"  正在定稿…":v.hold?"  松开结束":"  再按结束";
            if(v.preview){
                auto n=g_utf8_strlen(v.draft.data(),v.draft.size());
                auto *start=g_utf8_offset_to_pointer(v.draft.data(),std::max<long>(0,n-22));
                aux+=v.draft.empty()?"  正在听…":"  预览  "+string(start);
            }
        }
        formatted(m,v.preedit);sd_bus_message_append(m,"i",int(v.preedit.size()));
        formatted(m,aux);formatted(m,"");
        sd_bus_message_open_container(m,'a',"(ss)");
        int start=v.index/pageSize*pageSize;
        int count=v.choices?int(v.choices->items.size()):0;
        for(int i=start;i<std::min(start+pageSize,count);++i){
            string n=std::to_string(i-start+1)+". ";
            sd_bus_message_append(m,"(ss)",n.c_str(),v.choices->items[i].word.c_str());
        }
        sd_bus_message_close_container(m);
        sd_bus_message_append(m,"iibb",count?v.index-start:-1,1,int(start>0),int(start+pageSize<count));
        send(msg);return true;
    }
    void capabilities(bool sensitive){
        blocked=disabled||sensitive;
        if(blocked)keys.blur(this);
        else if(focused)keys.focus(this);
    }
    void focusIn(){
        focused=true;
        if(blocked)return;
        keys.focus(this);
        if(type==Type::Modern&&(caps&(1ULL<<23))){
            auto m=signal("CurrentIM");
            if(m)sd_bus_message_append(m.get(),"sss","豆包输入法","doubao-arch","zh_CN");
            send(m);
        }
    }
    int process(sd_bus_message *m,bool batchMode){
        unsigned sym=0,code=0,state=0,time=0;
        int released=0;
        if(type==Type::IBus){
            if(sd_bus_message_read(m,"uuu",&sym,&code,&state)<0)return -EINVAL;
            released=bool(state&(1u<<30));state&=~(1u<<30);
        }else if(sd_bus_message_read(m,type==Type::Legacy?"uuuiu":"uuubu",
                                    &sym,&code,&state,&released,&time)<0)return -EINVAL;
        sd_bus_message *raw=nullptr;
        if(batchMode){
            if(sd_bus_message_new_method_return(m,&raw)<0)return -ENOMEM;
            sd_bus_message_open_container(raw,'a',"(uv)");batch=raw;
        }
        const int used=keys.key(this,sym,state,released);
        if(!batchMode)return sd_bus_reply_method_return(m,type==Type::Legacy?"i":"b",used);
        batch=nullptr;
        Message response(raw,sd_bus_message_unref);
        sd_bus_message_close_container(raw);sd_bus_message_append(raw,"b",used);
        return sd_bus_send(bus,raw,nullptr);
    }
};
class Bus final:public Transport{
    Toolkit &keys_;
    sd_bus *bus_=nullptr;
    std::map<string,std::unique_ptr<Context>> clients_;
    uint32_t id_=0;
    static int disappeared(sd_bus_message *m,void *ptr,sd_bus_error*){
        auto &self=*static_cast<Bus*>(ptr);
        const char *name=nullptr,*oldOwner=nullptr,*newOwner=nullptr;
        if(sd_bus_message_read(m,"sss",&name,&oldOwner,&newOwner)>0&&name[0]==':'&&!*newOwner)
            std::erase_if(self.clients_,[name](auto const &p){return p.second->owner==name;});
        return 0;
    }
    int create(sd_bus_message *m,Type type){
        const char *sender=sd_bus_message_get_sender(m);
        if(!sender||sender[0]!=':')return -EACCES;
        if(clients_.size()>=4096)return -ENOSPC;
        ++id_;
        const string path=string(type==Type::Modern?"/org/freedesktop/portal/inputcontext/":
            type==Type::Legacy?"/inputcontext_":"/org/freedesktop/IBus/InputContext_")+std::to_string(id_);
        auto client=std::make_unique<Context>(keys_,bus_,sender,path,type);
        if(type==Type::Modern){
            if(sd_bus_message_enter_container(m,'a',"(ss)")<0)return -EINVAL;
            const char *key=nullptr,*value=nullptr;
            while(sd_bus_message_read(m,"(ss)",&key,&value)>0){
                if(!strcmp(key,"display")&&string_view(value).starts_with("wayland:"))client->relative=true;
            }
            sd_bus_message_exit_container(m);
        }
        clients_[path]=std::move(client);
        if(type==Type::IBus)return sd_bus_reply_method_return(m,"o",path.c_str());
        if(type==Type::Legacy)return sd_bus_reply_method_return(m,"ibuuuu",int(id_),1,0u,0u,0u,0u);
        std::array<unsigned char,16> uuid{};
        if(getrandom(uuid.data(),uuid.size(),0)!=ssize_t(uuid.size()))return -EIO;
        sd_bus_message *reply=nullptr;
        int r=sd_bus_message_new_method_return(m,&reply);if(r<0)return r;
        Message response(reply,sd_bus_message_unref);
        sd_bus_message_append(reply,"o",path.c_str());
        sd_bus_message_append_array(reply,'y',uuid.data(),uuid.size());
        return sd_bus_send(bus_,reply,nullptr);
    }
    static int method(sd_bus_message *m,void *ptr,sd_bus_error*){
        return static_cast<Bus*>(ptr)->request(m);
    }
    int request(sd_bus_message *m){
        const char *s=sd_bus_message_get_sender(m),*p=sd_bus_message_get_path(m);
        const char *f=sd_bus_message_get_interface(m),*member=sd_bus_message_get_member(m);
        if(!s||!p||!f||!member||sd_bus_message_is_method_call(m,nullptr,nullptr)<=0)return 0;
        string_view path(p),iface(f),call(member);
        if(iface==METHOD&&path=="/org/freedesktop/portal/inputmethod"){
            if(call=="Version")return sd_bus_reply_method_return(m,"u",1u);
            if(call=="CreateInputContext")return create(m,Type::Modern);
        }
        if(path=="/inputmethod"&&iface=="org.fcitx.Fcitx.InputMethod"&&call=="CreateICv3")return create(m,Type::Legacy);
        if(path=="/org/freedesktop/IBus"&&(iface=="org.freedesktop.IBus"||iface=="org.freedesktop.IBus.Portal")
            &&call=="CreateInputContext")return create(m,Type::IBus);
        // The desktop status widget may ask for a read-only indication.
        if(path=="/controller"&&iface==CONTROLLER){
            if(call=="CurrentInputMethod")return sd_bus_reply_method_return(m,"s","doubao-arch");
            if(call=="CurrentInputMethodGroup")return sd_bus_reply_method_return(m,"s","Doubao");
            if(call=="State")return sd_bus_reply_method_return(m,"i",2);
            if(call=="CurrentUI")return sd_bus_reply_method_return(m,"s","Doubao");
            if(call=="InputMethodGroups")return sd_bus_reply_method_return(m,"as",1,"Doubao");
            return 0;
        }
        auto it=clients_.find(p);
        if(it==clients_.end())return 0;
        Context *c=it->second.get();
        if(c->owner!=s)return -EACCES;
        if(iface=="org.freedesktop.DBus.Properties"){
            if(call=="GetAll")return sd_bus_reply_method_return(m,"a{sv}",0);
            if(call=="Set"&&c->type==Type::IBus){
                const char *i=nullptr,*name=nullptr;
                if(sd_bus_message_read(m,"ss",&i,&name)<=0||strcmp(name,"ContentType")||
                    sd_bus_message_enter_container(m,'v',"(uu)")<=0)return -EINVAL;
                uint32_t purpose=0,hints=0;
                if(sd_bus_message_read(m,"(uu)",&purpose,&hints)<=0)return -EINVAL;
                c->capabilities(purpose==2||purpose==3||purpose==4||purpose==8||purpose==9||(hints&(1u<<11)));
                return sd_bus_reply_method_return(m,"");
            }
        }
        if(iface!=c->interface()&&!(c->type==Type::IBus&&iface=="org.freedesktop.IBus.Service"))return 0;
        if(call=="DestroyIC"||call=="Destroy"){clients_.erase(it);}
        else if(call=="FocusIn")c->focusIn();
        else if(call=="FocusOut"){c->focused=false;keys_.blur(c);}
        else if(call=="Reset")keys_.reset(c);
        else if(call=="NextPage")keys_.page(c,1);
        else if(call=="PrevPage")keys_.page(c,-1);
        else if(call=="SelectCandidate"){
            int index=0;if(sd_bus_message_read(m,"i",&index)<=0)return -EINVAL;
            keys_.select(c,index);
        }else if(call=="SetCapability"||call=="SetCapacity"||call=="SetCapabilities"){
            if(call=="SetCapability"){
                if(sd_bus_message_read(m,"t",&c->caps)<=0)return -EINVAL;
            }else{
                uint32_t caps=0;if(sd_bus_message_read(m,"u",&caps)<=0)return -EINVAL;
                c->caps=caps;
            }
            if(c->type!=Type::IBus)c->capabilities(c->caps&SENSITIVE);
        }else if(call=="SetCursorRect"||call=="SetCursorRectV2"||call=="SetCursorLocation"||call=="SetCursorLocationRelative"){
            int x=0,y=0,w=0,h=0;double scale=1;
            if(sd_bus_message_read(m,"ii",&x,&y)<=0)return -EINVAL;
            if(!sd_bus_message_at_end(m,1)&&sd_bus_message_read(m,"ii",&w,&h)<=0)return -EINVAL;
            if(call=="SetCursorRectV2"&&sd_bus_message_read(m,"d",&scale)<=0)return -EINVAL;
            c->scale=scale>=1&&scale<=4?scale:1;
            if(!c->relative&&!(c->caps&(1ULL<<24))&&call!="SetCursorLocationRelative")
                c->caret={std::clamp(x,-100000,100000),std::clamp(y,-100000,100000),std::clamp(h,0,5000)};
            keys_.reposition(c);
        }else if(call=="ProcessKeyEvent"||call=="ProcessKeyEventBatch"){
            return c->process(m,call=="ProcessKeyEventBatch");
        }else if(call=="IsVirtualKeyboardVisible")return sd_bus_reply_method_return(m,"b",0);
        else if(call=="IsEnabled")return sd_bus_reply_method_return(m,"b",int(!c->disabled));
        else if(call=="Disable"||call=="CloseIC"){c->disabled=true;keys_.blur(c);}
        else if(call=="Enable"||call=="EnableIC"){c->disabled=false;if(c->focused&&!c->blocked)keys_.focus(c);}
        else if(call!="SetSupportedCapability"&&call!="SetSurroundingText"&&call!="SetSurroundingTextPosition"&&
                call!="InvokeAction"&&call!="SetEngine"&&call!="PropertyActivate"&&call!="HideVirtualKeyboard"&&
                call!="ShowVirtualKeyboard"&&call!="MouseEvent")return 0;
        return sd_bus_reply_method_return(m,"");
    }
public:
    explicit Bus(Toolkit &keys):keys_(keys){}
    ~Bus()override{
        clients_.clear();
        sd_bus_flush_close_unref(bus_);
    }
    bool open(){
        if(sd_bus_open_user(&bus_)<0||
           sd_bus_add_fallback(bus_,nullptr,"/",method,this)<0||
           sd_bus_match_signal(bus_,nullptr,"org.freedesktop.DBus","/org/freedesktop/DBus",
                               "org.freedesktop.DBus","NameOwnerChanged",disappeared,this)<0)return false;
        // No replacement or queueing: only the active IM may serve these names.
        for(auto name:{"org.fcitx.Fcitx5","org.freedesktop.portal.Fcitx"}){
            if(sd_bus_request_name(bus_,name,0)<0)return false;
        }
        for(auto name:{"org.freedesktop.IBus","org.freedesktop.portal.IBus"})sd_bus_request_name(bus_,name,0);
        int number=0;
        if(auto *display=getenv("DISPLAY"))if(const auto *colon=strrchr(display,':'))number=atoi(colon+1);
        auto legacy="org.fcitx.Fcitx-"+std::to_string(std::max(0,number));
        sd_bus_request_name(bus_,legacy.c_str(),0);
        // Name acquisition can queue ownership notifications before the
        // first poll. Consume them now to make the first input responsive.
        return dispatch();
    }
    pollfd descriptor()const override{return {sd_bus_get_fd(bus_),short(sd_bus_get_events(bus_)),0};}
    bool dispatch()override{
        while(true){
            int rc=sd_bus_process(bus_,nullptr);
            if(rc<=0)return rc==0;
        }
    }
};
}
std::unique_ptr<Transport> startBus(Toolkit &keys){
    auto bus=std::make_unique<Bus>(keys);
    if(!bus->open())throw std::runtime_error("desktop input protocol already in use or D-Bus unavailable");
    return bus;
}
}
