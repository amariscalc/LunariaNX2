#include <strings.h>
static const char *const encoding_names[]={
    "UTF-8","US-ASCII","ISO-8859-1","UTF-16","UTF-16BE","UTF-16LE"
};
static bool charset_method(struct startup_trace *trace,struct dvm *vm,const char *method,
                           const char *sig,dvm_ref self,const union dvm_value *args,int nargs,
                           union dvm_value *out)
{
    if (self) {
        if (nargs || (strcmp(method,"name") && strcmp(method,"toString"))) return false;
        for (int i=0;i<6;i++) if (trace->charsets[i]==self) {
            out->l=dvm_new_string(vm,encoding_names[i]);return out->l!=0;
        }
        return false;
    }
    int index=0;
    if (nargs==1 && !strcmp(method,"forName") &&
        !strcmp(sig,"(Ljava/lang/String;)Ljava/nio/charset/Charset;")) {
        const char *key=dvm_string_utf8(vm,args[0].l);
        if (!key) {dvm__throw(vm,"java/lang/IllegalArgumentException","Null charset");return true;}
        static const char *const aliases[]={"UTF8","ASCII","ISO8859_1","UTF_16","UTF_16BE","UTF_16LE"};
        while (index<6 && strcasecmp(key,encoding_names[index]) && strcasecmp(key,aliases[index])) index++;
        if (index==6) {
            dvm__throw(vm,"java/nio/charset/UnsupportedCharsetException","Unknown charset");return true;
        }
    } else if (nargs || strcmp(method,"defaultCharset")) return false;
    dvm_ref *ref=&trace->charsets[index];
    if (!*ref) {
        *ref=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/nio/charset/Charset"));
        if (*ref) dvm_pin(vm,*ref);
    }
    out->l=*ref;return *ref!=0;
}
static dvm_ref charset_bytes(struct startup_trace *trace,struct dvm *vm,dvm_ref self,dvm_ref encoding)
{
    if (!encoding) return 0;
    int k=0;
    while (k<6 && encoding!=trace->charsets[k]) k++;
    if (k==6) return 0;
    if (!k) return java_utf8_array(vm,self);
    JavaUnits u;
    if (!java_units(dvm__obj(vm,self),&u)) return 0;
    unsigned char *buf=malloc(2*u.length+2);
    if (!buf) {free(u.data);return 0;}
    size_t n=0;
    if (k==3 && u.length) {buf[n++]=0xfe;buf[n++]=0xff;}
    for (size_t i=0;i<u.length;i++) {
        unsigned a=u.data[i];
        if (a>=0xd800 && a<=0xdfff) {
            if (a<=0xdbff && i+1<u.length && (u.data[i+1]&0xfc00)==0xdc00) {
                if (k<=2) {i++;buf[n++]='?';continue;}
                buf[n++]=k==5?a:a>>8;buf[n++]=k==5?a>>8:a;
                a=u.data[++i];
            } else a=0xfffd;
        }
        if (k<=2) buf[n++]=a<(k==1?128:256)?a:'?';
        else {buf[n++]=k==5?a:a>>8;buf[n++]=k==5?a>>8:a;}
    }
    dvm_ref array=dvm_new_array(vm,'B',"B",n);
    if (array && n) memcpy(dvm__obj(vm,array)->data,buf,n);
    free(buf);free(u.data);return array;
}
