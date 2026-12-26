#include "darwin.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <cmath>
#include <set>
#include <poll.h>
#include <string>
#include <vector>
#include <unistd.h>
#include <json-c/json.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <openssl/sha.h>

// Built-in models keep their release pins. An individually imported file is
// bound to its own SHA-256, recorded when the user validated the local copy.
static bool pinnedModel(const char *path,const char *importPin) {
    int file=open(path,O_RDONLY|O_CLOEXEC);
    struct stat s{};
    if(file<0)return false;
    char magic[5];
    if(fstat(file,&s) || !S_ISREG(s.st_mode) || s.st_size<24 ||
       pread(file,magic,sizeof(magic),0)!=sizeof(magic) || memcmp(magic,"FLUTE",5) ||
       (!importPin&&s.st_size!=185377526&&s.st_size!=463455256&&s.st_size!=1487023817)){
        close(file);return false;
    }
    auto *raw=static_cast<unsigned char*>(mmap(nullptr,s.st_size,PROT_READ,MAP_PRIVATE,file,0));
    close(file);
    if(raw==MAP_FAILED)return false;
    unsigned char digest[32]; char hex[65];
    SHA256(raw,s.st_size,digest);
    munmap(raw,s.st_size);
    for(int i=0;i<32;++i)snprintf(hex+2*i,3,"%02x",digest[i]);
    if(importPin)return strlen(importPin)==64&&!strcmp(hex,importPin);
    return !strcmp(hex,"b9dc01cefd64d493a6dfdb326bd7ed83082ed0e441000fe28096b5d2def2a4fc") ||
           !strcmp(hex,"4a4ba695eb92f6f64b7cc15684f365ff0e2333184ea3b4682cc2bc7388b5bb49") ||
           !strcmp(hex,"3a46e175f322822f368d970580271888383cc571996776754a17af669b48867d");
}
static void collect(const std::string &message, std::map<int,std::string> &sentences) {
    auto *obj=json_tokener_parse(message.c_str());
    if(getenv("DBA_TRACE")){
        auto *extra=json_object_object_get(obj,"extra");
        const char *version=json_object_get_string(json_object_object_get(extra,"model_version"));
        static bool printed=false;
        if(version&&!printed){fprintf(stderr,"Voice runtime model: %s\n",version);printed=true;}
    }
    auto *results=json_object_object_get(obj,"results");
    if(json_object_is_type(results,json_type_array)) {
        for(size_t i=0;i<json_object_array_length(results);++i){
            auto *item=json_object_array_get_idx(results,i);
            auto *flag=json_object_object_get(item,"is_interim");
            auto *text=json_object_object_get(item,"text");
            if(!flag || json_object_get_boolean(flag) || !json_object_is_type(text,json_type_string))continue;
            // General restarts the result index at zero after a pause. The
            // segment's start time stays on the original recording timeline.
            const int index=json_object_get_int(json_object_object_get(item,"index"));
            auto *start=json_object_object_get(item,"start_time");
            const double seconds=start?json_object_get_double(start):double(index);
            if(!std::isfinite(seconds)||seconds<0||seconds>125)continue;
            int key=int(std::lround(seconds*1000));
            if(*json_object_get_string(text))sentences[key]=json_object_get_string(text);
        }
    }
    if(obj)json_object_put(obj);
}
int main(int argc,char **argv) {
    if(argc<3 || argc>5)return 64;
    // Use a private inherited pipe for optional hotwords, never the argv,
    // filesystem or journal. Keep the legacy raw PCM command compatible.
    const int contextFd=argc>=4?atoi(argv[3]):-1;
    if(argc>=4&&contextFd<3)return 64;
    const std::string model=argv[2];
    if(!pinnedModel(model.c_str(),argc==5?argv[4]:nullptr))return 65;
    // Validation exposes only a numeric status. No diagnostic traces, audio,
    // filenames or prompt contents are written to the desktop journal.
    int statusFd=getenv("DBA_MODEL_CHECK")?dup(STDERR_FILENO):-1;
    int output=dup(STDOUT_FILENO);
    if(output<0 || !freopen("/dev/null","w",stdout))return 70;
    if(!getenv("DBA_TRACE")&&!freopen("/dev/null","w",stderr))return 70;
    Image image(argv[1]);
    restrictEngine(model.c_str());
    image.initialize();
    // Release-specific FluteManager / FluteAsr ABI. The official loader
    // receives its unmodified model file, and owns its working memory.
    alignas(16) std::array<unsigned char,128> manager{};
    image.at<void(void*)>(0x581ad0)(manager.data());
    int loaded=image.at<int(void*,const std::string&)>(0x582270)(manager.data(),model);
    if(statusFd>=0){dprintf(statusFd,"load=%d\n",loaded);close(statusFd);}
    if(loaded)_Exit(72);
    auto *executor=image.at<void*(void*)>(0x582680)(manager.data());
    if(!executor)_Exit(73);
    alignas(16) std::array<unsigned char,80> session{};
    image.at<void(void*,void*)>(0x580f30)(session.data(),executor);
    if(image.at<int(void*)>(0x580fe0)(session.data()))_Exit(74);
    // The local entity recognizer can run in parallel with the main
    // model load. Do not block speech for late or unavailable hints.
    std::string context;
    if(contextFd>=3){
        pollfd ready{contextFd,POLLIN,0};
        if(poll(&ready,1,90)>0){
            std::array<char,8193> packet{};
            ssize_t n=read(contextFd,packet.data(),packet.size()-1);
            if(n>0)context.assign(packet.data(),n);
        }
        close(contextFd);
    }
    if(image.at<int(void*,const std::string&)>(0x581020)(session.data(),context))_Exit(75);
    std::array<char,3200> samples;
    std::map<int,std::string> sentences;
    const bool segmented=getenv("DBA_SEGMENTS")!=nullptr;
    std::set<int> sent;
    size_t total=0;
    for(;;){
        auto n=fread(samples.data(),1,samples.size(),stdin);
        total+=n;
        if(ferror(stdin)||n%2||total>32000*125)_Exit(76);
        std::string chunk(samples.data(),n);
        if(image.at<int(void*,const std::string&,bool)>(0x581390)(session.data(),chunk,n==0))_Exit(77);
        int status=0;
        auto frames=image.at<std::vector<std::string>(void*,int*)>(0x581500)(session.data(),&status);
        if(status)_Exit(78);
        for(const auto &frame:frames) if(!frame.empty())collect(frame,sentences);
        if(segmented&&n){
            // Confirmed sentences travel independently of interim hypotheses.
            // Use one JSON string per line to preserve punctuation and newlines.
            for(const auto &[i,part]:sentences)if(sent.insert(i).second){
                if(part.size()>16000)_Exit(79);
                auto *value=json_object_new_string_len(part.data(),int(part.size()));
                if(dprintf(output,"D%s\n",json_object_to_json_string_ext(value,JSON_C_TO_STRING_PLAIN))<0)_Exit(80);
                json_object_put(value);
            }
        }
        if(!n)break;
    }
    std::string result;
    for(const auto &[i,part]:sentences)if(!sent.count(i))result+=part;
    if(segmented){
        if(result.size()>16000)_Exit(79);
        auto *value=json_object_new_string_len(result.data(),int(result.size()));
        if(dprintf(output,"F%s\n",json_object_to_json_string_ext(value,JSON_C_TO_STRING_PLAIN))<0)_Exit(80);
        json_object_put(value);
        _Exit(0);
    }
    if(result.size()>16000)_Exit(79);
    if(!result.empty()&&write(output,result.data(),result.size())!=ssize_t(result.size()))_Exit(80);
    _Exit(0);
}
