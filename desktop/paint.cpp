#include "paint.hpp"
#include "palette.hpp"
#include "settings.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <pango/pangocairo.h>
namespace db {
namespace {


void color(cairo_t *cr,unsigned rgb,double alpha=1) {
    cairo_set_source_rgba(cr, ((rgb>>16)&255)/255.,((rgb>>8)&255)/255.,(rgb&255)/255.,alpha);
}
void box(cairo_t *cr,double x,double y,double w,double h,double r) {
    cairo_new_sub_path(cr);
    cairo_arc(cr,x+w-r,y+r,r,-M_PI_2,0);
    cairo_arc(cr,x+w-r,y+h-r,r,0,M_PI_2);
    cairo_arc(cr,x+r,y+h-r,r,M_PI_2,M_PI);
    cairo_arc(cr,x+r,y+r,r,M_PI,3*M_PI_2);
    cairo_close_path(cr);
}
class Type {
    PangoLayout *layout_;
    PangoFontDescription *font_;
    cairo_t *cr_;
public:
    explicit Type(cairo_t *cr):layout_(pango_cairo_create_layout(cr)),
        font_(pango_font_description_new()),cr_(cr) {
        const string family=settings().font+", Noto Sans CJK SC, sans-serif";
        pango_font_description_set_family(font_,family.c_str());
        pango_layout_set_single_paragraph_mode(layout_,true);
        pango_layout_set_ellipsize(layout_,PANGO_ELLIPSIZE_END);
    }
    void tail(){pango_layout_set_ellipsize(layout_,PANGO_ELLIPSIZE_START);}
    ~Type(){pango_font_description_free(font_);g_object_unref(layout_);}
    int put(const string &s,int x,int center,int size,unsigned rgb,int cap=-1,bool bold=false,bool measure=false) {
        pango_font_description_set_absolute_size(font_,size*PANGO_SCALE);
        pango_font_description_set_weight(font_,bold?PANGO_WEIGHT_SEMIBOLD:PANGO_WEIGHT_NORMAL);
        pango_layout_set_font_description(layout_,font_);
        pango_layout_set_width(layout_, cap<0?-1:cap*PANGO_SCALE);
        pango_layout_set_text(layout_,s.data(),static_cast<int>(s.size()));
        PangoRectangle geometry;
        pango_layout_get_pixel_extents(layout_,nullptr,&geometry);
        if(!measure){
            color(cr_,rgb);cairo_move_to(cr_,x,center-geometry.height/2-geometry.y);
            pango_cairo_show_layout(cr_,layout_);
        }
        return geometry.width;
    }
};
void badge(cairo_t *cr,int x,int y) {
    const auto &colors=palette();
    constexpr int heights[]={6,13,18,10};
    for(int i=0;i<4;++i) {
        auto h=heights[i];color(cr,i==2?colors.voice:colors.primary);
        box(cr,x+5*i,y-h/2.,3.2,h,1.6);cairo_fill(cr);
    }
}
}
void prepareFonts(){
    // Pango otherwise discovers fallback fonts (especially emoji) on whichever
    // keystroke first produces that script. Warm up only fixed, public glyphs.
    static string family;
    static int warmed=0;
    const auto &cfg=settings();
    if(warmed==cfg.fontSize&&family==cfg.font)return;
    family=cfg.font;warmed=cfg.fontSize;
    auto *surface=cairo_image_surface_create(CAIRO_FORMAT_ARGB32,8,8);
    auto *cr=cairo_create(surface);
    {
        Type type(cr);
        type.put("中文Aa 123，。",0,4,warmed,0);
        type.put("abc'zh",0,4,std::max(12,warmed-1),0,-1,true);
        type.put("12345",0,4,std::clamp(warmed-4,11,21),0);
        type.put("1 / 2",0,4,12,0);
        type.put("😊 ★ ツ（＾▽＾）",0,4,warmed,0);
    }
    cairo_destroy(cr);cairo_surface_destroy(surface);
}
Dimensions dimensions(const PanelView &view,bool compact){
    auto fg=palette().foreground;
    const bool choices=view.choices&&!view.choices->items.empty();
    int start=view.index/pageSize*pageSize;
    int size=choices?int(view.choices->items.size()):0;
    int count_=std::clamp(size-start,0,pageSize);
    int px=settings().fontSize;
    int top=std::max(40,48+(px-17));
    int rowH=std::max(28,34+(px-17)*3/2);
    const bool horizontal=compact&&count_>0;
    if(horizontal)top=std::max(28,34+(px-17));
    int w=std::max(202,220+(px-17)*6),h=count_?top+rowH*(horizontal?1:count_)+8:50;
    {
        auto *surface=cairo_image_surface_create(CAIRO_FORMAT_ARGB32,1,1);
        auto *ctx=cairo_create(surface);
        Type font(ctx);
        if(choices) {
            w=std::max(w,100+font.put(view.preedit,0,0,std::max(12,px-1),fg,-1,true,true));
            int columnWidth=75;
            for(int i=0;i<count_;++i){
                const int wordWidth=font.put(view.choices->items[start+i].word,0,0,px,fg,-1,false,true);
                if(horizontal)columnWidth=std::max(columnWidth,wordWidth+36);
                else w=std::max(w,68+wordWidth);
            }
            if(horizontal)w=std::max(w,16+count_*columnWidth);
        }else if(view.level>=0){
            w=view.preview?420:346;
            if(view.preview)h=55+std::clamp(px,14,23)+14;
        }
        else w=std::max(136,60+font.put(view.status,0,0,15,fg,-1,false,true));
        w=std::min(440+std::max(0,px-17)*8,w);
        cairo_destroy(ctx);cairo_surface_destroy(surface);
    }
    return {w,h,count_,top,rowH,px,horizontal};
}
void paintPanel(cairo_t *cr,const PanelView &view,Dimensions dim){
    const auto &colors=palette();
    auto fg=colors.foreground,muted=colors.muted,accent=colors.primary;
    int w=dim.width,h=dim.height,count_=dim.count;
    int top=dim.top,rowH=dim.row,px=dim.pixels;
    const int mid=(top-2)/2;
    const int labelSize=std::clamp(px-4,11,21);
    const bool choices=count_>0;
    int start=view.index/pageSize*pageSize;
    int size=choices?int(view.choices->items.size()):0;
    cairo_save(cr);
    cairo_set_operator(cr,CAIRO_OPERATOR_CLEAR);cairo_paint(cr);
    cairo_set_operator(cr,CAIRO_OPERATOR_OVER);
    box(cr,1,1,w-2,h-2,14);color(cr,colors.background,colors.dynamic?1:.98);cairo_fill_preserve(cr);
    color(cr,colors.outline);cairo_set_line_width(cr,1);cairo_stroke(cr);
    {
        Type text(cr);
        if(choices) {
            badge(cr,15,mid);
            text.put(view.preedit,44,mid,std::max(12,px-1),accent,w-112,true);
            auto pageNo=std::to_string(start/pageSize+1)+" / "+std::to_string((size+pageSize-1)/pageSize);
            int labelWidth=text.put(pageNo,0,0,12,muted,-1,false,true);
            text.put(pageNo,w-labelWidth-16,mid,12,muted);
            color(cr,colors.separator);cairo_rectangle(cr,13,top-5,w-26,1);cairo_fill(cr);
            for(int i=0;i<count_;++i) {
                const int y=top+(dim.horizontal?0:i*rowH);
                const int left=8+(dim.horizontal?i*(w-16)/count_:0);
                const int right=dim.horizontal?8+(i+1)*(w-16)/count_:w-8;
                const int wordX=dim.horizontal?left+22:44;
                bool selected=start+i==view.index;
                if(selected){
                    box(cr,left,y,right-left,rowH-1,8);
                    color(cr,colors.selected); cairo_fill(cr);
                }
                text.put(std::to_string(i+1),dim.horizontal?left+6:19,y+(rowH-1)/2,
                         labelSize,selected?colors.onSelected:muted);
                text.put(view.choices->items[start+i].word,wordX,y+(rowH-1)/2,
                         px,selected?colors.onSelected:fg,right-wordX-12);
            }
        }else if(view.level>=0) {
            color(cr,colors.error);cairo_arc(cr,20,25,4.5,0,2*M_PI);cairo_fill(cr);
            char timer[24];snprintf(timer,sizeof timer,"%02d:%02d",view.seconds/60,view.seconds%60);
            text.put(timer,34,25,15,fg,-1,true);
            for(int i=0;i<8;++i){
                int height=4+(i<view.level?(i%4==0?7:i%4==1?14:i%4==2?18:10):0);
                box(cr,94+6*i,25.-height/2.,3.5,height,1.7);
                color(cr,i<view.level?colors.voice:colors.bar);cairo_fill(cr);
            }
            const string mode=settings().online?"在线":"离线";
            text.put(view.busy?"正在定稿…":mode+(view.hold?"  ·  松开结束":"  ·  再按结束"),159,25,14,fg,174);
            if(view.preview){
                color(cr,colors.separator);cairo_rectangle(cr,14,46,w-28,1);cairo_fill(cr);
                text.put("预览",16,46+(h-46)/2,12,accent,38,true);
                text.tail();
                text.put(view.draft.empty()?"正在听…":view.draft,57,46+(h-46)/2,
                         std::clamp(px,14,23),view.draft.empty()?muted:fg,w-74);
            }
        }else{
            badge(cr,16,25);
            text.put(view.status,45,25,15,view.busy?accent:fg,w-57);
        }
    }
    cairo_restore(cr);
}
}
