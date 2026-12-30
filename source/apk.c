#include "apk.h"
#include "probe_root.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef LUNARIA_ZLIB
#include <zlib.h>
#endif
#define APP ROOT "apple/"
#define COUNT(a) (sizeof(a)/sizeof((a)[0]))
typedef struct { const char *name; unsigned size,crc; } Archive;
typedef struct { const char *path; unsigned archive,offset,packed,size,method,crc; } Entry;
#include "apk_index.inc"
#include "apk_index710.inc"
static const Archive *selected=archives;
static const Entry *resources=entries;
static unsigned resource_count=COUNT(entries);
_Static_assert(COUNT(archives)==COUNT(archives710),"profile layout mismatch");

static const char *mode;
static bool active;
static unsigned density;
static FILE *archive_open(unsigned i)
{
    char path[256];
    snprintf(path,sizeof path,APP "%s",selected[i].name);
    return fopen(path,"rb");
}

#ifdef LUNARIA_ZLIB
static bool verify(unsigned i)
{
    FILE *f=archive_open(i);
    if (!f) return false;
    unsigned char *buf=malloc(65536);
    unsigned left=selected[i].size;
    uLong crc=0;
    while (buf && left) {
        size_t n=left>65536?65536:left;
        if (fread(buf,1,n,f)!=n) break;
        crc=crc32(crc,buf,n);
        left-=n;
    }
    bool ok=!left && getc(f)==EOF && !ferror(f) && crc==selected[i].crc;
    free(buf);
    fclose(f);
    return ok;
}
#endif

const char *apk_mode(void)
{
    if (mode) return mode;
    bool present[COUNT(archives)]={0};
    unsigned total=0;
    for (unsigned i=0;i<COUNT(archives);i++) {
        FILE *f=archive_open(i);
        if (f) { present[i]=true; total++; fclose(f); }
    }
    if (!total) return mode="loose";
    if (total!=3 || !present[0] || !present[1]) return mode="invalid_set";
#ifndef LUNARIA_ZLIB
    return mode="requires_zlib";
#else
    if (!verify(0)) {
        selected=archives710;
        if (!verify(0)) return mode="profile_mismatch";
        resources=entries710;
        resource_count=COUNT(entries710);
    }
    for (unsigned i=1;i<COUNT(archives);i++)
        if (present[i] && !verify(i)) return mode="profile_mismatch";
    density=present[2]?2:3;
    active=true;
    return mode=selected==archives710?"apk_7_1_0":"apk_7_0_3";
#endif
}

bool apk_active(void) { apk_mode(); return active; }

const char *apk_library(unsigned index)
{
    for (unsigned i=0;i<resource_count;i++)
        if (resources[i].archive==1 && index--==0)
            return strrchr(resources[i].path,'/')+1;
    return NULL;
}

static const Entry *lookup(const char *path)
{
    if (!apk_active()) return NULL;
    for (unsigned i=0;i<resource_count;i++)
        if ((resources[i].archive<2 || resources[i].archive==density) && !strcmp(path+sizeof(APP)-1,resources[i].path)) return &resources[i];
    return NULL;
}

static bool packaged(const char *path)
{
    return !strncmp(path,APP,sizeof(APP)-1) && strcmp(apk_mode(),"loose");
}

bool app_exists(const char *path)
{
    if (packaged(path)) {
        if (lookup(path)) return true;
        errno=active?ENOENT:EINVAL;
        return false;
    }
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    fclose(f);
    return true;
}

static bool unpack(FILE *f,const Entry *e,uint8_t *out)
{
#ifdef LUNARIA_ZLIB
    if (fseek(f,e->offset,SEEK_SET)) return false;
    if (!e->method) {
        if (e->packed!=e->size || fread(out,1,e->size,f)!=e->size) return false;
    } else {
        z_stream z={0};
        z.next_out=out;
        z.avail_out=e->size;
        if (inflateInit2(&z,-MAX_WBITS)!=Z_OK) return false;
        uint8_t *buf=malloc(65536);
        unsigned left=e->packed;
        int status=Z_OK;
        while (buf && status==Z_OK) {
            if (!z.avail_in && left) {
                unsigned n=left<65536?left:65536;
                if (fread(buf,1,n,f)!=n) break;
                left-=n;
                z.next_in=buf;
                z.avail_in=n;
            }
            status=inflate(&z,Z_NO_FLUSH);
        }
        bool ok=status==Z_STREAM_END && z.total_out==e->size && z.total_in==e->packed;
        inflateEnd(&z);
        free(buf);
        if (!ok) return false;
    }
    return crc32(0,out,e->size)==e->crc;
#else
    (void)f; (void)e; (void)out;
    return false;
#endif
}

AppFile *app_open(const char *path)
{
    const Entry *e=NULL;
    if (packaged(path) && !(e=lookup(path))) return NULL;
    FILE *fp=e?archive_open(e->archive):fopen(path,"rb");
    if (!fp) return NULL;
    long len=e?(long)e->size:(fseek(fp,0,SEEK_END)?-1:ftell(fp));
    if (!e) rewind(fp);
    AppFile *file=NULL;
    if (len>0 && len<=150L*1024*1024) {
        file=calloc(1,sizeof *file);
        if (file) {
            file->length=(size_t)len;
            file->data=malloc(file->length);
            if (!file->data || !(e?unpack(fp,e,file->data):
                fread(file->data,1,file->length,fp)==file->length)) {
                app_close(file);
                file=NULL;
            }
        }
    }
    fclose(fp);
    return file;
}

void app_close(AppFile *f)
{
    if (f) { free(f->data); free(f); }
}

int app_seek(AppFile *f,long offset,int origin)
{
    if (origin==SEEK_END && offset==0) { f->pos=f->length; return 0; }
    if (origin!=SEEK_SET || offset<0 || (size_t)offset>f->length) return -1;
    f->pos=offset;
    return 0;
}

size_t app_read(void *dst,size_t unit,size_t count,AppFile *f)
{
    if (unit!=1 || count>f->length-f->pos) return 0;
    if (count) memcpy(dst,f->data+f->pos,count);
    f->pos+=count;
    return count;
}

AppFile *apk_icon(void)
{
    if (!apk_active()) return NULL;
    return app_open(density==2 ? APP "res/drawable-xhdpi-v4/ic_launcher.png":
                                 APP "res/drawable-xxhdpi-v4/ic_launcher.png");
}
