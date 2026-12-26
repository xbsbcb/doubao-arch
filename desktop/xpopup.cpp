#include "xpopup.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cairo-xcb.h>
#include <xcb/randr.h>
namespace db {
namespace {
template<class T> using Owned=std::unique_ptr<T,decltype(&free)>;
template<class T> auto take(T *pointer){return Owned<T>(pointer,&free);}
}
xcb_atom_t XPopup::atom(const char *name){
    auto reply=take(xcb_intern_atom_reply(connection_,xcb_intern_atom(connection_,0,strlen(name),name),nullptr));
    return reply?reply->atom:xcb_atom_t(XCB_ATOM_NONE);
}
bool XPopup::initialize(){
    if(connection_)return window_&&!xcb_connection_has_error(connection_);
    int screenNumber=0;
    if(!getenv("DISPLAY"))return false;
    connection_=xcb_connect(nullptr,&screenNumber);
    if(!connection_||xcb_connection_has_error(connection_))return false;
    auto it=xcb_setup_roots_iterator(xcb_get_setup(connection_));
    while(screenNumber--&&it.rem)xcb_screen_next(&it);
    if(!it.rem)return false;
    screen_=it.data;
    int bits=0;
    for(auto depth=xcb_screen_allowed_depths_iterator(screen_);depth.rem;xcb_depth_next(&depth)){
        for(auto v=xcb_depth_visuals_iterator(depth.data);v.rem;xcb_visualtype_next(&v)){
            if(v.data->visual_id==screen_->root_visual&&!visual_){visual_=v.data;bits=depth.data->depth;}
            if(depth.data->depth==32 && v.data->_class==XCB_VISUAL_CLASS_TRUE_COLOR&&v.data->red_mask==0xff0000){
                visual_=v.data;bits=32;break;
            }
        }
    }
    if(!visual_)return false;
    colormap_=xcb_generate_id(connection_);
    xcb_create_colormap(connection_,XCB_COLORMAP_ALLOC_NONE,colormap_,screen_->root,visual_->visual_id);
    auto id=xcb_generate_id(connection_);
    const uint32_t values[]={0,0,1,XCB_EVENT_MASK_BUTTON_PRESS|XCB_EVENT_MASK_EXPOSURE,colormap_};
    auto created=xcb_create_window_checked(connection_,bits,id,screen_->root,0,0,1,1,0,
        XCB_WINDOW_CLASS_INPUT_OUTPUT,visual_->visual_id,
        XCB_CW_BACK_PIXEL|XCB_CW_BORDER_PIXEL|XCB_CW_OVERRIDE_REDIRECT|XCB_CW_EVENT_MASK|XCB_CW_COLORMAP,values);
    auto err=take(xcb_request_check(connection_,created));
    if(err)return false;
    window_=id;
    auto type=atom("_NET_WM_WINDOW_TYPE_POPUP_MENU");
    xcb_change_property(connection_,XCB_PROP_MODE_REPLACE,id,atom("_NET_WM_WINDOW_TYPE"),XCB_ATOM_ATOM,32,1,&type);
    constexpr char klass[]="doubao-arch\0DoubaoArch";
    const char title[]="Doubao Arch Input Panel";
    xcb_change_property(connection_,XCB_PROP_MODE_REPLACE,id,XCB_ATOM_WM_CLASS,XCB_ATOM_STRING,8,sizeof(klass),klass);
    xcb_change_property(connection_,XCB_PROP_MODE_REPLACE,id,XCB_ATOM_WM_NAME,XCB_ATOM_STRING,8,sizeof(title)-1,title);
    uint32_t hints[9]={1,0,0,0,0,0,0,0,0};
    xcb_change_property(connection_,XCB_PROP_MODE_REPLACE,id,XCB_ATOM_WM_HINTS,XCB_ATOM_WM_HINTS,32,9,hints);
    return true;
}
void XPopup::drain(){
    if(!connection_)return;
    while(auto *e=xcb_poll_for_event(connection_)){
        auto kind=e->response_type&0x7f;
        if(kind==XCB_EXPOSE&&visible_)paint();
        if(kind==XCB_BUTTON_PRESS&&visible_){
            auto *press=reinterpret_cast<xcb_button_press_event_t*>(e);
            int y=press->event_y/scale_;
            int index=(y-size_.top)/size_.row;
            if(press->detail==1&&y>=size_.top&&index<size_.count&&click)click(index);
            else if(scroll&&(press->detail==4||press->detail==5))scroll(press->detail==4?-1:1);
        }
        free(e);
    }
}
void XPopup::paint(){
    if(!visible_)return;
    auto *target=cairo_xcb_surface_create(connection_,window_,visual_,size_.width*scale_,size_.height*scale_);
    auto *cr=cairo_create(target);
    cairo_scale(cr,scale_,scale_);paintPanel(cr,view_,size_);
    cairo_destroy(cr);cairo_surface_flush(target);cairo_surface_destroy(target);xcb_flush(connection_);
}
void XPopup::reposition(const Caret &cursor){
    if(!visible_)return;
    int x=cursor.left(),y=cursor.bottom()+5;
    int top=cursor.top();
    int x0=0,y0=0,x1=screen_->width_in_pixels,y1=screen_->height_in_pixels;
    if((x==0 && cursor.bottom()==0)||x<0||y<0||x>=x1||y>y1+10){
        // Some XIM clients have no caret coordinates. Anchor to the current
        // pointer instead of an unrelated corner of the desktop.
        auto p=take(xcb_query_pointer_reply(connection_,xcb_query_pointer(connection_,screen_->root),nullptr));
        if(p){x=p->root_x;top=p->root_y;y=top+18;}
    }
    auto *randr=xcb_get_extension_data(connection_,&xcb_randr_id);
    if(randr&&randr->present){
        auto monitors=take(xcb_randr_get_monitors_reply(connection_,xcb_randr_get_monitors(connection_,screen_->root,1),nullptr));
        if(monitors){
            for(auto i=xcb_randr_get_monitors_monitors_iterator(monitors.get());i.rem;xcb_randr_monitor_info_next(&i)){
                const auto &m=*i.data;
                if(x>=m.x&&x<m.x+m.width&&top>=m.y&&top<m.y+m.height){
                    x0=m.x;y0=m.y;x1=m.x+m.width;y1=m.y+m.height;break;
                }
            }
        }
    }
    int w=size_.width*scale_,h=size_.height*scale_;
    if(y+h>y1&&top-h-6>=y0)y=top-h-6;
    x=std::clamp(x,x0,std::max(x0,x1-w));y=std::clamp(y,y0,std::max(y0,y1-h));
    left_=x;top_=y;
    uint32_t data[]={uint32_t(x),uint32_t(y),uint32_t(w),uint32_t(h),XCB_STACK_MODE_ABOVE};
    xcb_configure_window(connection_,window_,XCB_CONFIG_WINDOW_X|XCB_CONFIG_WINDOW_Y|
        XCB_CONFIG_WINDOW_WIDTH|XCB_CONFIG_WINDOW_HEIGHT|XCB_CONFIG_WINDOW_STACK_MODE,data);
    xcb_flush(connection_);
}
bool XPopup::show(const PanelView &view,const Caret &cursor,double scale){
    if(!view.choices&&view.status.empty()&&view.level<0){hide();return true;}
    if(!initialize())return false;
    view_=view;
    if(view.choices){choices_=*view.choices;view_.choices=&choices_;}
    size_=dimensions(view_);scale_=std::clamp(int(scale+.5),1,3);
    if(!visible_){
        auto focus=take(xcb_get_input_focus_reply(connection_,xcb_get_input_focus(connection_),nullptr));
        if(focus&&focus->focus>1&&focus->focus!=screen_->root&&owner_!=focus->focus){
            owner_=focus->focus;
            xcb_change_property(connection_,XCB_PROP_MODE_REPLACE,window_,XCB_ATOM_WM_TRANSIENT_FOR,XCB_ATOM_WINDOW,32,1,&owner_);
        }
    }
    bool map=!visible_;visible_=true;reposition(cursor);
    if(map)xcb_map_window(connection_,window_);
    paint();return true;
}
void XPopup::hide(){
    if(!visible_)return;
    xcb_unmap_window(connection_,window_);xcb_flush(connection_);visible_=false;choices_={};view_={};
}
XPopup::~XPopup(){

    if(!connection_)return;
    if(window_)xcb_destroy_window(connection_,window_);
    if(colormap_)xcb_free_colormap(connection_,colormap_);
    xcb_disconnect(connection_);
}
}
