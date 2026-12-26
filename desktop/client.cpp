#include "client.hpp"
#include "settings.hpp"
#include "vocabulary.hpp"
#include <algorithm>
#include <array>
#include <csignal>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <sys/stat.h>
#include <cstdlib>
#include <fcntl.h>
#include <memory>
#include <poll.h>
#include <spawn.h>
#include <stdexcept>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <json-c/json.h>
#include <glib.h>
namespace db {
int64_t clockMs(){
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
Paths::Paths(string dir):root(std::move(dir)) {
    const auto *data=getenv("XDG_DATA_HOME");
    const auto *home=getenv("HOME");
    assets=(data&&*data=='/'?string(data):string(home?home:"")+"/.local/share")+"/doubao-arch/assets";
    std::ifstream pin(root+"/python-path");
    if(!std::getline(pin,python) || python.empty() || python[0]!='/' || access(python.c_str(),X_OK))
        throw std::runtime_error("Python runtime unavailable");
}
string Paths::resource(const string &relative)const{
    string candidate=assets+"/"+relative;
    return access(candidate.c_str(),R_OK)==0?candidate:root+"/"+relative;
}
// This file is also compiled into the compatibility add-on. Never reap
// processes that were started by the host or other add-ons.
static std::vector<pid_t> &retired(){
    static std::vector<pid_t> list;
    return list;
}
Child::~Child(){ closeChannel(); }
void Child::closeChannel(){
    // No socket path or process-wide listener. EOF also cancels speech if
    // the frontend goes away without being able to send an explicit cancel.
    if(channel_>=0){::close(channel_);channel_=-1;}
    if(pid_>0){retired().push_back(pid_);pid_=-1;}
    collect();
}
void Child::collect() {
    std::erase_if(retired(),[](pid_t p){
        int status=waitpid(p,nullptr,WNOHANG);
        return status==p||(status<0&&errno==ECHILD);
    });
}
bool Child::start(std::vector<string> args) {
    closeChannel();collect();
    int fds[2];
    if(socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,fds)<0)return false;
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions,fds[1],0);
    posix_spawn_file_actions_addopen(&actions,1,"/dev/null",O_WRONLY,0);
    posix_spawn_file_actions_adddup2(&actions,1,2);
    posix_spawn_file_actions_addclosefrom_np(&actions,3);
    std::vector<char*> argv;
    for(auto &a:args) argv.push_back(a.data());
    argv.push_back(nullptr);
    std::vector<string> env={"PATH=/usr/bin","LANG=C.UTF-8"};
    for(auto *name:{"XDG_RUNTIME_DIR","HOME","XDG_DATA_HOME","XDG_CONFIG_HOME"}) if(auto *val=getenv(name))env.emplace_back(string(name)+"="+val);
    std::vector<char*> envp;
    for(auto &e:env)envp.push_back(e.data());
    envp.push_back(nullptr);
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    sigset_t empty; sigemptyset(&empty);
    posix_spawnattr_setsigmask(&attr,&empty);
    posix_spawnattr_setflags(&attr,POSIX_SPAWN_SETSIGMASK);
    int err=posix_spawn(&pid_,argv[0],&actions,&attr,argv.data(),envp.data());
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&actions);
    ::close(fds[1]);
    if(err){ ::close(fds[0]);pid_=-1;return false; }
    channel_=fds[0];return true;
}
bool Child::sendPacket(string_view s){
    return channel_>=0 && ::send(channel_,s.data(),s.size(),MSG_DONTWAIT|MSG_NOSIGNAL)==ssize_t(s.size());
}
Converter::Converter(const Paths &paths):paths_(paths){}
Converter::~Converter()=default;
bool Converter::start() {
    if(child_.fd()>=0)return true;
    auto &root=paths_.root;
    if(clockMs()-attempted_<250)return false;
    attempted_=clockMs();
    warm_=false;
    return child_.start({root+"/bin/engine",root+"/mac/OimeEngine-x86_64",root+"/dict","--serve"});
}
void Converter::primeInitials(){
    // Only fixed dictionary results are retained, never user text or context.
    // Reuse the worker already loaded by the startup check.
    for(int i=0;i<26;i++){
        if(!queryEngine(string(1,char('a'+i)),initials_[i]))break;
    }
    lastQuery_=clockMs();
}
bool Converter::queryEngine(const string &raw, Choices &out) {
    // The toolkit has a synchronous IPC contract. It can share the same
    // worker without ever reading a Wayland candidate reply as its own.
    if(!activeQuery_.empty()){
        Choices discard;
        if(readQuery(discard,true)!=Lookup::Ready)return false;
    }
    if(!sendQuery(raw,warm_?80:600))return false;
    return readQuery(out,true)==Lookup::Ready;
}
bool Converter::sendQuery(const string &raw,int64_t budget){
    if(!activeQuery_.empty()||raw.empty()||raw.size()>512)return false;
    if(!start()||!child_.sendPacket(raw)){close();return false;}
    activeQuery_=raw;
    lookupDeadline_=clockMs()+budget;
    return true;
}
Lookup Converter::readQuery(Choices &out,bool wait){
    out={};
    if(activeQuery_.empty())return Lookup::Failed;
    std::array<char,65537> buf;
    auto n=recv(child_.fd(),buf.data(),buf.size()-1,MSG_TRUNC|MSG_DONTWAIT);
    if(n<0&&(errno==EAGAIN||errno==EINTR)&&clockMs()<lookupDeadline_){
        if(!wait)return Lookup::Waiting;
        // Only startup and synchronous toolkit calls may wait here.
        // Native Wayland candidate selection is driven by the event loop.
        const auto end=std::min(lookupDeadline_,clockMs()+(warm_?80:600));
        pollfd p{child_.fd(),POLLIN,0};
        int rc;
        do {rc=poll(&p,1,std::max<int64_t>(0,end-clockMs()));}while(rc<0&&errno==EINTR&&clockMs()<end);
        if(rc>0)n=recv(child_.fd(),buf.data(),buf.size()-1,MSG_TRUNC|MSG_DONTWAIT);
    }
    if(n<=0||n>=ssize_t(buf.size())){close();return Lookup::Failed;}
    auto raw=std::move(activeQuery_);
    activeQuery_.clear();lookupDeadline_=0;
    buf[n]=0;warm_=true;
    std::unique_ptr<json_object,decltype(&json_object_put)> list(json_tokener_parse(buf.data()),json_object_put);
    if(!list||!json_object_is_type(list.get(),json_type_array)){close();return Lookup::Failed;}
    auto keys=raw.substr(0,raw.find('\t'));
    auto length=std::min<size_t>(96,json_object_array_length(list.get()));
    for(size_t i=0;i<length;++i){
        auto *item=json_object_array_get_idx(list.get(),i);
        if(!json_object_is_type(item,json_type_array)||json_object_array_length(item)<2)continue;
        const char *value=json_object_get_string(json_object_array_get_idx(item,0));
        int used=json_object_get_int(json_object_array_get_idx(item,1));
        if(!value||!*value||!g_utf8_validate(value,-1,nullptr)||used<=0||size_t(used)>keys.size())continue;
        string text(value);
        if(text.size()>256||text.find_first_of("\r\n\t")!=string::npos)continue;
        if(i==0 && json_object_array_length(item)>2) {
            const char *spelling=json_object_get_string(json_object_array_get_idx(item,2));
            if(spelling) {
                string display(spelling),plain;
                for(char c:display)if(c!='\'')plain+=c;
                if(plain==keys&&display.size()<=128)out.reading=display;
            }
        }
        out.items.push_back({std::move(text),size_t(used)});
    }
    return Lookup::Ready;
}
void Converter::addVocabulary(const string &request,Choices &out){
    auto keys=request.substr(0,request.find('\t'));
    if(out.reading.empty())out.reading=keys;
    if(keys.size()>=3&&keys.front()!='~'){
        // A download publishes a fresh index atomically. Keep the old mapping
        // until the next lookup after the replacement, without a service restart.
        auto now=clockMs();
        if(!words_||now>=recheckWords_){
            recheckWords_=now+350;
            auto path=paths_.resource("vocabulary/pinyin.dba");
            struct stat info{};
            auto inode=stat(path.c_str(),&info)==0?uint64_t(info.st_ino):0;
            if(!words_||inode!=wordsInode_){
                words_=std::make_unique<Vocabulary>(path);
                wordsInode_=inode;
            }
        }
        words_->merge(keys,out,settings().vocabulary);
    }
}
bool Converter::initialPreview(const string &request,Choices &out) const {
    auto end=request.find('\t');
    auto length=end==string::npos?request.size():end;
    if(warm_||length!=1||request[0]<'a'||request[0]>'z')return false;
    const auto &preview=initials_[request[0]-'a'];
    if(preview.items.empty())return false;
    out=preview;
    return true;
}
bool Converter::query(const string &raw,Choices &out){
    out={};
    if(raw.empty()||raw.size()>512)return true;
    lastQuery_=clockMs();
    if(!queryEngine(raw,out))return false;
    addVocabulary(raw,out);
    return true;
}
bool Converter::beginLookup(const string &raw){
    lastQuery_=clockMs();
    return sendQuery(raw,warm_?400:1200);
}
Lookup Converter::finishLookup(Choices &out){
    const auto request=activeQuery_;
    auto state=readQuery(out,false);
    if(state==Lookup::Ready)addVocabulary(request,out);
    return state;
}
void Converter::prepareKeyboard(){
    // Spawn asynchronously on focus rather than loading the lexicon
    // synchronously inside the first key. Keep the usual idle release.
    if(child_.fd()<0&&start())lastQuery_=clockMs();
}
void Converter::releaseIdle(int64_t now){
    // The shared engine starts in tens of milliseconds. A quiet desktop
    // should not retain either engine or mapped vocabulary pages indefinitely.
    if(child_.fd()>=0&&now-lastQuery_>=30000){
        close();
        words_.reset();
    }
    maintainAnalyzer();
}
void Converter::maintainAnalyzer(){
    if(analyzer_.fd()<0)return;
    const auto &cfg=settings();
    pollfd event{analyzer_.fd(),0,0};
    if(!cfg.entities ||
        (poll(&event,1,0)>0 && (event.revents&(POLLERR|POLLHUP|POLLNVAL))))analyzer_.closeChannel();
}
uint64_t Converter::analyze(const string &text) {
    if(text.empty()||text.size()>768||clockMs()<analyzerRetry_)return 0;
    // No synchronous wait on the NER process from the typing path.
    maintainAnalyzer();
    if(analyzer_.fd()<0){
        const auto &r=paths_.root;
        auto folder=paths_.resource("models/context");
        if(access((folder+"/ner_model").c_str(),R_OK)!=0)return 0;
        if(!analyzer_.start({r+"/bin/context",r+"/mac/DoubaoIme-x86_64",folder})){
            analyzerRetry_=clockMs()+5000;return 0;
        }
    }
    uint64_t id=++nextAnalysis_;
    string packet(reinterpret_cast<const char*>(&id),sizeof id);
    packet+=text;
    if(!analyzer_.sendPacket(packet)){analyzer_.closeChannel();analyzerRetry_=clockMs()+1200;return 0;}
    return id;
}
bool Converter::pollTerms(uint64_t request,std::vector<Topic> &out){
    if(!request||analyzer_.fd()<0)return false;
    bool ready=false;
    std::array<char,24577> buffer;
    for(int step=0;step<32;++step){
        auto n=recv(analyzer_.fd(),buffer.data(),buffer.size()-1,MSG_DONTWAIT|MSG_TRUNC);
        if(n<=0){if(n==0)analyzer_.closeChannel();break;}
        if(n>=ssize_t(buffer.size()))continue;
        buffer[n]=0;
        std::unique_ptr<json_object,decltype(&json_object_put)> result(json_tokener_parse(buffer.data()),json_object_put);
        if(!result||json_object_get_uint64(json_object_object_get(result.get(),"id"))!=request)continue;
        auto *items=json_object_object_get(result.get(),"items");
        if(!json_object_is_type(items,json_type_array))continue;
        out.clear();
        for(size_t i=0;i<std::min<size_t>(20,json_object_array_length(items));++i){
            auto *entry=json_object_array_get_idx(items,i);
            auto *word=json_object_get_string(json_object_object_get(entry,"word"));
            auto *kind=json_object_get_string(json_object_object_get(entry,"kind"));
            auto *codes=json_object_object_get(entry,"pinyin");
            if(!word||!kind||!g_utf8_validate(word,-1,nullptr)||!json_object_is_type(codes,json_type_array))continue;
            Topic term{word,{},strcmp(kind,"TERM")!=0};
            for(size_t c=0;c<json_object_array_length(codes);++c)
                if(auto *v=json_object_get_string(json_object_array_get_idx(codes,c)))term.codes.emplace_back(v);
            out.push_back(std::move(term));
        }
        ready=true;
    }
    return ready;
}
bool Dictation::start(bool held,const VoiceHints &hotwords) {
    if(running())return false;
    inlineText=preview=false;draft.clear();seconds=level=0;
    hold=held;
    stopping=false;
    // Both gestures share one microphone. The controller finalizes at one
    // hour and by sample count. Leave a short margin for opening the device.
    deadline=clockMs()+3600000+5000;
    if(!child_.start({paths_.python,"-I",paths_.root+"/speech.py","--control"}))return false;
    auto *hints=json_object_new_object();
    if(!settings().online&&settings().voiceContext){
        auto *terms=json_object_new_array();
        for(const auto &word:hotwords.terms)json_object_array_add(terms,json_object_new_string(word.c_str()));
        json_object_object_add(hints,"terms",terms);
        if(!hotwords.recent.empty())json_object_object_add(hints,"recent",json_object_new_string(hotwords.recent.c_str()));
    }
    string packet=string("H")+json_object_to_json_string_ext(hints,JSON_C_TO_STRING_PLAIN);
    json_object_put(hints);
    if(child_.sendPacket(packet))return true;
    close();return false;
}
bool Dictation::finish(){
    if(!running()||stopping)return false;
    draining();
    return child_.sendPacket("S");
}
void Dictation::draining(){
    stopping=true;
    // A stop close to an internal handoff may have two results in flight.
    deadline=clockMs()+90000;
}
void Dictation::close(){
    if(running())child_.sendPacket("C");
    child_.closeChannel();
    hold=stopping=inlineText=preview=false;draft.clear();seconds=level=0;
    deadline=0;
}
}
