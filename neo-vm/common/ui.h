#ifndef NEO_UI_H
#define NEO_UI_H
#include "services.h"
typedef struct {
    uint32_t ink,muted,paper,highlight,edge,top,bottom,shadow,glass;
    uint32_t blue,green,purple,amber,wall_top,wall_bottom,wall_cool,wall_warm,error;
    unsigned highlight_alpha,shadow_alpha,glass_alpha;
} neo_ui_theme;
extern const neo_ui_theme neo_theme_light,neo_theme_dark;
typedef struct {
    neo_frame *frame; int scale,x,y;
    const neo_ui_theme *theme;
    bool reduce_transparency;
} neo_ui;
void neo_ui_begin(neo_ui *, neo_frame *);
void neo_ui_panel(neo_ui *, int, int, int, int, int, uint32_t, uint32_t);
void neo_ui_panel_alpha(neo_ui *, int, int, int, int, int, uint32_t, uint32_t, unsigned);
void neo_ui_glass(neo_ui *, int, int, int, int, int);
void neo_ui_card(neo_ui *, int, int, int, int, int, bool);
void neo_ui_metal(neo_ui *, int, int, int, int, int, bool, bool, bool, bool);
uint32_t neo_ui_mix(uint32_t,uint32_t,unsigned);
void neo_ui_text(neo_ui *, int, int, int, uint32_t, const char *, int);
int neo_ui_text_width(int, const char *, size_t);
void neo_ui_line(neo_ui *, int, int, int, uint32_t);
bool neo_ui_point(const neo_ui *, double, double, int *, int *);
#endif
