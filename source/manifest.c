#include "manifest.h"
#include <string.h>

// The pinned APK has an Android binary XML string pool in UTF-16LE.
// Only ASCII identifiers are needed. Never convert or log unrelated strings.
typedef const uint8_t *Bytes;
static unsigned u16(Bytes b) { return b[0]|(unsigned)b[1]<<8; }
static unsigned u32(Bytes b) { return u16(b)|u16(b+2)<<16; }

static bool string_at(Bytes pool,unsigned id,char *out,size_t cap)
{
    if (!pool || id>=u32(pool+8)) return false;
    size_t n=u32(pool+4),start=u32(pool+20),off=u32(pool+28+4*id);
    if (start>n || off>n-start || n-start-off<4) return false;
    Bytes p=pool+start+off;
    unsigned chars=u16(p);
    if (chars>=cap || 2*chars+4>n-start-off || u16(p+2+2*chars)) return false;
    for (unsigned j=0;j<chars;j++) {
        unsigned c=u16(p+2+j*2);
        if (c<32 || c>126) return false;
        out[j]=(char)c;
    }
    out[chars]=0;
    return true;
}

static bool qualify(char *s,const char *package)
{
    if (!*s) return false;
    if (*s=='.' || !strchr(s,'.')) {
        char tmp[256];
        int n=snprintf(tmp,sizeof tmp,"%s%s%s",package,*s=='.'?"":".",s);
        if (n<0 || n>=256) return false;
        memcpy(s,tmp,n+1);
    }
    for (;*s;s++) if (*s=='.') *s='/';
    return true;
}

bool manifest_parse(Bytes data,size_t length,LaunchInfo *out)
{
    if (!out || !data || length<8 || u32(data)!=0x00080003 || u32(data+4)!=length) return false;
    *out=(LaunchInfo){0};
    Bytes pool=NULL;
    unsigned app_depth=0,provider_depth=0,service_depth=0;
    ProviderDecl *provider=NULL;
    unsigned stack[64],depth=0,activity=0,filter=0;
    char current[256]="";
    bool main=false,launcher=false;
    for (size_t pos=8;pos<length;) {
        if (length-pos<8) return false;
        Bytes p=data+pos;
        unsigned type=u16(p),n=u32(p+4),header=u16(p+2);
        if (header<8 || n<header || n>length-pos) return false;
        pos+=n;
        if (type==1) {
            if (pool || header!=28 || u32(p+8)>(n-28)/4 || (u32(p+16)&256)) return false;
            pool=p;
        } else if (type==0x103) {
            if (n<24 || !depth || stack[depth-1]!=u32(p+20)) return false;
            if (depth==filter) {
                if (main && launcher && !*out->activity) strcpy(out->activity,current);
                filter=0;
            }
            if (depth==service_depth) service_depth=0;
            if (depth==provider_depth) { provider=NULL;provider_depth=0; }
            if (depth==app_depth) app_depth=0;
            if (depth==activity) activity=0;
            depth--;
        } else if (type==0x102) {
            if (n<36 || depth>=64 || header!=16) return false;
            unsigned start=16+u16(p+24),count=u16(p+28);
            if (start<36 || start>n || u16(p+26)!=20 || count>(n-start)/20) return false;
            char tag[128],name[256]="";
            stack[depth++]=u32(p+20);
            if (!string_at(pool,u32(p+20),tag,sizeof tag)) return false;
            bool declaring=app_depth && depth==app_depth+1 && !strcmp(tag,"provider");
            bool service=app_depth && depth==app_depth+1 && !strcmp(tag,"service");
            if (service) {
                if (out->service_count>=MAX_SERVICES) return false;
                service_depth=depth;
                out->services[out->service_count++].first=out->metadata_count;
            }
            ProviderMeta *meta=NULL;
            if (declaring) {
                if (out->provider_count>=MAX_PROVIDERS) return false;
                provider=&out->providers[out->provider_count++];
                provider_depth=depth;
                provider->enabled=true;
                provider->first=out->metadata_count;
            } else if (((provider && depth==provider_depth+1) || (service_depth && depth==service_depth+1)) &&
                       !strcmp(tag,"meta-data")) {
                if (out->metadata_count>=MAX_PROVIDER_META) return false;
                meta=&out->metadata[out->metadata_count++];
                if (provider) provider->count++;
                else out->services[out->service_count-1].count++;
            }
            for (unsigned i=0;i<count;i++) {
                Bytes a=p+start+20*i;
                char key[128];
                if (!string_at(pool,u32(a+4),key,sizeof key)) return false;
                unsigned v=u32(a+16);
                if (!strcmp(tag,"manifest") && !strcmp(key,"versionCode") && (a[15]==16 || a[15]==17)) out->version_code=v;
                if (!strcmp(tag,"uses-sdk")) {
                    if (!strcmp(key,"minSdkVersion")) out->min_sdk=v;
                    if (!strcmp(key,"targetSdkVersion")) out->target_sdk=v;
                }
                if (declaring) {
                    if (!strcmp(key,"authorities") && (a[15]!=3 || !string_at(pool,v,provider->authority,sizeof provider->authority))) return false;
                    if (!strcmp(key,"process") && (a[15]!=3 || !string_at(pool,v,provider->process,sizeof provider->process))) return false;
                    if (!strcmp(key,"initOrder")) provider->order=(int32_t)v;
                    if (!strcmp(key,"enabled")) {
                        if (a[15]!=18) return false;
                        provider->enabled=v!=0;
                    }
                    if (!strcmp(key,"exported")) provider->exported=v!=0;
                    if (!strcmp(key,"grantUriPermissions")) provider->grant=v!=0;
                }
                if (meta && (!strcmp(key,"resource") || !strcmp(key,"value"))) {
                    meta->type=a[15];meta->data=v;
                    if (a[15]==3 && !string_at(pool,v,meta->value,sizeof meta->value)) return false;
                }
                if (a[15]!=3) continue;
                if (!strcmp(key,"name") && !string_at(pool,v,name,sizeof name)) return false;
                if (!strcmp(tag,"manifest")) {
                    if (!strcmp(key,"package") && !string_at(pool,v,out->package,sizeof out->package)) return false;
                    if (!strcmp(key,"versionName") && !string_at(pool,v,out->version,sizeof out->version)) return false;
                }
            }
            if (depth==2 && !strcmp(tag,"application")) {
                app_depth=depth;
                strcpy(out->application,name);
            }
            if (declaring) {
                if (!*provider->authority || !qualify(name,out->package)) return false;
                strcpy(provider->name,name);
            }
            if (service) {
                if (!qualify(name,out->package)) return false;
                strcpy(out->services[out->service_count-1].name,name);
            }
            if (meta) {
                if (!*name || !meta->type) return false;
                strcpy(meta->key,name);
            }
            if (!strcmp(tag,"activity")) { activity=depth; strcpy(current,name); }
            if (activity && depth==activity+1 && !strcmp(tag,"intent-filter")) {
                filter=depth;
                main=launcher=false;
            }
            if (filter && depth==filter+1) {
                if (!strcmp(tag,"action") && !strcmp(name,"android.intent.action.MAIN")) main=true;
                if (!strcmp(tag,"category") && !strcmp(name,"android.intent.category.LAUNCHER")) launcher=true;
            }
        }
    }
    /* Stable order for equal priorities. Metadata stays indexed by declaration. */
    for (unsigned i=1;i<out->provider_count;i++) {
        ProviderDecl item=out->providers[i];
        unsigned j=i;
        while (j && out->providers[j-1].order<item.order) {
            out->providers[j]=out->providers[j-1];j--;
        }
        out->providers[j]=item;
    }
    return !depth && !strcmp(out->package,"com.apple.android.music") && ((!strcmp(out->version,"7.0.3") && out->version_code==1626) ||
            (!strcmp(out->version,"7.1.0") && out->version_code==1635)) &&
           qualify(out->application,out->package) && qualify(out->activity,out->package);
}
