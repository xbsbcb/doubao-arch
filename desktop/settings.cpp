#include "settings.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <json-c/json.h>
#include <glib.h>
#include <xkbcommon/xkbcommon-keysyms.h>
namespace db {
Shortcut Shortcut::parse(const string &name) {
    Shortcut key;
    size_t start=0;
    for(;;){
        auto end=name.find('+',start);
        string field=name.substr(start,end-start);
        if(end==string::npos){
            if(field.empty()||field=="off")return {};
            key.key=xkb_keysym_to_lower(xkb_keysym_from_name(field.c_str(),XKB_KEYSYM_CASE_INSENSITIVE));
            break;
        }
        if(field=="Control")key.modifiers|=4;
        else if(field=="Shift")key.modifiers|=1;
        else if(field=="Alt")key.modifiers|=8;
        else if(field=="Super")key.modifiers|=64;
        else return {};
        start=end+1;
    }
    return key;
}
bool Shortcut::released(uint32_t sym)const{
    return key&&key==xkb_keysym_to_lower(sym);
}
bool Shortcut::onlyModifier()const{
    return (key>=XKB_KEY_Shift_L&&key<=XKB_KEY_Hyper_R)||key==XKB_KEY_ISO_Level3_Shift;
}
bool Shortcut::matches(uint32_t sym,unsigned mods)const{
    if(!released(sym))return false;
    if(key==XKB_KEY_Shift_L||key==XKB_KEY_Shift_R)mods&=~1;
    if(key==XKB_KEY_Control_L||key==XKB_KEY_Control_R)mods&=~4;
    if(key==XKB_KEY_Alt_L||key==XKB_KEY_Alt_R)mods&=~8;
    if(key==XKB_KEY_Super_L||key==XKB_KEY_Super_R)mods&=~64;
    return (mods&77)==modifiers;
}
bool Settings::languageTap(uint32_t sym)const{
    return (sym==XKB_KEY_Shift_L&&(tap=="both"||tap=="left")) ||
           (sym==XKB_KEY_Shift_R&&(tap=="both"||tap=="right"));
}
const Settings &settings(){
    static Settings config;
    static const string path=[]{
        const auto *cfg=getenv("XDG_CONFIG_HOME");
        string base=cfg&&*cfg=='/' ? string(cfg):string(getenv("HOME")?getenv("HOME"):"")+"/.config";
        return base+"/doubao-arch/settings.json";
    }();
    static uint64_t stamp=0;
    static int64_t next=0;
    const auto now=clockMs();
    if(now<next)return config;
    next=now+175;
    struct stat st{};
    if(stat(path.c_str(),&st)||st.st_size>1024*1024){
        if(stamp){config=Settings{};stamp=0;}
        return config;
    }
    uint64_t version=st.st_mtim.tv_sec*1000000000ULL+st.st_mtim.tv_nsec;
    if(version==stamp)return config;
    auto *doc=json_object_from_file(path.c_str());
    if(!doc||json_object_get_type(doc)!=json_type_object){if(doc)json_object_put(doc);return config;}
    Settings s;
    auto *keys=json_object_object_get(doc,"keys");
    auto apply=[&](const char *name,Shortcut &key){
        if(auto *value=json_object_object_get(keys,name);json_object_is_type(value,json_type_string))
            key=Shortcut::parse(json_object_get_string(value));
    };
    apply("hold",s.hold);apply("toggle",s.toggle);apply("language",s.language);
    apply("cancel",s.cancel);apply("previous",s.previous);apply("next",s.next);
    if(auto *e=json_object_object_get(doc,"shift");json_object_is_type(e,json_type_string))s.tap=json_object_get_string(e);
    if(auto *e=json_object_object_get(doc,"fixed_chat_panel");json_object_is_type(e,json_type_boolean))
        s.fixedChatPanel=json_object_get_boolean(e);
    if(auto *e=json_object_object_get(doc,"font_size"))s.fontSize=std::clamp(json_object_get_int(e),12,34);
    if(auto *e=json_object_object_get(doc,"font_family");json_object_is_type(e,json_type_string)){
        string family=json_object_get_string(e);
        if(!family.empty()&&family.size()<=140&&family.find_first_of("\n\r")==string::npos &&
            g_utf8_validate(family.data(),family.size(),nullptr))s.font=std::move(family);
    }
    if(auto *e=json_object_object_get(doc,"context_entities"))s.entities=json_object_get_boolean(e);
    if(auto *e=json_object_object_get(doc,"voice_context"))s.voiceContext=json_object_get_boolean(e);
    if(auto *e=json_object_object_get(doc,"vocabulary"))s.vocabulary=json_object_get_int(e)&15;
    if(auto *e=json_object_object_get(doc,"predict"))s.predict=json_object_get_boolean(e);
    if(auto *e=json_object_object_get(doc,"context"))s.context=json_object_get_boolean(e);
    if(auto *e=json_object_object_get(doc,"chinese_punct"))s.chinesePunct=json_object_get_boolean(e);
    if(auto *e=json_object_object_get(doc,"hold_ms"))s.delay=std::clamp(json_object_get_int(e),120,1200);
    if(auto *e=json_object_object_get(doc,"predict_ms"))s.timeout=std::clamp(json_object_get_int(e),1000,15000);
    if(auto *e=json_object_object_get(doc,"voice");json_object_is_type(e,json_type_string))s.online=!strcmp(json_object_get_string(e),"seed")&&json_object_get_boolean(json_object_object_get(doc,"cloud_consent"));
    if(auto *e=json_object_object_get(doc,"offline_model");json_object_is_type(e,json_type_string))
        s.voiceContext=s.voiceContext&&!strcmp(json_object_get_string(e),"general");
    if(s.online)s.voiceContext=false;
    if(auto *arr=json_object_object_get(doc,"phrases");json_object_is_type(arr,json_type_array)){
        for(size_t i=0;i<json_object_array_length(arr);++i){
            auto *item=json_object_array_get_idx(arr,i);
            if(!json_object_is_type(item,json_type_array)||json_object_array_length(item)!=2)continue;
            const auto *raw=json_object_get_string(json_object_array_get_idx(item,0));
            const auto *word=json_object_get_string(json_object_array_get_idx(item,1));
            if(raw&&word&&strlen(raw)<=64&&strlen(word)<=255&&g_utf8_validate(word,-1,nullptr))s.dictionary[raw].emplace_back(word);
        }
    }
    json_object_put(doc);
    config=std::move(s);stamp=version;
    return config;
}
}
