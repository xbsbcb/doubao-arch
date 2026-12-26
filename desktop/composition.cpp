#include "composition.hpp"
#include "settings.hpp"
#include <glib.h>
#include <algorithm>
#include <xkbcommon/xkbcommon-keysyms.h>
namespace db {
string Composition::confirmed() const {
    string out;
    for(auto &part:fixed_)out+=part.word;
    return out;
}
void Composition::clearTopics(){
    topics_.clear();sessionText_.clear();analysisID_=0;lastText_=0;
}
void Composition::checkTopics(){
    const auto &cfg=settings();
    if((!cfg.entities&&!cfg.voiceContext)||clockMs()-lastText_>90000){clearTopics();return;}
    if(!cfg.entities){topics_.clear();analysisID_=0;return;}
    if(analysisID_&&converter_.pollTerms(analysisID_,topics_))analysisID_=0;
}
void Composition::remember(const string &text){
    const auto &cfg=settings();
    if((!cfg.entities&&!cfg.voiceContext)||text.empty())return;
    checkTopics();
    sessionText_+=text;
    if(sessionText_.size()>384){
        size_t cut=sessionText_.size()-384;
        while(cut<sessionText_.size()&&(sessionText_[cut]&0xc0)==0x80)++cut;
        sessionText_.erase(0,cut);
    }
    lastText_=clockMs();
    if(cfg.entities&&sessionText_.size()>=6)analysisID_=converter_.analyze(sessionText_);
}
VoiceHints Composition::voiceHints(){
    VoiceHints result;
    if(!settings().voiceContext||settings().online)return result;
    checkTopics();
    for(const auto &term:topics_)if(result.terms.size()<12)result.terms.push_back(term.word);
    // With keyboard assistance disabled, do not load a 270 MiB entity
    // recognizer for typing. Pass only this field's short, confirmed text
    // over the private speech socket when the user actually dictates.
    if(!settings().entities&&sessionText_.size()>=6)result.recent=sessionText_;
    return result;
}
void Composition::mergeTopics(){
    if(!settings().entities||raw_.size()<4)return;
    checkTopics();
    // Extraction returns recent names first. Reserve each position once,
    // including when that word was already at the desired rank.
    const Topic *first=nullptr,*second=nullptr;
    for(const auto &t:topics_){
        bool exact=false,complete=false;
        for(const auto &code:t.codes){
            if(code==raw_)exact=true;
            else if(t.entity&&raw_.size()>=6&&raw_.size()*2>=code.size()&&code.starts_with(raw_))complete=true;
        }
        if(exact&&t.entity){
            if(!first)first=&t;
            else if(!second)second=&t;
        }else if((exact||complete)&&!second)second=&t;
        if(first&&second)break;
    }
    auto promote=[&](const Topic *t,size_t index){
        if(!t)return;
        auto &list=choices_.items;
        auto it=std::find_if(list.begin(),list.end(),[&](const auto &c){return c.word==t->word;});
        if(it!=list.end()){
            if(size_t(it-list.begin())<=index)return;
            list.erase(it);
        }
        list.insert(list.begin()+std::min(index,list.size()),{t->word,raw_.size()});
    };
    promote(first,0);
    promote(second,1);
}
void Composition::reset(){
    clearTopics();clearInput();
}
void Composition::clearInput(){
    raw_.clear(); fixed_.clear(); caret_=0; choices_={};selected_=0;
    requested_.clear();submitted_.clear();
    predictionExpiry_=0;context_.clear();cancelPending();
    undoSegment_=false;
}
void Composition::dismiss(){
    cancelPending();
    if(!suggesting())return;
    choices_={};
    selected_=0;predictionExpiry_=0;display({},"",0);
}
void Composition::submit(string value,bool suggest){
    string history=settings().context?context_:string();
    clearInput();
    commit(value);
    if(suggest)remember(value);
    if(suggest&&!value.empty()){
        context_=history+value;
        if(context_.size()>192){
            auto cut=context_.size()-192;
            while(cut<context_.size()&&(context_[cut]&0xc0)==0x80)++cut;
            context_.erase(0,cut);
        }
        if(settings().predict){
            pendingWord_=value;pendingContext_=context_;
            requestAt_=clockMs()+420;
            if(scheduled)scheduled();
        }
        if(!settings().context)context_.clear();
    }
}
void Composition::tick(int64_t now){
    if(requestAt_ && now>=requestAt_){
        requestAt_=0;
        if(!composing()&&settings().predict)predict(pendingWord_);
        cancelPending();
    }
    if(suggesting() && (now>=predictionExpiry_||!settings().predict))dismiss();
}
void Composition::predict(const string &value){
    // Ask OimeEngine for the next words after a real selection. Do not make
    // them preedit or commit them unless the user selects one explicitly.
    bool han=false;
    for(const char *p=value.c_str();*p;p=g_utf8_next_char(p)){
        auto code=g_utf8_get_char(p);
        if(g_unichar_get_script(code)==G_UNICODE_SCRIPT_HAN)han=true;
    }
    if(!han||converter_.lookupFd()>=0)return;
    Choices next;
    if(!converter_.query("~"+pendingContext_,next))return;
    std::erase_if(next.items,[&](const auto &c){return c.word==value||c.word==" ";});
    if(settings().entities){
        checkTopics();
        for(const auto &term:topics_){
            if(!term.entity||term.word==value)continue;
            // Complete only a repeated entity prefix. Never suggest unrelated
            // preceding words as a new sentence or silently commit them.
            if(!term.word.starts_with(value)||value.size()<3)continue;
            auto rest=term.word.substr(value.size());
            if(rest.empty())continue;
            std::erase_if(next.items,[&](const auto &c){return c.word==rest;});
            next.items.insert(next.items.begin(),{rest,rest.size()});break;
        }
    }
    if(next.items.empty())return;
    choices_=std::move(next);
    choices_.reading="联想";
    selected_=0;
    predictionExpiry_=clockMs()+settings().timeout;
    show();
}
void Composition::literal(){submit(confirmed()+raw_);}
void Composition::show(){
    if(suggesting()){
        PanelView v;v.preedit="联想";v.index=selected_;v.choices=&choices_;
        display(v,"",0);return;
    }
    if(!composing()){display({},"",0);return;}
    string before=confirmed();
    string marked=before+choices_.reading;
    if(caret_!=raw_.size())marked=before+raw_.substr(0,caret_)+"│"+raw_.substr(caret_);
    PanelView view;
    view.preedit=marked;view.choices=choices_.items.empty()?nullptr:&choices_;view.index=selected_;
    display(view,before+raw_,int(before.size()+caret_));
}
void Composition::update(){
    selected_=0;
    if(raw_.empty()){
        requested_.clear();submitted_.clear();
        if(!fixed_.empty()) {submit(confirmed());return;}
        choices_={};show();return;
    }
    const auto &cfg=settings();
    string request=raw_;
    if(cfg.context&&!context_.empty())request+="\t"+context_;
    if(asynchronous_){
        requested_=std::move(request);
        // An older prefix can finish while new keys arrive. Suppress stale
        // choices and display the new reading without waiting for the engine.
        choices_={};
        converter_.initialPreview(requested_,choices_);
        if(choices_.reading.empty())choices_.reading=raw_;
        show();
        settleCandidates();
        return;
    }
    Choices result;
    if(!converter_.query(request,result)){
        // Preserve every uncommitted character if the isolated worker fails.
        literal(); onFailure(); return;
    }
    applyCandidates(std::move(result));
}
void Composition::applyCandidates(Choices choices){
    choices_=std::move(choices);
    mergeTopics();
    const auto &cfg=settings();
    if(auto it=cfg.dictionary.find(raw_);it!=cfg.dictionary.end()){
        for(auto w=it->second.rbegin();w!=it->second.rend();++w){
            std::erase_if(choices_.items,[&](const Candidate &c){return c.word==*w;});
            choices_.items.insert(choices_.items.begin(),{*w,raw_.size()});
        }
    }
    if(choices_.items.empty())choices_.items.push_back({raw_,raw_.size()});
    if(choices_.reading.empty())choices_.reading=raw_;
    show();
}
void Composition::settleCandidates(){
    if(converter_.lookupFd()>=0){
        Choices result;
        auto state=converter_.finishLookup(result);
        if(state==Lookup::Waiting)return;
        bool latest=!requested_.empty()&&requested_==submitted_;
        submitted_.clear();
        if(state==Lookup::Ready&&latest){
            requested_.clear();
            applyCandidates(std::move(result));
        }else if(state==Lookup::Failed&&!requested_.empty()){
            literal();onFailure();return;
        }
    }
    if(requested_.empty())return;
    if(!converter_.beginLookup(requested_)){
        literal();onFailure();return;
    }
    submitted_=requested_;
}
bool Composition::requiresChoices(xkb_keysym_t sym){
    // Editing raw spelling, moving its cursor and cancelling need no reply.
    if((sym>=XKB_KEY_a&&sym<=XKB_KEY_z)||sym==XKB_KEY_apostrophe)return false;
    return (sym>=XKB_KEY_space&&sym<=XKB_KEY_asciitilde)||
           (sym>=XKB_KEY_KP_1&&sym<=XKB_KEY_KP_9)||
           sym==XKB_KEY_Up||sym==XKB_KEY_Down||sym==XKB_KEY_Tab||
           sym==XKB_KEY_ISO_Left_Tab||sym==XKB_KEY_Page_Up||sym==XKB_KEY_Page_Down;
}
void Composition::pick(int i){
    if(lookupPending())return;
    if(i<0||size_t(i)>=choices_.items.size())return;
    auto c=choices_.items[i];
    if(suggesting()||c.consumed>=raw_.size()){submit(confirmed()+c.word,true);return;}
    while(c.consumed<raw_.size()&&raw_[c.consumed]=='\'')++c.consumed;
    fixed_.push_back({c.word,raw_.substr(0,c.consumed)});
    raw_.erase(0,c.consumed);caret_=raw_.size();undoSegment_=true;update();
}
void Composition::pickVisible(int i){
    if(i>=0&&i<pageSize)pick(selected_/pageSize*pageSize+i);
}
void Composition::turnPage(int direction) {
    if(!composing()&&!suggesting())return;
    if(lookupPending())return;
    int next=(selected_/pageSize+direction)*pageSize;
    if(next<0||next>=int(choices_.items.size()))return;
    selected_=next;show();
}
string Composition::punctuation(xkb_keysym_t key,bool decimal){
    switch(key){
    case XKB_KEY_comma: return "，";
    case XKB_KEY_period:return decimal?"":"。";
    case XKB_KEY_semicolon:return "；";
    case XKB_KEY_colon:return decimal?"":"：";
    case XKB_KEY_exclam:return "！";
    case XKB_KEY_question:return "？";
    case XKB_KEY_bracketleft:return "【";
    case XKB_KEY_bracketright:return "】";
    case XKB_KEY_parenleft:return "（";
    case XKB_KEY_parenright:return "）";
    case XKB_KEY_backslash:return "、";
    case XKB_KEY_less:return "《";
    case XKB_KEY_greater:return "》";
    case XKB_KEY_quotedbl:{auto r=doubleOpen_?"“":"”";doubleOpen_=!doubleOpen_;return r;}
    case XKB_KEY_apostrophe:{auto r=singleOpen_?"‘":"’";singleOpen_=!singleOpen_;return r;}
    case XKB_KEY_asciicircum:return "……";
    case XKB_KEY_underscore:return "——";
    case XKB_KEY_dollar:return "￥";
    case XKB_KEY_grave:return "·";
    default:return "";
    }
}
bool Composition::press(xkb_keysym_t sym,bool decimal) {
    cancelPending();
    if(suggesting()) {
        if(sym==XKB_KEY_Escape){dismiss();return true;}
        if(sym>=XKB_KEY_1&&sym<XKB_KEY_1+pageSize){pickVisible(sym-XKB_KEY_1);return true;}
        if(sym==XKB_KEY_Tab){pick(selected_);return true;}
        if(sym==XKB_KEY_Page_Down||sym==XKB_KEY_Page_Up){turnPage(sym==XKB_KEY_Page_Down?1:-1);return true;}
        if(sym==XKB_KEY_Down||sym==XKB_KEY_Up){
            auto count=int(choices_.items.size());
            selected_=(selected_+count+(sym==XKB_KEY_Down?1:-1))%count;show();return true;
        }
        dismiss();
    }
    const bool letter=sym>=XKB_KEY_a&&sym<=XKB_KEY_z;
    if(!letter&&!composing())context_.clear();
    if(letter||(sym==XKB_KEY_apostrophe&&composing())){
        if(raw_.size()>=64)return true;
        if(!letter && (!caret_||raw_[caret_-1]=='\''||
           (caret_<raw_.size()&&raw_[caret_]=='\'')))return true;
        raw_.insert(caret_,1,static_cast<char>(sym));
        ++caret_;undoSegment_=false;update();return true;
    }
    if(composing()) {
        if(sym==XKB_KEY_Escape){reset();show();return true;}
        if(sym==XKB_KEY_Return||sym==XKB_KEY_KP_Enter){literal();return true;}
        if(sym==XKB_KEY_BackSpace) {
            if(!fixed_.empty()&&(undoSegment_||!caret_)) {
                auto last=fixed_.back();fixed_.pop_back();
                raw_.insert(0,last.keys);caret_+=last.keys.size();
            }else if(caret_)raw_.erase(--caret_,1);
            undoSegment_=false;update();return true;
        }
        if(sym==XKB_KEY_Delete){
            if(caret_<raw_.size())raw_.erase(caret_,1);
            undoSegment_=false;update();return true;
        }
        if(sym==XKB_KEY_Left||sym==XKB_KEY_Right||sym==XKB_KEY_Home||sym==XKB_KEY_End){
            if(sym==XKB_KEY_Left&&caret_)--caret_;
            if(sym==XKB_KEY_Right&&caret_<raw_.size())++caret_;
            if(sym==XKB_KEY_Home)caret_=0;
            if(sym==XKB_KEY_End)caret_=raw_.size();
            undoSegment_=false;show();return true;
        }
        if(sym==XKB_KEY_space){pick(selected_);return true;}
        if(sym>=XKB_KEY_1&&sym<=XKB_KEY_9){pickVisible(sym-XKB_KEY_1);return true;}
        if(sym>=XKB_KEY_KP_1&&sym<=XKB_KEY_KP_9){pickVisible(sym-XKB_KEY_KP_1);return true;}
        if(sym==XKB_KEY_Up||sym==XKB_KEY_Down){
            const int count=static_cast<int>(choices_.items.size());
            if(count)selected_=(selected_+(sym==XKB_KEY_Up?-1:1)+count)%count;
            show();return true;
        }
        if(sym==XKB_KEY_Page_Up||sym==XKB_KEY_ISO_Left_Tab){turnPage(-1);return true;}
        if(sym==XKB_KEY_Page_Down||sym==XKB_KEY_Tab){turnPage(1);return true;}
    }
    string mark=settings().chinesePunct?punctuation(sym,decimal&&!composing()):string();
    if(!mark.empty()){
        string value=confirmed();
        if(!choices_.items.empty()){
            auto &c=choices_.items[selected_];
            value+=c.word;
            if(c.consumed<raw_.size())value+=raw_.substr(c.consumed);
        }else value+=raw_;
        // Punctuation can confirm a name without an intervening space.
        value+=mark;
        submit(value);remember(value);return true;
    }
    if(composing()&&sym>=0x20&&sym<0x7f)literal();
    return false;
}
}
