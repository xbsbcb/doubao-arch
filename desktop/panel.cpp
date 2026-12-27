#include "panel.hpp"
#include "paint.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <linux/input-event-codes.h>
#include <cairo.h>
#include <pango/pangocairo.h>

namespace db {
namespace {
constexpr int edge=6;
struct Frame {
    void *map;
    size_t len;
    wl_buffer *buffer;
};
void released(void *v,wl_buffer *buf){
    auto *f=static_cast<Frame *>(v);
    wl_buffer_destroy(buf);munmap(f->map,f->len);delete f;
}
const wl_buffer_listener frameListener={released};
Frame *allocate(wl_shm *shm,int w,int h) {
    const int stride=cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32,w);
    size_t len=size_t(stride)*h;
    int fd=memfd_create("doubao-panel",MFD_CLOEXEC|MFD_ALLOW_SEALING);
    if(fd<0)return nullptr;
    if(ftruncate(fd,len)!=0){close(fd);return nullptr;}
    auto *mem=mmap(nullptr,len,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(mem==MAP_FAILED){close(fd);return nullptr;}
    auto *pool=wl_shm_create_pool(shm,fd,int(len));
    close(fd);
    wl_buffer *buf=wl_shm_pool_create_buffer(pool,0,w,h,stride,WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    auto *frame=new Frame{mem,len,buf};
    wl_buffer_add_listener(buf,&frameListener,frame);
    return frame;
}

}
void Panel::setup(wl_compositor *comp,wl_shm *shm,zwp_input_method_v2 *im) {
    comp_=comp;shm_=shm;im_=im;
    // Subscribe before the first key. Smithay only sends caret updates to
    // an existing popup role; an unattached surface stays invisible.
    makeSurface();
}
void Panel::makeSurface(){
    if(surface_)return;
    surface_=wl_compositor_create_surface(comp_);
    static const wl_surface_listener surfaceEvents={
        [](void *,wl_surface*,wl_output*){},[](void *,wl_surface*,wl_output*){},
        [](void *v,wl_surface *s,int32_t scale){
            auto &p=*static_cast<Panel*>(v);
            if(s!=p.surface_)return;
            int next=std::clamp(scale,1,4);
            if(next!=p.scale_){p.scale_=next;if(p.mapped_)p.render();}
        },
        [](void *,wl_surface*,uint32_t){}
    };
    wl_surface_add_listener(surface_,&surfaceEvents,this);
    popup_=zwp_input_method_v2_get_input_popup_surface(im_,surface_);
    static const zwp_input_popup_surface_v2_listener events={
        [](void *v,zwp_input_popup_surface_v2 *role,int32_t x,int32_t y,int32_t w,int32_t h){
            auto &p=*static_cast<Panel*>(v);
            if(role==p.popup_)p.onCaret(x,y,w,h);
        }
    };
    zwp_input_popup_surface_v2_add_listener(popup_,&events,this);
}
void Panel::retireSurface(){
    // The input popup role is tied to the surface. A new composition must
    // never inherit an old role, input region, scale callback, or hitbox.
    if(popup_)zwp_input_popup_surface_v2_destroy(popup_);
    if(surface_)wl_surface_destroy(surface_);
    popup_=nullptr;surface_=nullptr;
    contentOffset_=extent_=width_=count_=0;
    px_=py_=-1;
    displayedCandidates_=false;
}
void Panel::beginReading(bool fixedPosition){
    if(!displayedCandidates_&&mapped_&&!last_.choices)hide();
    fixedChat_=fixedPosition;
    makeSurface();
}
void Panel::bindLayerShell(wl_registry *reg,uint32_t name,uint32_t version){
    if(layerManager_||version<3)return;
    layerManager_=static_cast<zwlr_layer_shell_v1*>(wl_registry_bind(
        reg,name,&zwlr_layer_shell_v1_interface,std::min(version,4u)));
}
void Panel::clearFallback(){
    if(!fallback_)return;
    if(usingFallback_){
        mapped_=false;count_=0;px_=py_=-1;
    }
    usingFallback_=fallbackReady_=false;
    zwlr_layer_surface_v1_destroy(fallbackRole_);
    wl_surface_destroy(fallback_);
    fallbackRole_=nullptr;
    fallback_=nullptr;
}
bool Panel::prepareFallback(int width,int height){
    // An IM popup with no current rectangle can be positioned using a
    // different client's coordinates. A separate non-focusable layer
    // keeps the complete list on the active output until the client answers.
    if(!fallback_){
        if(mapped_)unmap();
        fallback_=wl_compositor_create_surface(comp_);
        fallbackRole_=zwlr_layer_shell_v1_get_layer_surface(layerManager_,fallback_,nullptr,
            ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,"doubao-arch-candidates");
        static const zwlr_layer_surface_v1_listener listener={
            [](void *data,zwlr_layer_surface_v1 *role,uint32_t serial,uint32_t,uint32_t){
                auto &p=*static_cast<Panel*>(data);
                if(role!=p.fallbackRole_)return;
                zwlr_layer_surface_v1_ack_configure(role,serial);
                const bool first=!p.fallbackReady_;
                p.fallbackReady_=true;
                if(first&&(p.last_.choices||!p.last_.preedit.empty())&&(p.fixed()||!p.freshCaret_))p.render();
            },
            [](void *data,zwlr_layer_surface_v1 *role){
                auto &p=*static_cast<Panel*>(data);
                if(role!=p.fallbackRole_)return;
                p.clearFallback();p.fallbackClosed_=true;
                if(p.last_.choices||!p.last_.preedit.empty())p.render();
            }
        };
        zwlr_layer_surface_v1_add_listener(fallbackRole_,&listener,this);
        zwlr_layer_surface_v1_set_keyboard_interactivity(fallbackRole_,
            ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
        zwlr_layer_surface_v1_set_exclusive_zone(fallbackRole_,0);
        zwlr_layer_surface_v1_set_size(fallbackRole_,width,height);
        wl_surface_commit(fallback_);
        return false;
    }
    if(!fallbackReady_)return false;
    zwlr_layer_surface_v1_set_size(fallbackRole_,width,height);
    return true;
}
void Panel::resetCaret(){
    hide();
    caretDeadline_=0;
    trackCaret_=freshCaret_=pendingDraw_=fallbackClosed_=fixedChat_=false;
    outputHeight_=caretY_=caretHeight_=contentOffset_=0;
}
void Panel::setOutputHeight(int height){
    if(outputHeight_==height)return;
    outputHeight_=height;
    if(mapped_&&freshCaret_&&last_.choices)render();
}
void Panel::awaitCaret(int64_t deadlineMs){
    trackCaret_=true;
    if(!freshCaret_&&!caretDeadline_&&deadlineMs>0)caretDeadline_=deadlineMs;
}
void Panel::onCaret(int32_t x,int32_t y,int32_t w,int32_t h){
    if(getenv("DOUBAO_ARCH_TEST_EVENTS"))fprintf(stderr,"anchor %d %d %d %d\n",x,y,w,h);
    if(h<=0||w<0||x<0||y<0){
        freshCaret_=false;
        if(mapped_&&trackCaret_&&last_.choices&&!usingFallback_&&!fixed())render();
        return;
    }
    const bool moved=caretY_!=y||caretHeight_!=h;
    caretY_=y;
    caretHeight_=h;
    freshCaret_=true;
    caretDeadline_=0;
    if(!fixed()&&(pendingDraw_||fallback_||(mapped_&&last_.choices&&moved&&trackCaret_)))render();
}
int64_t Panel::expiry()const{
    if(!readingAt_)return caretDeadline_;
    return caretDeadline_?std::min(readingAt_,caretDeadline_):readingAt_;
}
void Panel::stageReading(const string &text){
    // Usually the exact candidates arrive first. If lookup takes longer,
    // expose the newest spelling without blocking subsequent key events.
    queuedReading_=text;
    if(!readingAt_)readingAt_=clockMs()+8;
}
void Panel::tick(int64_t now){
    if(caretDeadline_&&now>=caretDeadline_){
        caretDeadline_=0;
        if(pendingDraw_)render();
    }
    if(!readingAt_||now<readingAt_)return;
    if(caretDeadline_){
        readingAt_=caretDeadline_;
        return;
    }
    readingAt_=0;
    if(queuedReading_.empty())return;
    if(trackCaret_&&!freshCaret_&&!mapped_&&!fixed())return;
    if(mapped_&&last_.choices){
        last_.preedit=queuedReading_;
    }else{
        last_={};
        last_.preedit=queuedReading_;
        last_.status=queuedReading_;
    }
    queuedReading_.clear();
    render();
    if(getenv("DOUBAO_ARCH_TEST_EVENTS"))fprintf(stderr,"spelling shown while querying\n");
}
void Panel::point(int x,int y){
    px_=x;py_=y-contentOffset_;
    if(getenv("DOUBAO_ARCH_TEST_EVENTS"))fprintf(stderr,"pointer %d %d row=%d\n",px_,py_,row());
}
int Panel::row()const{
    if(!mapped_||px_<edge||px_>=width_-edge||py_<top_)return -1;
    int r=(py_-top_)/rowH_;
    return r<count_?r:-1;
}
void Panel::pointer(wl_seat *seat,bool enabled){
    if(!enabled){
        if(pointer_)wl_pointer_release(pointer_);
        pointer_=nullptr;return;
    }
    if(pointer_)return;
    pointer_=wl_seat_get_pointer(seat);
    static const wl_pointer_listener listener={
        .enter=[](void *v,wl_pointer *ptr,uint32_t serial,wl_surface *s,wl_fixed_t x,wl_fixed_t y){
            auto &p=*static_cast<Panel*>(v);
            if(s!=(p.usingFallback_?p.fallback_:p.surface_)||!p.shm_)return;
            p.point(wl_fixed_to_int(x),wl_fixed_to_int(y));
            if(!p.theme_)p.theme_=wl_cursor_theme_load(nullptr,24,p.shm_);
            auto *cursor=p.theme_?wl_cursor_theme_get_cursor(p.theme_,"left_ptr"):nullptr;
            if(!cursor||!cursor->image_count)return;
            auto *img=cursor->images[0];
            if(!p.cursor_)p.cursor_=wl_compositor_create_surface(p.comp_);
            wl_pointer_set_cursor(ptr,serial,p.cursor_,img->hotspot_x,img->hotspot_y);
            wl_surface_attach(p.cursor_,wl_cursor_image_get_buffer(img),0,0);
            wl_surface_damage(p.cursor_,0,0,img->width,img->height);
            wl_surface_commit(p.cursor_);
        },
        .leave=[](void *v,wl_pointer*,uint32_t,wl_surface*){static_cast<Panel*>(v)->point(-1,-1);},
        .motion=[](void *v,wl_pointer*,uint32_t,wl_fixed_t x,wl_fixed_t y){static_cast<Panel*>(v)->point(wl_fixed_to_int(x),wl_fixed_to_int(y));},
        .button=[](void *v,wl_pointer*,uint32_t,uint32_t,uint32_t b,uint32_t state){
            auto &p=*static_cast<Panel*>(v);int n=p.row();
            if(b==BTN_LEFT && state==WL_POINTER_BUTTON_STATE_PRESSED &&n>=0&&p.click)p.click(n);
        },
        .axis=[](void *v,wl_pointer*,uint32_t,uint32_t axis,wl_fixed_t value){
            auto &p=*static_cast<Panel*>(v);
            if(axis==WL_POINTER_AXIS_VERTICAL_SCROLL&&p.row()>=0&&value&&p.page)p.page(value>0?1:-1);
        },
        .frame=[](void*,wl_pointer*){},
        .axis_source=[](void*,wl_pointer*,uint32_t){},
        .axis_stop=[](void*,wl_pointer*,uint32_t,uint32_t){},
        .axis_discrete=[](void*,wl_pointer*,uint32_t,int32_t){},
        .axis_value120=[](void*,wl_pointer*,uint32_t,int32_t){},
        .axis_relative_direction=[](void*,wl_pointer*,uint32_t,uint32_t){},
#ifdef WL_POINTER_WARP_SINCE_VERSION
        .warp=[](void*,wl_pointer*,wl_fixed_t,wl_fixed_t){}
#endif
    };
    wl_pointer_add_listener(pointer_,&listener,this);
}
void Panel::draw(const PanelView &view) {
    makeSurface();
    queuedReading_.clear();
    readingAt_=0;
    last_=view;
    if(view.choices){
        // The next key may clear Composition's choices while the compositor
        // delivers a scale or caret event. Retain the exact displayed list.
        pendingChoices_=*view.choices;
        last_.choices=&pendingChoices_;
    }
    if(!fixed()&&caretDeadline_&&view.choices&&!view.choices->items.empty()){
        pendingDraw_=true;
        unmap();
        return;
    }
    render();
}
void Panel::render(){
    pendingDraw_=false;
    makeSurface();
    const auto dims=dimensions(last_);
    int w=dims.width,h=dims.height;
    // A slow first reply may draw the reading strip before the list, and
    // a later syllable may have fewer candidates. Reserve one page from
    // the first frame near the bottom, without making the padding clickable.
    const bool reading=dims.count||!last_.preedit.empty();
    if(reading)displayedCandidates_=true;
    const bool safe=(fixed()&&reading)||
        (trackCaret_&&!freshCaret_&&dims.count&&layerManager_&&!fallbackClosed_);
    if(safe){
        if(!prepareFallback(w,h))return;
    }else clearFallback();
    usingFallback_=safe;
    auto *target=safe?fallback_:surface_;
    // Niri chooses the side using the whole committed surface. Near a bottom
    // dock an unreserved overlay can cover a panel which technically fits.
    // Extend the transparent bounds just enough to choose the upper side.
    // Keep the painted content and all pointer hitboxes aligned with the caret.
    int leading=0,trailing=0;
    if(!safe&&trackCaret_&&freshCaret_&&reading&&outputHeight_>0&&
       caretY_<=outputHeight_+128&&caretHeight_<=256){
        constexpr int clearBottom=88;
        const int page=std::max(h,dims.top+dims.row*pageSize+8);
        const int space=outputHeight_-caretY_-caretHeight_;
        if(space<page+clearBottom&&caretY_>=page+clearBottom){
            extent_=std::max({extent_,page,space+1});
            leading=std::max(0,extent_-h);
            trailing=std::max(0,caretY_-(outputHeight_-clearBottom));
        }
    }
    const int sw=w*scale_,sh=(h+leading+trailing)*scale_;
    auto *f=allocate(shm_,sw,sh);
    if(!f)return;
    if(getenv("DOUBAO_ARCH_TEST_EVENTS"))fprintf(stderr,
        "popup geometry %d %d rows=%d top=%d rowh=%d horizontal=0 fallback=%d fixed=%d surface_h=%d\n",
        w,h,dims.count,dims.top,dims.row,int(safe),int(fixed()),h+leading+trailing);
    if(contentOffset_!=leading)px_=py_=-1;
    contentOffset_=leading;
    count_=dims.count;top_=dims.top;rowH_=dims.row;
    width_=w;
    auto *canvas=cairo_image_surface_create_for_data(static_cast<unsigned char*>(f->map),CAIRO_FORMAT_ARGB32,sw,sh,sw*4);
    auto *cr=cairo_create(canvas);
    cairo_scale(cr,scale_,scale_);
    cairo_translate(cr,0,leading);
    paintPanel(cr,last_,dims);
    cairo_destroy(cr);cairo_surface_flush(canvas);cairo_surface_destroy(canvas);
    auto *input=wl_compositor_create_region(comp_);
    wl_region_add(input,0,leading,w,h);
    wl_surface_set_input_region(target,input);
    wl_region_destroy(input);
    wl_surface_set_buffer_scale(target,scale_);
    wl_surface_attach(target,f->buffer,0,0);
    wl_surface_damage_buffer(target,0,0,sw,sh);
    wl_surface_commit(target);
    mapped_=true;
}
void Panel::unmap(){
    clearFallback();
    if(!mapped_)return;
    mapped_=false;count_=0;
    wl_surface_attach(surface_,nullptr,0,0);
    wl_surface_commit(surface_);
}
void Panel::hide(){
    queuedReading_.clear();
    readingAt_=0;
    pendingDraw_=false;
    last_={};
    pendingChoices_={};
    const bool visible=mapped_||displayedCandidates_||fallback_;
    unmap();
    caretDeadline_=0;fixedChat_=false;
    if(visible){
        retireSurface();
        // Smithay only delivers text_input_rectangle to a live role.
        // Subscribe while hidden so pointer movement and the next edit
        // are observed, even when the next key is in the very same field.
        if(im_)makeSurface();
    }
}
void Panel::release(){
    im_=nullptr;
    hide();
    retireSurface();
    if(layerManager_)zwlr_layer_shell_v1_destroy(layerManager_);
    layerManager_=nullptr;
    if(cursor_)wl_surface_destroy(cursor_);
    if(theme_)wl_cursor_theme_destroy(theme_);
    if(pointer_)wl_pointer_release(pointer_);
    popup_=nullptr;surface_=cursor_=nullptr;theme_=nullptr;pointer_=nullptr;
}
}
