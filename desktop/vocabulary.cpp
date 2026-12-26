#include "vocabulary.hpp"
#include <algorithm>
#include <cstring>
#include <fcntl.h>
#include <glib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
namespace db {
Vocabulary::Vocabulary(const string &path) {
    int fd=open(path.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0)return;
    struct stat info{};
    if(fstat(fd,&info)||!S_ISREG(info.st_mode)||info.st_size<32||info.st_size>1024*1024*512){
        close(fd);return;
    }
    length_=size_t(info.st_size);
    auto *data=static_cast<const unsigned char*>(mmap(nullptr,length_,PROT_READ,MAP_PRIVATE,fd,0));
    close(fd);
    if(data==MAP_FAILED)return;
    if(memcmp(data,"DBALEX1\0",8)!=0){munmap(const_cast<unsigned char*>(data),length_);return;}
    memcpy(&entries_,data+8,4);
    const size_t first=16+(size_t(entries_)+1)*sizeof(uint32_t);
    if(first>=length_||!entries_){munmap(const_cast<unsigned char*>(data),length_);return;}
    bytes_=data;
    table_=reinterpret_cast<const uint32_t*>(data+16);
    pool_=data+first;
    poolSize_=length_-first;
}
Vocabulary::~Vocabulary(){
    if(bytes_)munmap(const_cast<unsigned char*>(bytes_),length_);
}
std::string_view Vocabulary::codeAt(uint32_t i) const {
    const size_t a=table_[i],b=table_[i+1];
    if(a>=b||b>poolSize_)return {};
    const auto *end=static_cast<const unsigned char*>(memchr(pool_+a,0,std::min(size_t(65),b-a)));
    if(!end)return {};
    return {reinterpret_cast<const char*>(pool_+a),size_t(end-pool_-a)};
}
void Vocabulary::merge(std::string_view code,Choices &out,int mask)const{
    if(!available()||!mask||code.size()<3||code.size()>64)return;
    // Keep manually supplied syllable boundaries unambiguous.
    if(code.find_first_not_of("abcdefghijklmnopqrstuvwxyz")!=string_view::npos)return;
    uint32_t lo=0,hi=entries_;
    while(lo<hi) {
        auto mid=lo+(hi-lo)/2;
        if(codeAt(mid)<code)lo=mid+1;
        else hi=mid;
    }
    if(lo>=entries_||codeAt(lo)!=code)return;
    const auto *p=pool_+table_[lo]+code.size()+1;
    const auto *end=pool_+table_[lo+1];
    const bool hadWhole=!out.items.empty()&&out.items.front().consumed==code.size()&&out.items.front().word!=code;
    size_t placed=0,previous=0;
    while(end-p>=3 && placed<5){
        int groups=p[0],score=p[1],n=p[2];p+=3;
        if(end-p<n)break;
        string word(reinterpret_cast<const char *>(p),n);p+=n;
        if(!(groups&mask)||!n||!g_utf8_validate(word.data(),n,nullptr))continue;
        const size_t units=g_utf8_strlen(word.c_str(),n);
        bool curated=score>=150;
        bool domain=(groups&(2|4|8))!=0;
        if(code.size()<5&&!curated&&score<80)continue;
        if(units<3&&score<57&&code.size()<7)continue;
        // A curated English product name on its exact spelling can lead.
        // Otherwise preserve the engine's first match when it covers all input.
        size_t index=0;
        if(!out.items.empty()){
            if(curated&&score>=175&&code.size()>=4)index=0;
            else if(!hadWhole&&code.size()>=7&&units>=3&&(score>=52||domain))index=0;
            else if(curated||(units>=4 && code.size()>=9 && (score>=50||domain)))index=1;
            else if(units>=3 && (score>=58||domain))index=2;
            else index=4;
        }
        if(placed)index=std::max(index,previous+1);
        auto found=std::find_if(out.items.begin(),out.items.end(),[&](const Candidate &v){return v.word==word;});
        if(found!=out.items.end()){
            if(size_t(found-out.items.begin())<=index||found->consumed!=code.size())continue;
            out.items.erase(found);
        }
        index=std::min(index,out.items.size());
        out.items.insert(out.items.begin()+index,{std::move(word),code.size()});
        previous=index; ++placed;
    }
}
}
