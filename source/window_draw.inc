/* Integer layout and RGBA composition for programmatically built Android views. */
#include "window.h"
typedef struct {int x,y,right,bottom;} ClipRect;
typedef struct {uint8_t *pixels;size_t stride;bool drawn;} Canvas;

static int lesser(int a,int b) {return a<b?a:b;}
static void paint_rect(Canvas *c,ClipRect box,uint32_t color)
{
    unsigned alpha=color>>24;
    if (!alpha || box.x>=box.right || box.y>=box.bottom) return;
    c->drawn=true;
    for (int y=box.y;y<box.bottom;y++) {
        uint8_t *p=c->pixels+(size_t)y*c->stride+4*box.x;
        for (int x=box.x;x<box.right;x++,p+=4) {
            for (int k=0;k<3;k++) {
                unsigned src=(color>>(16-8*k))&255;
                p[k]=(src*alpha+p[k]*(255-alpha)+127)/255;
            }
            p[3]=255;
        }
    }
}

/* Small uppercase raster alphabet, five columns per seven-row character. */
static const uint8_t letters[][7]={
    {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{15,16,16,16,16,16,15},
    {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
    {15,16,16,23,17,17,15},{17,17,17,31,17,17,17},{31,4,4,4,4,4,31},
    {7,2,2,2,2,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17},{17,25,25,21,19,19,17},{14,17,17,17,17,17,14},
    {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
    {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
    {17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
    {17,17,10,4,4,4,4},{31,1,2,4,8,16,31},
    {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
    {30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
    {14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
    {14,17,17,15,1,1,14},{0,0,0,0,0,0,0},{0,0,0,31,0,0,0},
    {0,0,0,0,0,6,6},{0,6,6,0,6,6,0},{1,1,2,4,8,16,16}
};
static bool paint_text(Canvas *c,ClipRect box,const GuestView *v)
{
    const char *alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -.:/";
    for (int i=0;v->text[i];i++) {
        char ch=v->text[i];
        if (ch>='a' && ch<='z') ch-='a'-'A';
        const char *match=strchr(alphabet,ch);
        if (!match) return false;
        int left=box.x+24*i;
        if (left>=box.right) break;
        for (int row=0;row<7;row++) for (int col=0;col<5;col++)
            if (letters[match-alphabet][row]&(16>>col)) {
                int x=left+4*col,y=box.y+4*row;
                paint_rect(c,(ClipRect){x,y,lesser(x+4,box.right),lesser(y+4,box.bottom)},v->foreground);
            }
    }
    return true;
}
static bool paint_view(const GuestWindow *w,unsigned idx,Canvas *c,ClipRect box,unsigned *remaining)
{
    if (!idx || idx>w->count || !*remaining) return false;
    --*remaining;
    const GuestView *v=&w->nodes[idx];
    if (v->visibility || box.x>=box.right || box.y>=box.bottom) return true;
    paint_rect(c,box,v->background);
    box.x+=v->pad[0];box.y+=v->pad[1];box.right-=v->pad[2];box.bottom-=v->pad[3];
    if (v->kind==TEXT_VIEW) return paint_text(c,box,v);
    unsigned visits=0;
    for (unsigned child=v->first;child;child=w->nodes[child].next) {
        if (child>w->count || ++visits>w->count) return false;
        const GuestView *node=&w->nodes[child];
        if (node->parent!=idx) return false;
        if (node->visibility==8) continue;
        ClipRect r=box;
        if (node->width>=0) r.right=lesser(r.right,r.x+node->width);
        if (node->height>=0) r.bottom=lesser(r.bottom,r.y+node->height);
        if (!paint_view(w,child,c,r,remaining)) return false;
        if (v->kind==LINEAR_LAYOUT) {
            if (v->vertical) box.y=r.bottom; else box.x=r.right;
        }
    }
    return true;
}
bool window_draw(const GuestWindow *w,uint8_t *frame,unsigned width,unsigned height,size_t stride)
{
    if (!w || !frame || !width || !height || width>4096 || height>4096 ||
        w->count>VIEW_LIMIT || !w->root || stride<4*width || stride>SIZE_MAX/height) return false;
    Canvas c={frame,stride,false};
    ClipRect full={0,0,(int)width,(int)height};
    paint_rect(&c,full,0xff000000);
    c.drawn=false;
    unsigned budget=w->count;
    return paint_view(w,w->root,&c,full,&budget) && c.drawn;
}
