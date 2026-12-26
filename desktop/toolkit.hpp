#pragma once
#include "composition.hpp"
#include "xpopup.hpp"
#include <memory>
#include <poll.h>

namespace db {
// One focused toolkit client at a time. Clients keep their own capabilities
// and caret, but never a private model, dictionary or worker process.
struct Target {
    bool blocked=false,english=false;
    Caret caret;
    double scale=1;
    virtual ~Target()=default;
    virtual void commit(const string&)=0;
    virtual void preedit(const string&,int)=0;
    virtual bool supportsInline()const{return false;}
    virtual bool panel(const PanelView&){return false;}
};
class Transport {
public:
    virtual ~Transport()=default;
    virtual pollfd descriptor()const=0;
    virtual bool dispatch()=0;
};
class Toolkit {
    Composition compose_;
    Dictation speech_;
    XPopup popup_;
    Target *active_=nullptr;
    std::unique_ptr<Transport> xim_,bus_;
    int64_t holdAt_=0,noticeUntil_=0,reconnectAt_=0;
    uint32_t held_=0,shift_=0;
    bool decimal_=false,preedit_=false;
    void render(const PanelView &v);
    void notify(const string&,int ms=900);
    void clear(bool send);
    void talk(bool held);
    void finish();
    void receive();
    void showVoice();
public:
    Toolkit(Converter&,const Paths&);
    ~Toolkit();
    void open();
    void descriptors(std::vector<pollfd>&)const;
    bool dispatch();
    int64_t next(int64_t)const;
    void tick(int64_t);
    void focus(Target*);
    void blur(Target*,bool send=true);
    void reset(Target*);
    void reposition(Target*);
    void page(Target*,int);
    void select(Target*,int);
    bool key(Target*,xkb_keysym_t,unsigned,bool);
    bool active(const Target *t)const{return active_==t&&t&&!t->blocked;}
    void suspend(){if(active_)blur(active_);}
};
std::unique_ptr<Transport> startXim(Toolkit&);
std::unique_ptr<Transport> startBus(Toolkit&);
}
