#pragma once
#include "paint.hpp"
#include <functional>
#include <memory>
#include <xcb/xcb.h>


namespace db {
struct Caret {
    int x=0,y=0,height=0;
    int left() const{return x;}
    int top() const{return y;}
    int bottom() const{return y+height;}
};
class XPopup {
    xcb_connection_t *connection_=nullptr;
    xcb_screen_t *screen_=nullptr;
    xcb_visualtype_t *visual_=nullptr;
    xcb_window_t window_=0;
    xcb_colormap_t colormap_=0;
    PanelView view_;
    Choices choices_;
    Dimensions size_{};
    bool visible_=false;
    int left_=0,top_=0;
    xcb_window_t owner_=0;
    int scale_=1;
    xcb_atom_t atom(const char *name);
    void paint();
    bool initialize();
public:
    ~XPopup();
    void drain();
    int fd() const{return connection_&&!xcb_connection_has_error(connection_)?xcb_get_file_descriptor(connection_):-1;}
    std::function<void(int)> click,scroll;
    bool show(const PanelView&,const Caret&,double scale);
    void hide();
    void reposition(const Caret&);
    bool visible()const{return visible_;}
};
}
