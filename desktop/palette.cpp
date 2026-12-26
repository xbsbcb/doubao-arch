#include "palette.hpp"
#include "client.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <charconv>
#include <sys/stat.h>
namespace db {
namespace {
string contents(const string &name){
    std::ifstream f(name,std::ios::binary);
    if(!f)return {};
    string body(65536,'\0');
    f.read(body.data(),body.size());body.resize(f.gcount());
    return body;
}
std::optional<unsigned> color(const string &body,string_view tag){
    auto pos=body.find(tag);
    if(pos==string::npos)return {};
    pos+=tag.size();
    while(pos<body.size()&&(body[pos]==' '||body[pos]=='\t'||body[pos]=='"'))++pos;
    if(pos+7>body.size()||body[pos]!='#')return {};
    unsigned result=0;
    auto hex=body.data()+pos+1;
    auto parsed=std::from_chars(hex,hex+6,result,16);
    if(parsed.ec!=std::errc()||parsed.ptr!=hex+6)return {};
    return result;
}
unsigned blend(unsigned base,unsigned ink,int percent){
    unsigned result=0;
    for(auto shift : {0,8,16}){
        unsigned c=(((base>>shift)&255)*(100-percent)+((ink>>shift)&255)*percent+50)/100;
        result|=c<<shift;
    }
    return result;
}
}
const Palette &palette(){
    static Palette current;
    static int64_t next=0;
    static const string home=getenv("HOME")?getenv("HOME"):"";
    static const string cfg=getenv("XDG_CONFIG_HOME")&&getenv("XDG_CONFIG_HOME")[0]=='/' ?
        getenv("XDG_CONFIG_HOME"):home+"/.config";
    static const string data=getenv("XDG_DATA_HOME")&&getenv("XDG_DATA_HOME")[0]=='/' ?
        getenv("XDG_DATA_HOME"):home+"/.local/share";
    static const string theme=data+"/fcitx5/themes/nyxmellow/";
    static const std::array<string,5> files={theme+"theme.conf",theme+"panel.svg",theme+"highlight.svg",
        cfg+"/gtk-4.0/noctalia.css",cfg+"/niri/noctalia.kdl"};
    static std::array<int64_t,5> last{};
    const auto now=clockMs();
    if(now<next)return current;
    next=now+450;
    std::array<int64_t,5> versions{};
    for(size_t i=0;i<files.size();i++){
        struct stat st{};
        if(!stat(files[i].c_str(),&st))versions[i]=st.st_mtim.tv_sec*1000000000LL+st.st_mtim.tv_nsec;
    }
    if(versions==last)return current;
    const auto css=contents(files[3]),conf=contents(files[0]),niri=contents(files[4]);
    const auto panel=contents(files[1]),highlight=contents(files[2]);
    auto primary=color(niri,"active-color");
    if(!primary)primary=color(css,"@define-color accent_bg_color ");
    if(!primary)primary=color(highlight,"fill=");
    auto fg=color(conf,"NormalColor=");
    if(!fg)fg=color(css,"@define-color window_fg_color ");
    auto onPrimary=color(conf,"HighlightCandidateColor=");
    if(!onPrimary)onPrimary=color(css,"@define-color accent_fg_color ");
    auto bg=color(panel,"fill=");
    if(!bg)bg=color(css,"@define-color popover_bg_color ");
    // A template update writes several files. Keep the prior complete set
    // until the independent generated foreground + highlight agree.
    if(!primary||!fg||!onPrimary||!bg)return current;
    if(auto highlightColor=color(highlight,"fill=");highlightColor&&*highlightColor!=*primary&&current.dynamic)return current;
    Palette p;
    p.dynamic=true;p.background=*bg;p.foreground=*fg;p.primary=*primary;
    p.selected=*primary;p.onSelected=*onPrimary;
    p.muted=blend(*bg,*fg,74);p.outline=blend(*bg,*fg,26);p.separator=blend(*bg,*fg,14);
    p.voice=color(css,"--success-color:").value_or(*primary);
    p.error=color(css,"@define-color error_bg_color ").value_or(0xff827f);
    p.bar=blend(*bg,*fg,33);
    current=p;last=versions;
    return current;
}
}
