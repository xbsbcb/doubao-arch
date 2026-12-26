// A private, minimal text-input-v3 client. The editor is already focused while
// its layout still reports an empty rectangle. A later update moves the caret
// near the bottom without changing the input focus or sending a key.
#include "text-input.h"
#include "xdg-shell.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <string_view>
#include <sys/mman.h>
#include <unistd.h>

struct Client {
    wl_display *display=nullptr;
    wl_compositor *compositor=nullptr;
    wl_shm *shm=nullptr;
    wl_seat *seat=nullptr;
    xdg_wm_base *shell=nullptr;
    zwp_text_input_manager_v3 *manager=nullptr;
    wl_surface *surface=nullptr;
    zwp_text_input_v3 *text=nullptr;
    int width=620,height=760;
    bool mapped=false,focused=false;

    void map(){
        if(mapped)return;
        int fd=memfd_create("ime-test-field",MFD_CLOEXEC);
        if(fd<0||ftruncate(fd,width*height*4)<0)std::exit(3);
        auto *pool=wl_shm_create_pool(shm,fd,width*height*4);
        close(fd);
        auto *buffer=wl_shm_pool_create_buffer(pool,0,width,height,width*4,WL_SHM_FORMAT_XRGB8888);
        wl_shm_pool_destroy(pool);
        wl_surface_attach(surface,buffer,0,0);
        wl_surface_damage(surface,0,0,width,height);
        wl_surface_commit(surface);
        mapped=true;
    }
    void anchor(int y){
        zwp_text_input_v3_set_cursor_rectangle(text,145,y,1,y?22:0);
        zwp_text_input_v3_commit(text);
        wl_display_flush(display);
    }
};

int main(){
    auto *runtime=getenv("XDG_RUNTIME_DIR");
    if(!runtime||!std::string_view(runtime).starts_with("/tmp/doubao-niri."))return 2;
    Client c;
    setvbuf(stdout,nullptr,_IOLBF,0);
    c.display=wl_display_connect(nullptr);
    if(!c.display)return 3;
    auto *registry=wl_display_get_registry(c.display);
    static const wl_registry_listener globals{
        [](void *data,wl_registry *r,uint32_t id,const char *name,uint32_t version){
            auto &c=*static_cast<Client*>(data);
            auto bind=[&](const wl_interface *iface){return wl_registry_bind(r,id,iface,1);};
            if(!strcmp(name,"wl_compositor"))c.compositor=static_cast<wl_compositor*>(bind(&wl_compositor_interface));
            if(!strcmp(name,"wl_shm"))c.shm=static_cast<wl_shm*>(bind(&wl_shm_interface));
            if(!strcmp(name,"wl_seat"))c.seat=static_cast<wl_seat*>(bind(&wl_seat_interface));
            if(!strcmp(name,"xdg_wm_base"))c.shell=static_cast<xdg_wm_base*>(bind(&xdg_wm_base_interface));
            if(!strcmp(name,"zwp_text_input_manager_v3"))c.manager=static_cast<zwp_text_input_manager_v3*>(bind(&zwp_text_input_manager_v3_interface));
        },
        [](void*,wl_registry*,uint32_t){}
    };
    wl_registry_add_listener(registry,&globals,&c);
    if(wl_display_roundtrip(c.display)<0||!c.shell||!c.manager||!c.compositor||!c.seat||!c.shm)return 4;
    static const xdg_wm_base_listener base{
        [](void*,xdg_wm_base *s,uint32_t serial){xdg_wm_base_pong(s,serial);}
    };
    xdg_wm_base_add_listener(c.shell,&base,&c);
    c.surface=wl_compositor_create_surface(c.compositor);
    auto *shellSurface=xdg_wm_base_get_xdg_surface(c.shell,c.surface);
    auto *toplevel=xdg_surface_get_toplevel(shellSurface);
    xdg_toplevel_set_app_id(toplevel,"chatgpt");
    xdg_toplevel_set_title(toplevel,"Local IME geometry test");
    static const xdg_toplevel_listener window{
        [](void *data,xdg_toplevel*,int32_t w,int32_t h,wl_array*){
            auto &c=*static_cast<Client*>(data);
            if(w>0)c.width=w;
            if(h>0)c.height=h;
        },
        [](void*,xdg_toplevel*){std::exit(0);},nullptr,nullptr
    };
    static const xdg_surface_listener surf{
        [](void *data,xdg_surface *s,uint32_t serial){
            xdg_surface_ack_configure(s,serial);
            static_cast<Client*>(data)->map();
        }
    };
    xdg_toplevel_add_listener(toplevel,&window,&c);
    xdg_surface_add_listener(shellSurface,&surf,&c);
    c.text=zwp_text_input_manager_v3_get_text_input(c.manager,c.seat);
    static const zwp_text_input_v3_listener listener{
        [](void *data,zwp_text_input_v3 *im,wl_surface*){
            auto &c=*static_cast<Client*>(data);
            zwp_text_input_v3_enable(im);
            c.anchor(0);
            c.focused=true;
            printf("ready %d %d\n",c.width,c.height);
        },
        [](void *data,zwp_text_input_v3*,wl_surface*){static_cast<Client*>(data)->focused=false;},
        [](void*,zwp_text_input_v3*,const char*,int32_t,int32_t){},
        [](void*,zwp_text_input_v3*,const char *s){if(s)printf("commit %s\n",s);},
        [](void*,zwp_text_input_v3*,uint32_t,uint32_t){},
        [](void*,zwp_text_input_v3*,uint32_t){}
    };
    zwp_text_input_v3_add_listener(c.text,&listener,&c);
    wl_surface_commit(c.surface);
    bool updated=false;
    while(true){
        wl_display_flush(c.display);
        pollfd fd{wl_display_get_fd(c.display),POLLIN,0};
        if(poll(&fd,1,25)<0)return 5;
        if(fd.revents&&wl_display_dispatch(c.display)<0)return 6;
        if(c.focused&&!updated&&access("move-caret",F_OK)==0){
            c.anchor(c.height-45);
            printf("moved %d\n",c.height-45);
            updated=true;
        }
    }
}
