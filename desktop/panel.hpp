#pragma once
#include "client.hpp"
#include <wayland-client.h>
#include <wayland-cursor.h>
#include "input-method-unstable-v2.h"
#include "wlr-layer-shell-unstable-v1.h"
#include <functional>

namespace db {
constexpr int pageSize=5;
struct PanelView {
    string preedit;
    const Choices *choices=nullptr;
    int index=0;
    string status;
    string draft;
    bool preview=false;
    int level=-1;
    int seconds=0;
    bool hold=false;
    bool busy=false;
};
class Panel {
    wl_compositor *comp_=nullptr;
    wl_shm *shm_=nullptr;
    zwp_input_method_v2 *im_=nullptr;
    wl_surface *surface_=nullptr;
    zwp_input_popup_surface_v2 *popup_=nullptr;
    wl_pointer *pointer_=nullptr;
    wl_cursor_theme *theme_=nullptr;
    wl_surface *cursor_=nullptr;
    int scale_=1;
    int count_=0,top_=48,rowH_=34;
    int width_=0;
    int px_=-1,py_=-1;
    bool mapped_=false;
    zwlr_layer_shell_v1 *layerManager_=nullptr;
    zwlr_layer_surface_v1 *fallbackRole_=nullptr;
    wl_surface *fallback_=nullptr;
    bool fallbackReady_=false;
    bool fallbackClosed_=false;
    bool usingFallback_=false;
    void clearFallback();
    bool prepareFallback(int width,int height);
    bool trackCaret_=false;
    bool freshCaret_=false;
    bool pendingDraw_=false;
    int outputHeight_=0,caretY_=0,caretHeight_=0;
    int contentOffset_=0;
    int extent_=0;
    bool displayedCandidates_=false;
    bool fixedChat_=false;
    int64_t caretDeadline_=0;
    int64_t readingAt_=0;
    string queuedReading_;
    PanelView last_;
    Choices pendingChoices_;
    void makeSurface();
    void retireSurface();
    void render();
    void unmap();
    void onCaret(int32_t,int32_t,int32_t,int32_t);
    void point(int x,int y);
    int row() const;
public:
    std::function<void(int)> click;
    std::function<void(int)> page;
    void setup(wl_compositor*,wl_shm*,zwp_input_method_v2*);
    void pointer(wl_seat*,bool);
    void bindLayerShell(wl_registry*,uint32_t,uint32_t);
    void resetCaret();
    void beginReading(bool fixed);
    bool fixed()const{return fixedChat_&&layerManager_&&!fallbackClosed_;}
    void setOutputHeight(int height);
    bool hasCaret()const{return freshCaret_;}
    void invalidateCaret(){freshCaret_=false;}
    void awaitCaret(int64_t deadlineMs);
    int64_t expiry() const;
    void stageReading(const string &text);
    void tick(int64_t now);
    void draw(const PanelView &view);
    void hide();
    void release();
};
}
