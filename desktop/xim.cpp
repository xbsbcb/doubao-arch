// X11 input method transport. No Fcitx process, plugin manager or second engine.
#include "toolkit.hpp"
#include <xcb-imdkit/imdkit.h>
#include <xcb-imdkit/encoding.h>
#include <xkbcommon/xkbcommon-x11.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <glib.h>

namespace db {
namespace {
struct XimClient final:Target {
    Toolkit &keys;
    xcb_connection_t *conn;
    xcb_window_t root;
    xcb_im_t *im;
    xcb_im_input_context_t *ic;
    unsigned marked=0;
    bool callbacks=false;
    XimClient(Toolkit &k,xcb_connection_t *c,xcb_window_t win,xcb_im_t *i,xcb_im_input_context_t *context):
        keys(k),conn(c),root(win),im(i),ic(context){
        callbacks=xcb_im_input_context_get_input_style(ic)&XCB_IM_PreeditCallbacks;
    }
    ~XimClient()override{keys.blur(this,false);}
    void cursor(const xcb_im_ext_move_fr_t *move=nullptr){
        auto win=xcb_im_input_context_get_focus_window(ic);
        if(!win)win=xcb_im_input_context_get_client_window(ic);
        if(!win)return;
        bool spot=xcb_im_input_context_get_preedit_attr_mask(ic)&XCB_XIM_XNSpotLocation_MASK;
        xcb_point_t point{};
        if(move){point.x=move->X;point.y=move->Y;}
        else if(spot)point=xcb_im_input_context_get_preedit_attr(ic)->spot_location;
        if(!point.x&&!point.y){caret={};return;}
        auto cookie=xcb_translate_coordinates(conn,win,root,point.x,point.y);
        auto *pos=xcb_translate_coordinates_reply(conn,cookie,nullptr);
        if(!pos)return;
        caret={pos->dst_x,pos->dst_y,0};free(pos);
        keys.reposition(this);
    }
    bool supportsInline()const override{return callbacks;}
    void commit(const string &value)override{
        size_t len=0;
        char *str=xcb_utf8_to_compound_text(value.c_str(),value.size(),&len);
        if(str){
            xcb_im_commit_string(im,ic,XCB_XIM_LOOKUP_CHARS,str,len,0);
            free(str);
        }
        xcb_flush(conn);
    }
    void preedit(const string &s,int cursorByte)override{
        if(!callbacks||(!marked&&s.empty()))return;
        unsigned chars=g_utf8_strlen(s.data(),s.size());
        if(!marked&&chars)xcb_im_preedit_start_callback(im,ic);
        xcb_im_preedit_draw_fr_t frame{};
        frame.caret=g_utf8_strlen(s.data(),std::clamp<int>(cursorByte,0,int(s.size())));
        frame.chg_length=marked;
        std::vector<uint32_t> marks(chars,XCB_XIM_UNDERLINE);
        size_t len=0;
        char *data=chars?xcb_utf8_to_compound_text(s.data(),s.size(),&len):nullptr;
        frame.length_of_preedit_string=len;
        frame.preedit_string=reinterpret_cast<uint8_t*>(data);
        frame.feedback_array.size=chars;frame.feedback_array.items=marks.data();
        if(!chars)frame.status=3;
        xcb_im_preedit_draw_callback(im,ic,&frame);
        if(!chars)xcb_im_preedit_done_callback(im,ic);
        free(data);marked=chars;xcb_flush(conn);
    }
};
class Xim final:public Transport {
    Toolkit &keys_;
    xcb_connection_t *conn_=nullptr;
    xcb_screen_t *screen_=nullptr;
    xcb_window_t window_=0;
    xcb_im_t *im_=nullptr;
    xkb_context *ctx_=nullptr;
    xkb_keymap *map_=nullptr;
    xkb_state *state_=nullptr;
    bool opened_=false;
    bool rebuild(){
        int id=xkb_x11_get_core_keyboard_device_id(conn_);
        if(id<0)return false;
        auto *map=xkb_x11_keymap_new_from_device(ctx_,conn_,id,XKB_KEYMAP_COMPILE_NO_FLAGS);
        if(!map)return false;
        auto *state=xkb_state_new(map);
        if(!state){xkb_keymap_unref(map);return false;}
        if(state_)xkb_state_unref(state_);
        if(map_)xkb_keymap_unref(map_);
        map_=map;state_=state;
        return true;
    }
    static void handle(xcb_im_t *im,xcb_im_client_t*,xcb_im_input_context_t *ic,
                       const xcb_im_packet_header_fr_t *header,void *frame,void *event,void *userdata){
        auto &self=*static_cast<Xim*>(userdata);
        if(!ic||!header)return;
        auto *c=static_cast<XimClient*>(xcb_im_input_context_get_data(ic));
        if(header->major_opcode==XCB_XIM_CREATE_IC){
            c=new XimClient(self.keys_,self.conn_,self.screen_->root,im,ic);
            xcb_im_input_context_set_data(ic,c,[](void *p){delete static_cast<XimClient*>(p);});
            return;
        }
        if(!c)return;
        switch(header->major_opcode){
        case XCB_XIM_SET_IC_FOCUS:self.keys_.focus(c);c->cursor();break;
        case XCB_XIM_UNSET_IC_FOCUS:self.keys_.blur(c);break;
        case XCB_XIM_DESTROY_IC:self.keys_.blur(c,false);break;
        case XCB_XIM_RESET_IC:self.keys_.reset(c);break;
        case XCB_XIM_SET_IC_VALUES:if(self.keys_.active(c))c->cursor();break;
        case XCB_XIM_EXTENSION:
            if(header->minor_opcode==XCB_XIM_EXT_MOVE&&frame)c->cursor(static_cast<xcb_im_ext_move_fr_t*>(frame));
            break;
        case XCB_XIM_FORWARD_EVENT:{
            auto *e=static_cast<xcb_key_press_event_t*>(event);
            auto *forward=static_cast<xcb_im_forward_event_fr_t*>(frame);
            if(!e||!forward)return;
            bool up=(e->response_type&0x7f)==XCB_KEY_RELEASE;
            unsigned mods=e->state&0xff;
            xkb_state_update_mask(self.state_,mods&~2u,0,mods&2u,0,0,(e->state>>13)&3);
            auto sym=xkb_state_key_get_one_sym(self.state_,e->detail);
            if(!self.keys_.key(c,sym,mods,up))
                xcb_im_forward_event_full(im,ic,forward->sequence_number,e);
            break;
        }
        default:break;
        }
    }
public:
    explicit Xim(Toolkit &keys):keys_(keys){}
    bool open(){
        int number=0;
        conn_=xcb_connect(nullptr,&number);
        if(!conn_||xcb_connection_has_error(conn_))return false;
        auto it=xcb_setup_roots_iterator(xcb_get_setup(conn_));
        for(int i=0;i<number&&it.rem;i++)xcb_screen_next(&it);
        if(!it.rem)return false;
        screen_=it.data;
        ctx_=xkb_context_new(XKB_CONTEXT_NO_FLAGS);
        if(!ctx_||!xkb_x11_setup_xkb_extension(conn_,1,0,XKB_X11_SETUP_XKB_EXTENSION_NO_FLAGS,
                                               nullptr,nullptr,nullptr,nullptr)||!rebuild())return false;
        window_=xcb_generate_id(conn_);
        xcb_create_window(conn_,XCB_COPY_FROM_PARENT,window_,screen_->root,0,0,1,1,0,
                          XCB_WINDOW_CLASS_INPUT_OUTPUT,screen_->root_visual,0,nullptr);
        xcb_compound_text_init();
        static uint32_t styles[]={
            XCB_IM_PreeditCallbacks|XCB_IM_StatusNothing, XCB_IM_PreeditPosition|XCB_IM_StatusNothing,
            XCB_IM_PreeditNothing|XCB_IM_StatusNothing, XCB_IM_PreeditNone|XCB_IM_StatusNone,
            XCB_IM_PreeditCallbacks|XCB_IM_StatusNone, XCB_IM_PreeditNothing|XCB_IM_StatusNone};
        static char encoding[]="COMPOUND_TEXT";
        static char *names[]={encoding};
        xcb_im_styles_t list{std::size(styles),styles};
        xcb_im_encodings_t enc{1,names};
        // Existing X clients use XMODIFIERS=@im=fcitx for either desktop mode.
        im_=xcb_im_create(conn_,number,window_,"fcitx",XCB_IM_ALL_LOCALES,&list,
                          nullptr,nullptr,&enc,XCB_EVENT_MASK_KEY_PRESS|XCB_EVENT_MASK_KEY_RELEASE,handle,this);
        if(!im_)return false;
        xcb_im_set_use_sync_mode(im_,false);
        xcb_im_set_use_sync_event(im_,false);
        opened_=xcb_im_open_im(im_);xcb_flush(conn_);return opened_;
    }
    pollfd descriptor()const override{return {xcb_get_file_descriptor(conn_),POLLIN,0};}
    bool dispatch()override{
        while(auto *event=xcb_poll_for_event(conn_)){
            if((event->response_type&0x7f)==XCB_MAPPING_NOTIFY)rebuild();
            xcb_im_filter_event(im_,event);free(event);
        }
        xcb_flush(conn_);
        return !xcb_connection_has_error(conn_);
    }
    ~Xim()override{
        if(opened_)xcb_im_close_im(im_);
        if(im_)xcb_im_destroy(im_);
        if(window_)xcb_destroy_window(conn_,window_);
        if(state_)xkb_state_unref(state_);
        if(map_)xkb_keymap_unref(map_);
        if(ctx_)xkb_context_unref(ctx_);
        if(conn_)xcb_disconnect(conn_);
    }
};
}
std::unique_ptr<Transport> startXim(Toolkit &keys){
    auto xim=std::make_unique<Xim>(keys);
    if(!xim->open())return {};
    return xim;
}
}
