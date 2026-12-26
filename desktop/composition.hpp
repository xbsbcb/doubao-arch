#pragma once
#include "client.hpp"
#include "panel.hpp"
#include <functional>
#include <xkbcommon/xkbcommon.h>
namespace db {
// This object only sees keys for an enabled, non-sensitive text-input field.
class Composition {
    Converter &converter_;
    bool asynchronous_;
    string requested_,submitted_;
    struct Segment { string word,keys; };
    std::vector<Segment> fixed_;
    string raw_,context_;
    string sessionText_;
    uint64_t analysisID_=0;
    int64_t lastText_=0;
    std::vector<Topic> topics_;
    void mergeTopics();
    void clearTopics();
    void clearInput();
    void checkTopics();
    int64_t predictionExpiry_=0,requestAt_=0;
    string pendingWord_,pendingContext_;
    void predict(const string &value);
    size_t caret_=0;
    Choices choices_;
    int selected_=0;
    bool undoSegment_=false;
    bool doubleOpen_=true,singleOpen_=true;
    string confirmed() const;
    void update();
    void applyCandidates(Choices choices);
    void settleCandidates();
    void submit(string value,bool suggest=false);
    string punctuation(xkb_keysym_t key,bool decimal);
public:
    explicit Composition(Converter &c,bool asynchronous=false):converter_(c),asynchronous_(asynchronous){}
    std::function<void(const PanelView&,const string&,int)> display;
    std::function<void(const string&)> commit;
    std::function<void()> onFailure,scheduled;
    bool composing() const {return !raw_.empty()||!fixed_.empty();}
    bool suggesting() const {return predictionExpiry_!=0;}
    int64_t expiry() const {return requestAt_?requestAt_:predictionExpiry_;}
    void tick(int64_t now);
    bool lookupPending()const{return !requested_.empty();}
    int candidateFd()const{return asynchronous_?converter_.lookupFd():-1;}
    int64_t candidateExpiry()const{return asynchronous_?converter_.lookupExpiry():0;}
    void checkCandidates(){if(asynchronous_)settleCandidates();}
    static bool requiresChoices(xkb_keysym_t sym);
    void cancelPending(){requestAt_=0;pendingWord_.clear();pendingContext_.clear();}
    void dismiss();
    void forget(){context_.clear();clearTopics();dismiss();}
    void maintainTopics(){if(lastText_)checkTopics();}
    void remember(const string &text);
    VoiceHints voiceHints();
    void reset();
    void show();
    void literal();
    void pick(int index);
    void pickVisible(int row);
    void turnPage(int direction);
    bool press(xkb_keysym_t sym,bool decimal);
};
}
