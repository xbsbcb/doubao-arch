#include "darwin.hpp"
#include <cerrno>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <unistd.h>
#include <json-c/json.h>
#include <openssl/sha.h>

// OimeEngine.framework 1010305, Intel C++ ABI. Functions return their
// native objects, which never cross the IPC boundary.
namespace {
struct Engine {
    Image image;
    void *handle{};
    explicit Engine(const char *file,const std::string &dict):image(file) {
        restrictEngine(dict.c_str());
        image.initialize();
        handle=image.at<void*(int)>(0x147a80)(0); // EngineType::Pinyin
        if(!handle)_Exit(72);
        void *diagnostics[3]={};
        int code=image.at<int(void*,const std::string&,void*)>(0x2268d0)(handle,dict,diagnostics);
        if(code || diagnostics[0]!=diagnostics[1])_Exit(73);
        image.at<void(void*,unsigned)>(0x234100)(handle,96);
    }

    std::string convert(const std::string &request) {
        // The caller sends only text produced by this input session. Never
        // read application documents, clipboard data, or previous IM state.
        auto delimiter=request.find('\t');
        auto keys=request.substr(0,delimiter);
        auto context=delimiter==std::string::npos?std::string():request.substr(delimiter+1);
        if(context.size()>384||context.find('\0')!=std::string::npos)return "[]";
        image.at<void(void*)>(0x2403c0)(handle);
        if(!context.empty())image.at<void(void*,const std::string&)>(0x241410)(handle,context);
        const bool assoc=keys.starts_with("~")&&keys.size()>1;
        if(assoc && (keys.size()>512||keys.find('\0')!=std::string::npos))return "[]";
        if(!assoc && (keys.empty()||keys.size()>64||keys.find_first_not_of("abcdefghijklmnopqrstuvwxyz'")!=std::string::npos ||
           keys.front()=='\'' || keys.find("''")!=std::string::npos))return "[]";
        auto result=assoc?image.at<void*(void*,const std::string&,int)>(0x2508f0)(handle,keys.substr(1),-1):
            image.at<void*(void*,const std::string&)>(0x227590)(handle,keys);
        if(!result)return "[]";
        unsigned count=image.at<unsigned(void*)>(0x29ee20)(result);
        auto *list=json_object_new_array();
        for(unsigned i=0;i<count&&i<96;++i) {
            void *cand=image.at<void*(void*,unsigned)>(0x29ee40)(result,i);
            if(!cand)continue;
            auto word=image.at<std::string(void*)>(0x16b030)(cand);
            auto consumed=assoc?std::string{}:image.at<std::string(void*)>(0x16acb0)(cand);
            if(word.empty()||word.size()>256||word.find('\0')!=std::string::npos)continue;
            if(consumed.empty()||!keys.starts_with(consumed))consumed=keys;
            auto *entry=json_object_new_array();
            json_object_array_add(entry,json_object_new_string(word.c_str()));
            json_object_array_add(entry,json_object_new_int(static_cast<int>(consumed.size())));
            if(!i && !assoc) {
                auto display=image.at<std::string(void*)>(0x16ac90)(cand);
                json_object_array_add(entry,json_object_new_string(display.c_str()));
            }
            json_object_array_add(list,entry);
        }
        std::string data=json_object_to_json_string_ext(list,JSON_C_TO_STRING_PLAIN);
        json_object_put(list);
        image.at<void(void*)>(0x226c30)(handle);
        return data;
    }
};
}
int main(int argc,char **argv) {
    if(argc<4)return 64;
    bool server=!strcmp(argv[3],"--serve");
    // No vendor diagnostics reach the desktop, logs, or protocol.
    int out=server?-1:dup(STDOUT_FILENO);
    if(!freopen("/dev/null","w",stdout))return 70;
    if(!getenv("DBA_TRACE")&&!freopen("/dev/null","w",stderr))return 70;
    Engine engine(argv[1],argv[2]);
    if(server){
        char buf[512];
        for(;;) {
            ssize_t n=recv(0,buf,sizeof(buf),MSG_TRUNC);
            if(n<0 && errno==EINTR)continue;
            if(n<=0||n>512)break;
            auto reply=engine.convert(std::string(buf,n));
            if(send(0,reply.data(),reply.size(),MSG_NOSIGNAL)!=static_cast<ssize_t>(reply.size()))break;
        }
    }else{
        for(int k=3;k<argc;++k) dprintf(out,"%s\n",engine.convert(argv[k]).c_str());
    }
    _Exit(0);
}
