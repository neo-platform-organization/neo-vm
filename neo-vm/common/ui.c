#include "ui.h"
#include <stdint.h>
typedef struct { int x,y,w,h,advance; unsigned offset; } neo_font_glyph;
#include "ui_font.inc"
#include "ui_theme.inc"

uint32_t neo_ui_mix(uint32_t first,uint32_t second,unsigned percent) {
    uint32_t result=0;
    for (unsigned shift=0;shift<=16;shift+=8) {
        unsigned a=(first>>shift)&255u,b=(second>>shift)&255u;
        result|=((a*(100u-percent)+b*percent+50u)/100u)<<shift;
    }
    return result;
}

static void neo_ui_pixel(neo_ui *ui, int x, int y, uint32_t color, unsigned alpha) {
    if (x<0 || y<0 || (uint32_t)x>=ui->frame->width || (uint32_t)y>=ui->frame->height) { return; }
    unsigned char *pixel=ui->frame->pixels+(size_t)y*ui->frame->stride+(size_t)x*4;
    for (unsigned channel=0;channel<3;++channel) {
        unsigned value=(color>>(16u-channel*8u))&255u;
        pixel[channel]=(unsigned char)((value*alpha+(unsigned)pixel[channel]*(255u-alpha)+127u)/255u);
    }
    pixel[3]=255;
}
void neo_ui_begin(neo_ui *ui, neo_frame *frame) {
    if (!ui->theme) { ui->theme=&neo_theme_light; }
    int sx=(int)frame->width, sy=(int)((uint64_t)frame->height*1024u/720u);
    ui->frame=frame; ui->scale=sx<sy ? sx : sy;
    if (ui->scale<1) { ui->scale=1; }
    ui->x=((int)frame->width-ui->scale)/2;
    ui->y=((int)frame->height-720*ui->scale/1024)/2;
    for (uint32_t y=0;y<frame->height;++y) {
        for (uint32_t x=0;x<frame->width;++x) {
            int nx=(int)((uint64_t)x*1024u/frame->width),ny=(int)((uint64_t)y*1024u/frame->height);
            uint32_t color=neo_ui_mix(ui->theme->wall_top,ui->theme->wall_bottom,(unsigned)(nx+ny)*100u/2048u);
            int dx=(nx-922)*1024/780,dy=(ny-180)*1024/900;
            int weight=1024-(dx*dx+dy*dy)/1024;
            if (weight>0) { color=neo_ui_mix(color,ui->theme->wall_cool,(unsigned)weight*85u/1024u); }
            dx=(nx-154)*1024/800;dy=(ny-922)*1024/950;
            weight=1024-(dx*dx+dy*dy)/1024;
            if (weight>0) { color=neo_ui_mix(color,ui->theme->wall_warm,(unsigned)weight*80u/1024u); }
            neo_ui_pixel(ui,(int)x,(int)y,color,255);
        }
    }
}
static void neo_ui_shape(neo_ui *ui,int x,int y,int width,int height,int radius,uint32_t top,uint32_t bottom,unsigned alpha,bool outline) {
    int left=ui->x+x*ui->scale/1024, upper=ui->y+y*ui->scale/1024;
    int w=width*ui->scale/1024, h=height*ui->scale/1024, r=radius*ui->scale/1024;
    for (int row=0;row<h;++row) {
        unsigned red=(((top>>16)&255u)*(unsigned)(h-row)+((bottom>>16)&255u)*(unsigned)row)/(unsigned)h;
        unsigned green=(((top>>8)&255u)*(unsigned)(h-row)+((bottom>>8)&255u)*(unsigned)row)/(unsigned)h;
        unsigned blue=((top&255u)*(unsigned)(h-row)+(bottom&255u)*(unsigned)row)/(unsigned)h;
        uint32_t color=(red<<16)|(green<<8)|blue;
        for (int col=0;col<w;++col) {
            int dx=col<r ? r-col : col>=w-r ? col-(w-r-1) : 0;
            int dy=row<r ? r-row : row>=h-r ? row-(h-r-1) : 0;
            int distance=dx*dx+dy*dy;
            bool edge=col==0 || col==w-1 || row==0 || row==h-1 || (r && distance>(r-1)*(r-1));
            if ((!r || distance<=r*r) && (!outline || edge)) { neo_ui_pixel(ui,left+col,upper+row,color,alpha); }
        }
    }
}
void neo_ui_panel_alpha(neo_ui *ui,int x,int y,int width,int height,int radius,uint32_t top,uint32_t bottom,unsigned alpha) {
    neo_ui_shape(ui,x,y,width,height,radius,top,bottom,alpha,false);
}
void neo_ui_panel(neo_ui *ui,int x,int y,int width,int height,int radius,uint32_t top,uint32_t bottom) {
    neo_ui_panel_alpha(ui,x,y,width,height,radius,top,bottom,255);
}
void neo_ui_glass(neo_ui *ui,int x,int y,int width,int height,int radius) {
    const neo_ui_theme *t=ui->theme;
    uint32_t color=ui->reduce_transparency ? t->bottom : t->glass;
    neo_ui_panel_alpha(ui,x,y,width,height,radius,color,color,ui->reduce_transparency ? 255 : t->glass_alpha);
}
void neo_ui_card(neo_ui *ui,int x,int y,int width,int height,int radius,bool glass) {
    const neo_ui_theme *t=ui->theme;
    neo_ui_panel_alpha(ui,x-2,y+5,width+4,height,radius+1,t->shadow,t->shadow,t->shadow_alpha/5u);
    neo_ui_panel_alpha(ui,x,y+2,width,height,radius,t->shadow,t->shadow,t->shadow_alpha/3u);
    if (glass) { neo_ui_glass(ui,x,y,width,height,radius); }
    else { neo_ui_panel(ui,x,y,width,height,radius,t->paper,t->paper); }
    neo_ui_shape(ui,x,y,width,height,radius,t->edge,t->edge,255,true);
    neo_ui_panel_alpha(ui,x+radius,y+1,width-2*radius,1,0,t->highlight,t->highlight,t->highlight_alpha);
}
void neo_ui_metal(neo_ui *ui,int x,int y,int width,int height,int radius,bool selected,bool hover,bool pressed,bool primary) {
    const neo_ui_theme *t=ui->theme;
    bool inset=selected || pressed;
    if (!inset) { neo_ui_panel_alpha(ui,x,y+2,width,height,radius,t->shadow,t->shadow,t->shadow_alpha/2u); }
    neo_ui_panel(ui,x,y,width,height,radius,primary ? t->blue : t->edge,primary ? t->blue : t->edge);
    uint32_t top=inset ? neo_ui_mix(t->bottom,t->blue,22) : t->top;
    uint32_t bottom=inset || hover ? neo_ui_mix(t->bottom,t->blue,22) : t->bottom;
    neo_ui_panel(ui,x+1,y+1,width-2,height-2,radius-1,top,bottom);
    if (inset) {
        neo_ui_panel_alpha(ui,x+2,y+2,width-4,2,0,t->shadow,t->shadow,t->shadow_alpha/2u);
    } else {
        neo_ui_panel_alpha(ui,x+radius,y+1,width-2*radius,1,0,t->highlight,t->highlight,t->highlight_alpha);
    }
}
void neo_ui_line(neo_ui *ui, int x, int y, int width, uint32_t color) { neo_ui_panel(ui,x,y,width,1,0,color,color); }
int neo_ui_text_width(int size,const char *text,size_t length) {
    if (size<0 || size>3) { return 0; }
    int width=0;
    for (size_t i=0;i<length && text[i];++i) {
        unsigned char ch=(unsigned char)text[i];
        if ((ch&0xc0u)==0x80u) { continue; }
        unsigned character=ch>=32 && ch<127 ? ch : '?';
        width+=neo_font_glyphs[size][character-32].advance;
    }
    return (width+32)/64;
}
void neo_ui_text(neo_ui *ui, int x, int y, int size, uint32_t color, const char *text, int max_width) {
    static const int heights[]={16,20,28,32};
    if (size<0 || size>3) { return; }
    int cursor=x*64, right=(x+max_width)*64, baseline=y+heights[size]*4/5;
    for (const unsigned char *ch=(const unsigned char *)text; *ch; ++ch) {
        if ((*ch&0xc0u)==0x80u) { continue; }
        unsigned character=*ch>=32 && *ch<127 ? *ch : '?';
        const neo_font_glyph *glyph=&neo_font_glyphs[size][character-32];
        if (cursor+glyph->advance>right) { break; }
        int left=ui->x+(cursor/64+glyph->x)*ui->scale/1024;
        int upper=ui->y+(baseline+glyph->y)*ui->scale/1024;
        int width=(glyph->w*ui->scale+1023)/1024, height=(glyph->h*ui->scale+1023)/1024;
        for (int row=0;row<height;++row) {
            int source_y=row*1024/ui->scale;
            if (source_y>=glyph->h) { continue; }
            for (int col=0;col<width;++col) {
                int source_x=col*1024/ui->scale;
                if (source_x<glyph->w) {
                    unsigned alpha=neo_font_pixels[glyph->offset+(unsigned)(source_y*glyph->w+source_x)];
                    if (alpha) { neo_ui_pixel(ui,left+col,upper+row,color,alpha); }
                }
            }
        }
        cursor+=glyph->advance;
    }
}
bool neo_ui_point(const neo_ui *ui, double x, double y, int *logical_x, int *logical_y) {
    *logical_x=((int)x-ui->x)*1024/ui->scale;
    *logical_y=((int)y-ui->y)*1024/ui->scale;
    return *logical_x>=0 && *logical_x<1024 && *logical_y>=0 && *logical_y<720;
}
