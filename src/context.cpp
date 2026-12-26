// ABI adapter for the original Intel 1010305 segmentation and NER module.
// Input is the bounded history of *confirmed* words on one focused input,
// never an application's surrounding text. The process has no network access.
#include "darwin.hpp"
#include <array>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <poll.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>
#include <json-c/json.h>

using std::string;
using std::vector;
namespace {
struct Entity {
    uint32_t wordIndex;
    uint32_t padding;
    vector<string> parts;
    string kind;
};
struct Analysis {vector<string> words;vector<Entity> entities;};
static_assert(sizeof(Entity)==56&&sizeof(Analysis)==48);

struct Reading {
    std::unordered_map<string,vector<string>> syllables;
    explicit Reading(const string &path) {
        std::ifstream file(path+"/pinyin_dict/hzpy-utf8.txt");
        string line;
        while(std::getline(file,line)){
            if(line.starts_with("\xef\xbb\xbf"))line.erase(0,3);
            auto a=line.find(','),b=line.find(',',a+1);
            if(a==string::npos||b==string::npos)continue;
            string hz=line.substr(0,a),py=line.substr(a+1,b-a-1);
            if(py.empty()||py.size()>8||py.find_first_not_of("abcdefghijklmnopqrstuvwxyz")!=string::npos)continue;
            auto &v=syllables[hz];
            if(v.size()<3&&std::find(v.begin(),v.end(),py)==v.end())v.push_back(py);
        }
        if(syllables.size()<5000)_Exit(77);
    }
    vector<string> spell(const string &word) const {
        vector<string> results={""};
        for(size_t i=0;i<word.size();){
            auto h=static_cast<unsigned char>(word[i]);
            auto len=h<128?1u:h<224?2u:h<240?3u:4u;
            if(i+len>word.size())return {};
            string part=word.substr(i,len);i+=len;
            if(len==1){
                if(h>='A'&&h<='Z')h+=32;
                if(h>='a'&&h<='z'){for(auto &s:results)s+=char(h);continue;}
                if(h==' ')continue;
                return {};
            }
            auto it=syllables.find(part);
            if(it==syllables.end())return {};
            vector<string> next;
            for(const auto &old:results){
                for(const auto &syll:it->second){
                    next.push_back(old+syll);
                    if(next.size()>=12)break;
                }
                if(next.size()>=12)break;
            }
            results.swap(next);
        }
        return results;
    }
};

class Extractor {
    Image image;
    void *cut=nullptr;
    Reading readings;
public:
    Extractor(const char *binary,const string &dir):image(binary),readings(dir){
        restrictEngine(dir.c_str());
        image.initialize();
        cut=image.at<void*()>(0x55f910)();
        if(!cut||!image.at<bool(void*,const string&,int)>(0x55fc70)(cut,dir+"/cppjieba_dict",0))_Exit(74);
        if(!image.at<bool(void*,const string&)>(0x560230)(cut,dir+"/ner_model"))_Exit(75);
        auto *mapping=image.at<void*()>(0x55bb50)();
        image.at<void(void*,const string&)>(0x55bc50)(mapping,dir+"/pinyin_dict");
    }
    string analyze(const string &text,uint64_t id) {
        Analysis result=image.at<Analysis(void*,const string&)>(0x560340)(cut,text);
        auto *out=json_object_new_object();
        auto *items=json_object_new_array();
        json_object_object_add(out,"id",json_object_new_uint64(id));
        json_object_object_add(out,"items",items);
        vector<string> seen;
        auto append=[&](const string &word,const string &role) {
            if(seen.size()>=20||word.size()<4||word.size()>78||word.find('\0')!=string::npos ||
                std::find(seen.begin(),seen.end(),word)!=seen.end())return;
            auto codes=readings.spell(word);
            if(codes.empty()||codes[0].size()<3||codes[0].size()>60)return;
            seen.push_back(word);
            auto *element=json_object_new_object();
            json_object_object_add(element,"word",json_object_new_string(word.c_str()));
            json_object_object_add(element,"kind",json_object_new_string(role.c_str()));
            auto *r=json_object_new_array();
            for(auto &s:codes)json_object_array_add(r,json_object_new_string(s.c_str()));
            json_object_object_add(element,"pinyin",r);
            json_object_array_add(items,element);
        };
        std::stable_sort(result.entities.begin(),result.entities.end(),[](auto const &a,auto const &b){return a.wordIndex>b.wordIndex;});
        for(auto &e:result.entities){
            string word;
            for(auto &p:e.parts)word+=p;
            append(word,e.kind);
        }
        for(auto w=result.words.rbegin();w!=result.words.rend();++w){
            if(w->size()>=9||w->find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ")==string::npos)
                append(*w,"TERM");
        }
        string data=json_object_to_json_string_ext(out,JSON_C_TO_STRING_PLAIN);
        json_object_put(out);
        return data;
    }
};
}
int main(int argc,char **argv){
    if(argc!=3)return 64;
    bool serve=false;
    int type=0;socklen_t size=sizeof(type);
    if(getsockopt(0,SOL_SOCKET,SO_TYPE,&type,&size)==0 && type==SOCK_SEQPACKET)serve=true;
    int out=serve?-1:dup(1);
    if(!freopen("/dev/null","w",stdout))return 70;
    if(!getenv("DBA_TRACE")&&!freopen("/dev/null","w",stderr))return 70;
    Extractor extractor(argv[1],argv[2]);
    std::array<char,1025> buffer{};
    if(!serve){
        auto n=fread(buffer.data(),1,1024,stdin);
        if(!n)return 0;
        string result=extractor.analyze(string(buffer.data(),n),1);
        dprintf(out,"%s\n",result.c_str());_Exit(0);
    }
    for(;;){
        pollfd fd{0,POLLIN,0};
        if(poll(&fd,1,20000)<=0)break;
        auto n=recv(0,buffer.data(),1024,MSG_TRUNC);
        if(n<=8||n>1024)break;
        uint64_t id=0;memcpy(&id,buffer.data(),8);
        string result=extractor.analyze(string(buffer.data()+8,n-8),id);
        if(send(0,result.data(),result.size(),MSG_NOSIGNAL)!=ssize_t(result.size()))break;
    }
    _Exit(0);
}
