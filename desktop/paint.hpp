#pragma once
#include "panel.hpp"
#include <cairo.h>
namespace db {
struct Dimensions {
    int width=0, height=0, count=0, top=48, row=34, pixels=17;
    bool horizontal=false;
};
void prepareFonts();
Dimensions dimensions(const PanelView &view,bool compact=false);
void paintPanel(cairo_t *cr,const PanelView&,Dimensions);
}
