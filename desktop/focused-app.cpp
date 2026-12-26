#include "focused-app.hpp"
#include "client.hpp"
#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <json-c/json.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace db {
void FocusedApp::finish(){
    if(fd_>=0)close(fd_);
    fd_=-1;due_=0;
    std::string{}.swap(reply_);
}
void FocusedApp::begin(bool enabled){
    finish();chat_=launcher_=noWindow_=false;gotWindow_=false;outputHeight_=0;
    if(!enabled)return;
    const char *path=getenv("NIRI_SOCKET");
    sockaddr_un addr{};addr.sun_family=AF_UNIX;
    if(!path||!*path||strlen(path)>=sizeof(addr.sun_path))return;
    memcpy(addr.sun_path,path,strlen(path)+1);
    fd_=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0);
    if(fd_<0)return;
    constexpr char query[]="\"FocusedWindow\"\n\"FocusedOutput\"\n\"Layers\"\n";
    if(connect(fd_,reinterpret_cast<const sockaddr*>(&addr),sizeof(addr))<0||
       send(fd_,query,sizeof(query)-1,MSG_NOSIGNAL)!=ssize_t(sizeof(query)-1)){
        finish();return;
    }
    shutdown(fd_,SHUT_WR);
    due_=clockMs()+350;
}
void FocusedApp::pump(){
    if(fd_<0)return;
    if(clockMs()>=due_){finish();return;}
    std::array<char,2048> buf;
    for(;;){
        ssize_t n=recv(fd_,buf.data(),buf.size(),MSG_DONTWAIT);
        if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR))return;
        if(n<0||reply_.size()+size_t(n)>65536){finish();return;}
        reply_.append(buf.data(),size_t(n));
        size_t newline;
        while((newline=reply_.find('\n'))!=string::npos){
            reply_[newline]='\0';
            parse(reply_.c_str());
            reply_.erase(0,newline+1);
        }
        if(!n||(gotWindow_&&(!chat_||outputHeight_>0))){
            finish();
            return;
        }
    }
}
void FocusedApp::parse(const char *line){
    auto *doc=json_tokener_parse(line);
    if(!doc)return;
    auto *ok=json_object_object_get(doc,"Ok");
    json_object *win=nullptr;
    if(ok&&json_object_object_get_ex(ok,"FocusedWindow",&win)&&!win)noWindow_=true;
    if(win){
        gotWindow_=true;
        auto *id=json_object_object_get(win,"app_id");
        if(id&&json_object_is_type(id,json_type_string)){
            const char *name=json_object_get_string(id);
            chat_=!strcasecmp(name,"chatgpt")||!strcasecmp(name,"com.openai.chatgpt")||
                  !strcasecmp(name,"com.openai.chat")||!strcasecmp(name,"codex")||
                  !strcasecmp(name,"com.openai.codex");
        }
    }
    auto *output=ok?json_object_object_get(ok,"FocusedOutput"):nullptr;
    auto *logical=output?json_object_object_get(output,"logical"):nullptr;
    if(logical)outputHeight_=json_object_get_int(json_object_object_get(logical,"height"));
    auto *layers=ok?json_object_object_get(ok,"Layers"):nullptr;
    if(noWindow_&&json_object_is_type(layers,json_type_array)){
        for(size_t i=0;i<json_object_array_length(layers);++i){
            auto *layer=json_object_array_get_idx(layers,i);
            auto *name=json_object_get_string(json_object_object_get(layer,"namespace"));
            auto *kb=json_object_get_string(json_object_object_get(layer,"keyboard_interactivity"));
            if(name&&kb&&!strcmp(name,"noctalia-panel")&&!strcmp(kb,"Exclusive")){
                launcher_=true;
                break;
            }
        }
    }
    json_object_put(doc);
}
}
