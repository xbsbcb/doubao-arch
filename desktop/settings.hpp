#pragma once
#include "client.hpp"
#include <map>
#include <xkbcommon/xkbcommon.h>
namespace db {
struct Shortcut {
    uint32_t key=0;
    unsigned modifiers=0;
    bool matches(uint32_t sym,unsigned mods) const;
    bool released(uint32_t sym) const;
    bool onlyModifier() const;
    static Shortcut parse(const string &);
};
struct Settings {
    Shortcut hold=Shortcut::parse("Alt_R");
    Shortcut toggle=Shortcut::parse("Control+Alt+v");
    Shortcut language=Shortcut::parse("Control+space");
    Shortcut cancel=Shortcut::parse("Escape");
    Shortcut previous=Shortcut::parse("minus"),next=Shortcut::parse("equal");
    string tap="both";
    bool predict=false,context=true,chinesePunct=true;
    bool online=false;
    bool fixedChatPanel=false;
    bool entities=true,voiceContext=true;
    string font="Source Han Sans CN";
    int fontSize=17;
    int vocabulary=15;
    int delay=230,timeout=3500;
    std::map<string,std::vector<string>> dictionary;
    bool languageTap(uint32_t sym) const;
};
const Settings &settings();
}
