/* Each handle references a module whose constructors have already returned.
 * System.loadLibrary keeps the owning reference until VM destruction. */
#define GUEST_LIBRARIES (sizeof s->libraries/sizeof s->libraries[0])
#define GUEST_HANDLE_BASE 0x20000u
bool android_publish_library(AndroidRuntime *s,const char *name,void *image,GuestExport lookup)
{
    if (!s || !name || !*name || !image || !lookup || strchr(name,'/') ||
        strlen(name)>=sizeof s->libraries[0].soname) return false;
    for (unsigned i=0;i<s->library_count;i++)
        if (!strcmp(s->libraries[i].soname,name))
            return image==s->libraries[i].image && lookup==s->libraries[i].lookup;
    if (s->library_count>=GUEST_LIBRARIES) return false;
    unsigned i=s->library_count++;
    strcpy(s->libraries[i].soname,name);
    s->libraries[i].image=image;s->libraries[i].lookup=lookup;
    return true;
}
GuestLinkStats android_link_stats(const AndroidRuntime *s)
{
    return s?s->link_stats:(GuestLinkStats){0};
}
static bool guest_link(PARAMS)
{
    START;
    const char *libs[]={"libc.so","libdl.so","libm.so","libz.so"};
    char name[256];
    if (op==OP_dlerror) { *r=s->dlerr;s->dlerr=0;return true; }
    if (op==OP_dlopen) {
        if (!getstr(b,x,name,sizeof name)) return false;
        for (unsigned i=0;i<4;i++) if (!strcmp(name,libs[i])) {
#ifndef LUNARIA_ZLIB
            if (i==3) break;
#endif
            if (s->dlrefs[i]==UINT_MAX) break;
            s->dlrefs[i]++;RET(0x10000+i);
        }
        /* Only the app's relative library directory and exact SONAMEs. */
        const char *leaf=!strncmp(name,"lib/",4)?name+4:name;
        for (unsigned i=0;i<s->library_count;i++) if (!strcmp(leaf,s->libraries[i].soname)) {
            if (s->libraries[i].refs==UINT_MAX) break;
            ++s->libraries[i].refs;
            ++s->link_stats.opens;
            RET(GUEST_HANDLE_BASE+i);
        }
        ++s->link_stats.missing;
    } else if (x>=0x10000 && x<0x10004 && s->dlrefs[x-0x10000]) {
        unsigned k=x-0x10000;
        if (op==OP_dlclose) { --s->dlrefs[k];RET(0); }
        if (!getstr(b,y,name,sizeof name)) return false;
        U sym=bionic_lookup(libs[k],k==3?"-":"LIBC",name);
        if (sym) RET(sym);
    } else if (x>=GUEST_HANDLE_BASE && x-GUEST_HANDLE_BASE<s->library_count) {
        unsigned k=x-GUEST_HANDLE_BASE;
        if (s->libraries[k].refs) {
            if (op==OP_dlclose) {
                --s->libraries[k].refs;++s->link_stats.closes;RET(0);
            }
            if (!getstr(b,y,name,sizeof name)) return false;
            U sym=s->libraries[k].lookup(s->libraries[k].image,name);
            if (sym) { ++s->link_stats.symbols;RET(sym); }
            ++s->link_stats.unresolved;
        }
    }
    s->dlerr=put_static(s,6300,"Unavailable guest library or symbol");
    RET(op==OP_dlclose?UINT32_MAX:0);
}
#undef GUEST_HANDLE_BASE
#undef GUEST_LIBRARIES
