#pragma once
#include "client.hpp"
#include "focused-app.hpp"
#include "toolkit.hpp"
#include "composition.hpp"
#include "panel.hpp"
#include "virtual-keyboard-unstable-v1.h"
#include <array>
#include <deque>
#include <set>
#include <xkbcommon/xkbcommon.h>
namespace db {
class Session {
    Paths paths_;
    Converter converter_;
    Dictation dictation_;
    Composition compose_;
    Panel panel_;
    Toolkit toolkit_;
    wl_display *display_=nullptr;
    wl_registry *registry_=nullptr;
    wl_compositor *comp_=nullptr;
    wl_shm *shm_=nullptr;
    wl_seat *seat_=nullptr;
    zwp_input_method_manager_v2 *manager_=nullptr;
    zwp_input_method_v2 *ime_=nullptr;
    zwp_input_method_keyboard_grab_v2 *grab_=nullptr;
    zwp_virtual_keyboard_manager_v1 *vkManager_=nullptr;
    zwp_virtual_keyboard_v1 *keyboard_=nullptr;
    xkb_context *xkb_=nullptr;
    xkb_keymap *keymap_=nullptr;
    xkb_state *state_=nullptr;
    string keymapText_;
    uint32_t serial_=0;
    bool quit_=false,failed_=false;
    bool active_=false,enabled_=false,hasKeyboard_=false;
    bool pendingActive_=false,focusChange_=false,externalEdit_=false;
    bool decimal_=false;
    // Only a byte count for an immediately preceding, single-codepoint
    // letter. Selection, emoji, and complex clusters use client editing.
    unsigned previousBytes_=0;
    bool repeatLauncher_=false;
    bool launcherEdit(xkb_keysym_t sym);
    FocusedApp app_;
    bool warmedOnFocus_=false;
    bool repeatArrow_=false;
    uint32_t arrowTime_=0;
    int64_t arrowStart_=0;
    void pumpApp();
    void refreshChatCaret();

    bool focusFeedback_=false;
    // A rich editor can report the state *preceding* our last commit.
    // Keep no document contents, only the length and hash of our own edit.
    size_t echoSize_=0,echoHash_=0;
    uint32_t delayedAlt_=0,altTime_=0,dep_=0,latched_=0,locked_=0,layout_=0;
    uint32_t altMask_=0;
    void sendModifiers();
    void passDelayedAlt();
    void clearDelayedAlt();
    // Only transient fingerprints of the immediate caret boundaries. Never
    // retain the application's text, nor use its contents as a dictation hint.
    struct Anchor {
        bool valid=false;
        size_t before=0,after=0;
        size_t left=0,right=0;
        void capture(string_view text,size_t cursor,size_t selection);
        bool confirms(string_view text,size_t cursor,size_t selection,string_view inserted) const;
    };
    Anchor caret_,start_;
    string inserted_,waitingFinal_;
    bool acknowledged_=false,anchored_=false,changedDuringVoice_=false;
    int64_t finalUntil_=0;
    bool waitingMore_=false;
    void updateDraft(const string&);
    void finishDraft(const string&,bool more=false);
    void abortDraft(bool undo);
    uint32_t hints_=0,purpose_=0;
    bool chinese_=true,preedit_=false;
    string lastPreedit_;
    int lastPreeditPos_=-1;
    uint32_t shift_=0,holdCode_=0;
    int64_t altWhen_=0, noticeUntil_=0, watchdog_=0;
    int repeatRate_=25,repeatDelay_=400;
    int64_t repeatWhen_=0;
    uint32_t repeatCode_=0;
    xkb_keysym_t repeatSym_=0;
    std::set<uint32_t> eaten_;
    bool trace_=false;
    uint32_t seatName_=0;
    void init();
    void updateFocus();
    void startGrab();
    void dropGrab();
    void map(uint32_t format,int fd,uint32_t size);
    struct Input {
        enum Kind { Press,Release,Modifiers } kind;
        uint32_t a,b,c=0,d=0;
    };
    std::deque<Input> deferred_;
    void input(Input event);
    bool deliver(Input event);
    void checkCandidates();
    void modifiers(uint32_t depressed,uint32_t latched,uint32_t locked,uint32_t group);
    void key(uint32_t time,uint32_t code,bool down);
    void cancel();
    void notice(const string &s,int duration=1100);
    void toggle();
    void preedit(const string &s,int cursor);
    void commit(const string &s);
    void talk(bool hold);
    void stopTalking();
    void showVoice();
    void receive(int fd);
    void tick();
    void fail(const char *reason);
public:
    explicit Session(string root);
    ~Session();
    int run();
};
}
