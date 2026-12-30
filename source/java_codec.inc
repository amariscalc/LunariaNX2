/* Dalvik strings can originate as modified UTF-8 from DEX or ordinary UTF-8
 * from the host. Java lengths and offsets always count UTF-16 code units. */
enum { JAVA_TEXT_LIMIT=1048576 };
typedef struct { uint16_t *data;size_t length; } JavaUnits;
static bool decode_java(const unsigned char *src,size_t bytes,bool modified_only,JavaUnits *out)
{
    if (!src || bytes>JAVA_TEXT_LIMIT) return false;
    uint16_t *buf=malloc((bytes+1)*sizeof *buf);
    if (!buf) return false;
    size_t count=0;
    for (size_t i=0;i<bytes;) {
        unsigned c=src[i++],more=0,min=0;
        if (c<128) {if (!c && modified_only) goto bad;}
        else if (c==0xc0 && i<bytes && src[i]==0x80) {c=0;i++;}
        else if (c>=0xc2 && c<=0xdf) {c&=31;more=1;min=128;}
        else if (c>=0xe0 && c<=0xef) {c&=15;more=2;min=2048;}
        else if (!modified_only && c>=0xf0 && c<=0xf4) {c&=7;more=3;min=65536;}
        else goto bad;
        if (more>bytes-i) goto bad;
        for (unsigned j=0;j<more;j++) {
            if ((src[i]&0xc0)!=0x80) goto bad;
            c=(c<<6)|(src[i++]&63);
        }
        if (c<min || c>0x10ffff) goto bad;
        if (c>0xffff) {
            c-=0x10000;
            buf[count++]=0xd800+(c>>10);c=0xdc00+(c&1023);
        }
        buf[count++]=(uint16_t)c;
    }
    buf[count]=0;
    *out=(JavaUnits){buf,count};return true;
bad:
    free(buf);return false;
}
/* String.getBytes() uses standard UTF-8. JNI encodes NUL as C0 80 and
 * represents supplementary characters with a pair of three-byte units. */
static char *encode_java(const uint16_t *units,size_t length,bool modified,size_t *size)
{
    if (length>JAVA_TEXT_LIMIT || (!units && length)) return NULL;
    unsigned char *out=malloc(3*length+1);
    if (!out) return NULL;
    size_t n=0;
    for (size_t i=0;i<length;i++) {
        unsigned c=units[i];
        if (!modified && c>=0xd800 && c<=0xdfff) {
            if (c<=0xdbff && i+1<length && units[i+1]>=0xdc00 && units[i+1]<=0xdfff) {
                c=65536+((c-0xd800)<<10)+(units[++i]-0xdc00);
            } else c='?';
        }
        if (c<128 && (c || !modified)) out[n++]=c;
        else {
            if (c<2048) out[n++]=0xc0|(c>>6);
            else {
                if (c<65536) out[n++]=0xe0|(c>>12);
                else {out[n++]=0xf0|(c>>18);out[n++]=0x80|((c>>12)&63);}
                out[n++]=0x80|((c>>6)&63);
            }
            out[n++]=0x80|(c&63);
        }
    }
    out[n]=0;*size=n;return (char*)out;
}
