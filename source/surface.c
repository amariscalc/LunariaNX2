#include "surface.h"
#include <stdlib.h>
#include <string.h>
#ifdef LUNARIA_ZLIB
#include <zlib.h>

static unsigned be(const uint8_t *p)
{
    return (unsigned)p[0]<<24 | (unsigned)p[1]<<16 | (unsigned)p[2]<<8 | p[3];
}

static int paeth(int a,int b,int c)
{
    int x=abs(b-c),y=abs(a-c),z=abs(a+b-2*c);
    return x<=y && x<=z?a:y<=z?b:c;
}

// Restricted to the two non-interlaced RGBA8 launcher resources.
static bool decode(const AppFile *file,Icon *icon)
{
    const uint8_t *p=file->data;
    if (file->length<45 || memcmp(p,"\211PNG\r\n\032\n",8) ||
        be(p+8)!=13 || memcmp(p+12,"IHDR",4) ||
        memcmp(p+24,"\010\006\000\000\000",5)) return false;
    unsigned n=be(p+16);
    if ((n!=96 && n!=144) || n!=be(p+20)) return false;
    unsigned pitch=n*4;
    uLongf bytes=(pitch+1)*n;
    uint8_t *packed=malloc(file->length),*rows=malloc(bytes);
    size_t used=0;
    bool ok=false,end=false;
    if (!packed || !rows) goto done;
    for (size_t pos=8;pos<=file->length-12;) {
        unsigned length=be(p+pos);
        const uint8_t *tag=p+pos+4;
        if (length>file->length-pos-12 || crc32(0,tag,length+4)!=be(tag+4+length)) goto done;
        if (!memcmp(tag,"IDAT",4)) {
            memcpy(packed+used,tag+4,length);
            used+=length;
        }
        pos+=length+12;
        if (!memcmp(tag,"IEND",4)) { end=pos==file->length; break; }
    }
    if (!end || uncompress(rows,&bytes,packed,used)!=Z_OK || bytes!=(pitch+1)*n) goto done;
    for (unsigned y=0;y<n;y++) {
        unsigned filter=rows[y*(pitch+1)];
        uint8_t *row=rows+y*pitch;
        if (filter>4) goto done;
        for (unsigned x=0;x<pitch;x++) {
            int left=x>=4?row[x-4]:0,up=y?(row-pitch)[x]:0;
            int diag=y && x>=4?(row-pitch)[x-4]:0;
            int pred=filter==0?0:filter==1?left:filter==2?up:filter==3?(left+up)/2:paeth(left,up,diag);
            row[x]=rows[y*(pitch+1)+1+x]+pred;
        }
    }
    if (crc32(0,rows,pitch*n)!=(n==96?0xc4509215u:0x4b5ddd9du)) goto done;
    *icon=(Icon){n,rows};
    ok=true;
done:
    free(packed);
    if (!ok) free(rows);
    return ok;
}
#endif

bool icon_load(Icon *icon)
{
    *icon=(Icon){0};
#ifdef LUNARIA_ZLIB
    AppFile *f=apk_icon();
    bool ok=f && decode(f,icon);
    app_close(f);
    return ok;
#else
    return false;
#endif
}

bool icon_render(const Icon *icon,uint8_t *frame,unsigned w,unsigned h,size_t stride)
{
    if (!icon || !icon->pixels || !frame || !icon->side || w>4096 || h>4096 ||
        w<icon->side || h<icon->side || stride<w*4 || stride>SIZE_MAX/h) return false;
    unsigned x0=(w-icon->side)/2,y0=(h-icon->side)/2;
    for (unsigned y=0;y<h;y++) {
        for (unsigned x=0;x<w;x++) {
            uint8_t *d=frame+stride*y+x*4;
            d[0]=16+18*y/h; d[1]=15+8*y/h; d[2]=30+16*y/h; d[3]=255;
            if (x-x0>=icon->side || y-y0>=icon->side) continue;
            const uint8_t *s=icon->pixels+4*((y-y0)*icon->side+x-x0);
            for (unsigned k=0;k<3;k++) d[k]=(s[k]*s[3]+d[k]*(255-s[3])+127)/255;
        }
    }
    return true;
}
#include "window_draw.inc"
