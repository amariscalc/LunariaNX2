#include "guest_profile.h"
#include "java_stack.inc"
#include "java_numbers.inc"
#include "java_charset.inc"
#include "java_threads.inc"
static dvm_ref boxed_boolean(struct startup_trace *t,struct dvm *vm,int value)
{
    dvm_ref *target=t->booleans+(value!=0);
    if (!*target) {
        *target=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/lang/Boolean"));
        if (*target) dvm_pin(vm,*target);
    }
    return *target;
}
/* Small Java platform services reached during DEX initialization.
 * Do not pass property names or file paths to the host. */
static bool java_core(struct startup_trace *trace,struct dvm *vm,const char *cls,
    const char *method,const char *sig,dvm_ref self,const union dvm_value *args,int nargs,
    union dvm_value *out)
{
    if (!self && nargs==1 && !strcmp(cls,"java/lang/Character") && !strcmp(method,"isDigit")) {
        out->i=decimal_digit(args[0].i)>=0;return true;
    }
    if (!self && (nargs==1 || nargs==2) &&
        ((!strcmp(cls,"java/lang/Long") && !strcmp(method,"parseLong")) ||
         (!strcmp(cls,"java/lang/Integer") && !strcmp(method,"parseInt"))))
        return parse_integer(vm,args[0].l,nargs==2?args[1].i:10,method[5]=='L',out);
    if (!strcmp(cls,"java/nio/charset/Charset"))
        return charset_method(trace,vm,method,sig,self,args,nargs,out);
    if (self && !strcmp(cls,"java/util/concurrent/TimeUnit") && nargs>=1) {
        static const int64_t nanos[]={1,1000,1000000,1000000000,60000000000LL,3600000000000LL,86400000000000LL};
        static const char *names[]={"toNanos","toMicros","toMillis","toSeconds","toMinutes","toHours","toDays"};
        unsigned from=7,to=7;
        for (unsigned i=0;i<7;i++) {
            if (self==trace->units[i]) from=i;
            if (!strcmp(names[i],method)) to=i;
        }
        if (!strcmp(method,"convert") && nargs==2 && args[1].l) {
            to=from;from=7;
            for (unsigned i=0;i<7;i++) if (trace->units[i]==args[1].l) from=i;
        }
        if (from==7 || to==7) return false;
        int64_t n=args[0].j;
        if (from<to) out->j=n/(nanos[to]/nanos[from]);
        else {
            int64_t mult=nanos[from]/nanos[to];
            out->j=n>INT64_MAX/mult?INT64_MAX:n<INT64_MIN/mult?INT64_MIN:n*mult;
        }
        return true;
    }
    if (!strcmp(cls,"java/lang/System") && !nargs &&
        (!strcmp(method,"nanoTime") || !strcmp(method,"currentTimeMillis"))) {
        struct timespec ts;
        bool mono=method[0]=='n';
        if (clock_gettime(mono?CLOCK_MONOTONIC:CLOCK_REALTIME,&ts)) return false;
        out->j=mono?(int64_t)ts.tv_sec*1000000000+ts.tv_nsec:(int64_t)ts.tv_sec*1000+ts.tv_nsec/1000000;
        return true;
    }
    if (!strcmp(cls,"java/lang/Integer") && !strcmp(method,"toHexString") && nargs==1) {
        char hex[9];snprintf(hex,sizeof hex,"%x",(unsigned)args[0].i);
        out->l=dvm_new_string(vm,hex);return out->l!=0;
    }
    if (java_stack(vm,cls,method,sig,self,nargs,out)) return true;
    if (java_threads(trace,vm,cls,method,self,args,nargs,out)) return true;
    if (!strcmp(cls,"java/lang/Runtime")) {
        if (!self && !strcmp(method,"getRuntime") && !nargs) {
            if (!trace->runtime) {
                trace->runtime=dvm_new_object(vm,dvm_find_class_or_external(vm,cls));
                if (trace->runtime) dvm_pin(vm,trace->runtime);
            }
            out->l=trace->runtime;return out->l!=0;
        }
        if (self && self==trace->runtime && !nargs && !strcmp(sig,"()J")) {
            if (!strcmp(method,"maxMemory") || !strcmp(method,"totalMemory")) {out->j=DVM_MANAGED_LIMIT;return true;}
            if (!strcmp(method,"freeMemory")) {out->j=DVM_MANAGED_LIMIT-vm->managed_bytes;return true;}
        }
        if (self && self==trace->runtime && !strcmp(method,"availableProcessors") && !nargs) {
            out->i=1;return true; /* single guest execution thread */
        }
    }
    if (!strcmp(cls,"java/lang/Long") && !self && nargs &&
        (!strcmp(method,"getLong") || !strcmp(method,"valueOf"))) {
        int64_t n=args[0].j;
        if (!strcmp(method,"getLong")) {
            const char *key=dvm_string_utf8(vm,args[0].l);
            const char *val=NULL;
            for (unsigned i=0;key && i<trace->set_properties;i++)
                if (!strcmp(key,trace->properties[i].key)) val=trace->properties[i].value;
            char *end=NULL;
            if (val) {errno=0;n=strtoll(val,&end,0);}
            if (!val || !*val || *end || errno==ERANGE) {
                if (nargs==1 || !strcmp(sig,"(Ljava/lang/String;Ljava/lang/Long;)Ljava/lang/Long;")) {
                    out->l=nargs==1?0:args[1].l;return true;
                }
                n=args[1].j;
            }
        } else if (sig[1]!='J') return false;
        out->l=dvm_new_object(vm,dvm_find_class_or_external(vm,cls));
        struct dvm_object *value=dvm__obj(vm,out->l);
        if (!value || !(value->data=malloc(sizeof n))) return false;
        memcpy(value->data,&n,sizeof n);return true;
    }
    if (self && !nargs && (!strcmp(method,"longValue") || !strcmp(method,"intValue"))) {
        struct dvm_object *value=dvm__obj(vm,self);
        if (value && value->data && !strcmp(value->cls->name,"java/lang/Long")) {
            int64_t n=*(int64_t*)value->data;
            if (method[0]=='l') out->j=n;
            else out->i=(int32_t)n;
            return true;
        }
    }
    if (!self && nargs==1 && ((!strcmp(cls,"java/util/Objects") && !strcmp(method,"toString")) ||
        (!strcmp(cls,"java/lang/String") && !strcmp(method,"valueOf")) ||
        (!strcmp(cls,"java/lang/Integer") && !strcmp(method,"toString")) ||
        (!strcmp(cls,"java/lang/Long") && !strcmp(method,"toString")))) {
        char buf[32];
        if (sig[1]=='I') snprintf(buf,sizeof buf,"%d",args[0].i);
        else if (sig[1]=='J') snprintf(buf,sizeof buf,"%" PRId64,(int64_t)args[0].j);
        else if (sig[1]=='Z') strcpy(buf,args[0].i?"true":"false");
        else if (sig[1]=='L') {
            if (!args[0].l) strcpy(buf,"null");
            else if (dvm_string_utf8(vm,args[0].l)) {out->l=args[0].l;return true;}
            else {
                struct dvm_class *type=dvm_object_class(vm,args[0].l);
                struct dvm_method *m=type?dvm_find_method(vm,type,"toString","()Ljava/lang/String;"):NULL;
                if (m && m->has_code) return dvm_call(vm,m,args[0].l,NULL,0,out);
                return java_core(trace,vm,"java/lang/Object","toString","()Ljava/lang/String;",args[0].l,NULL,0,out);
            }
        } else return false;
        out->l=dvm_new_string(vm,buf);return out->l!=0;
    }
    if (self && !nargs && !strcmp(cls,"java/lang/Object") && !strcmp(method,"toString")) {
        const char *path=file_path(vm,self);
        if (path) {out->l=dvm_new_string(vm,path);return out->l!=0;}
        struct dvm_object *o=dvm__obj(vm,self);
        if (!o || !o->cls) return false;
        if (o->kind==DVM_OBJ_STRING) {out->l=self;return true;}
        if (!strcmp(o->cls->name,"java/lang/StringBuilder")) {
            out->l=dvm_new_string(vm,o->utf8?o->utf8:"");return out->l!=0;
        }
        char buf[640];
        if (o->klass) snprintf(buf,sizeof buf,"%s%.600s",o->klass->is_primitive?"":(o->klass->access&0x200)?"interface ":"class ",o->klass->name);
        else snprintf(buf,sizeof buf,"%.600s@%x",o->cls->name,(unsigned)self);
        for (char *p=buf;*p;p++) if (*p=='/') *p='.';
        out->l=dvm_new_string(vm,buf);return out->l!=0;
    }
    if (!strcmp(cls,"java/lang/Math") && nargs==2 &&
        (!strcmp(method,"max") || !strcmp(method,"min"))) {
        bool max=method[1]=='a';
        if (!strcmp(sig,"(II)I")) out->i=(args[0].i>args[1].i)==max?args[0].i:args[1].i;
        else if (!strcmp(sig,"(JJ)J")) out->j=(args[0].j>args[1].j)==max?args[0].j:args[1].j;
        else return false;
        return true;
    }
    /* Standard boxed primitives. */
    if (self && !strcmp(method,"getClass") && !strcmp(sig,"()Ljava/lang/Class;")) {
        out->l=dvm_class_object(vm,dvm_object_class(vm,self));return out->l!=0;
    }
    if (!strcmp(cls,"java/lang/System") && !strcmp(method,"identityHashCode") && nargs==1) {
        out->i=args[0].l;return true;
    }
    if (self && !strcmp(cls,"java/lang/Object") && dvm_object_class(vm,self)) {
        const char *type=dvm_object_class(vm,self)->name;
        if (!strcmp(type,"java/lang/String")) cls=type;
        else if (!strcmp(type,"java/lang/Integer") || !strcmp(type,"java/lang/Long")) {
            struct dvm_object *v=dvm__obj(vm,self);
            if (!v->data) return false;
            size_t bytes=type[10]=='I'?4:8;
            if (!strcmp(method,"equals") && nargs==1) {
                struct dvm_object *other=dvm__obj(vm,args[0].l);
                out->i=other && other->cls==v->cls && other->data && !memcmp(v->data,other->data,bytes);return true;
            }
            if (!strcmp(method,"hashCode")) {
                uint64_t bits=0;memcpy(&bits,v->data,bytes);
                out->i=(int32_t)(bits^(bits>>32));return true;
            }
        }
    }
    if (self && !strcmp(cls,"java/lang/Object")) {
        if (!strcmp(method,"equals") && nargs==1) {out->i=self==args[0].l;return true;}
        if (!strcmp(method,"hashCode") && !nargs) {out->i=self;return true;}
    }
    if (!strcmp(cls,"java/lang/Boolean")) {
        if (!strcmp(method,"valueOf") && !strcmp(sig,"(Z)Ljava/lang/Boolean;")) {
            out->l=boxed_boolean(trace,vm,args[0].i);return out->l!=0;
        }
        if (!strcmp(method,"booleanValue") && self && (self==trace->booleans[0] || self==trace->booleans[1])) {
            out->i=self==trace->booleans[1];return true;
        }
    }
    if (!strcmp(cls,"java/io/PrintStream") && !strcmp(method,"println") && nargs==1 &&
        (self==trace->streams[0] || self==trace->streams[1])) {
        if (trace->log) fprintf(trace->log,"java_println=%s\n",self==trace->streams[1]?"stderr":"stdout");
        return true;
    }
    if (!strcmp(cls,"java/lang/System") && !strcmp(method,"getProperty") && (nargs==1 || nargs==2)) {
        const char *key=dvm_string_utf8(vm,args[0].l);
        if (!key || !*key) {
            dvm__throw(vm,key?"java/lang/IllegalArgumentException":"java/lang/NullPointerException","getProperty");
            return true;
        }
        for (unsigned i=0;i<trace->set_properties;i++) if (!strcmp(key,trace->properties[i].key)) {
            out->l=dvm_new_string(vm,trace->properties[i].value);return out->l!=0;
        }
        static const char *const props[][2]={
            {"os.name","Linux"},{"os.arch",GUEST_ARCH},{"java.vm.name","Dalvik"},
            {"file.separator","/"},{"path.separator",":"},{"line.separator","\n"},
            {"java.io.tmpdir","/tmp"},{"user.home","/"},{"file.encoding","UTF-8"}
        };
        for (unsigned i=0;i<sizeof props/sizeof props[0];i++) if (!strcmp(key,props[i][0])) {
            out->l=dvm_new_string(vm,props[i][1]);return out->l!=0;
        }
        out->l=nargs==2?args[1].l:0;return true;
    }
    if (self && !strcmp(cls,"java/lang/StringBuilder")) {
        struct dvm_object *obj=dvm__obj(vm,self);
        if (!obj) return false;
        if (!strcmp(method,"<init>") && (!nargs || !strcmp(sig,"(I)V"))) return true;
        if (!strcmp(method,"toString")) {
            out->l=dvm_new_string(vm,obj->utf8?obj->utf8:"");return out->l!=0;
        }
        if ((!strcmp(method,"append") || !strcmp(method,"<init>")) && nargs==1) {
            const char *part=NULL;char buf[64];
            if (sig[1]=='I') { snprintf(buf,sizeof buf,"%d",args[0].i);part=buf; }
            if (sig[1]=='C' && args[0].i>0 && args[0].i<128) { buf[0]=args[0].i;buf[1]=0;part=buf; }
            if (sig[1]=='L') part=args[0].l?dvm_string_utf8(vm,args[0].l):"null";
            if (!part && sig[1]=='L') {
                struct dvm_object *arg=dvm__obj(vm,args[0].l);
                if (arg && arg->cls && strstr(arg->cls->name,"Exception")) {
                    dvm_describe_exception(vm,args[0].l,buf,sizeof buf);part=buf;
                }
            }
            if (!part && sig[1]=='L' && args[0].l) {
                struct dvm_class *type=dvm_object_class(vm,args[0].l);
                struct dvm_method *to=type?dvm_find_method(vm,type,"toString","()Ljava/lang/String;"):NULL;
                union dvm_value value={0};
                if (type && !strcmp(type->name,"java/io/File")) part=file_path(vm,args[0].l);
                else if (to && to->has_code && dvm_call(vm,to,args[0].l,NULL,0,&value))
                    part=value.l?dvm_string_utf8(vm,value.l):"null";
                obj=dvm__obj(vm,self);
            }
            if (!obj || !part || strlen(part)+obj->utf8_len>1048576) return false;
            size_t len=strlen(part);
            char *p=realloc(obj->utf8,obj->utf8_len+len+1);
            if (!p) return false;
            memcpy(p+obj->utf8_len,part,len+1);obj->utf8=p;obj->utf8_len+=len;
            out->l=self;return true;
        }
    }
    if ((!strcmp(cls,"java/lang/String") || !strcmp(cls,"java/lang/CharSequence")) && self) {
        /* Java split(regex) for a single literal ASCII delimiter. */
        if (!strcmp(method,"split") && !strcmp(sig,"(Ljava/lang/String;)[Ljava/lang/String;")) {
            const char *sep=dvm_string_utf8(vm,args[0].l),*text=dvm_string_utf8(vm,self);
            if (!sep || !text || !*sep || sep[1] || (unsigned char)*sep>=128 ||
                strchr(".^$|?*+()[]{}\\",*sep)) return false;
            size_t len=strlen(text);
            if (len>65535) return false;
            while (len && text[len-1]==*sep) len--;
            unsigned count=len || !*text;
            for (size_t j=0;j<len;j++) if (text[j]==*sep) count++;
            out->l=dvm_new_array(vm,'L',"Ljava/lang/String;",count);
            if (!out->l) return false;
            char *buf=strndup(text,len);
            if (!buf) return false;
            char *part=buf;
            for (unsigned j=0;j<count;j++) {
                char *next=strchr(part,*sep);
                if (next) *next++=0;
                dvm_ref str=dvm_new_string(vm,part);
                if (!str) { free(buf);return false; }
                ((dvm_ref*)dvm__obj(vm,out->l)->data)[j]=str;
                part=next;
            }
            free(buf);return true;
        }
        const char *text=dvm_string_utf8(vm,self);
        if (!text) return false;
        size_t n=strlen(text);
        if (!nargs && !strcmp(method,"trim")) {
            JavaUnits u;
            if (!java_units(dvm__obj(vm,self),&u)) return false;
            size_t a=0,b=u.length;
            while (a<b && u.data[a]<=32) a++;
            while (b>a && u.data[b-1]<=32) b--;
            out->l=a || b<u.length?java_string_units(vm,u.data+a,b-a):self;
            free(u.data);return out->l!=0;
        }
        if (nargs==1 && !strcmp(method,"getBytes") && !strcmp(sig,"(Ljava/nio/charset/Charset;)[B")) {
            if (!args[0].l) {dvm__throw(vm,"java/lang/NullPointerException","charset");return true;}
            out->l=charset_bytes(trace,vm,self,args[0].l);return out->l!=0;
        }
        if (!strcmp(method,"getBytes") && !strcmp(sig,"()[B")) {
            out->l=java_utf8_array(vm,self);return out->l!=0;
        }
        if ((!nargs && (!strcmp(method,"hashCode") || !strcmp(method,"length"))) ||
            (nargs==1 && !strcmp(method,"charAt")) ||
            (nargs==2 && !strcmp(method,"subSequence") && !strcmp(sig,"(II)Ljava/lang/CharSequence;")) ||
            ((nargs==1 || nargs==2) && !strcmp(method,"substring"))) {
            JavaUnits u;
            if (!java_units(dvm__obj(vm,self),&u)) return false;
            if (!strcmp(method,"hashCode")) {
                uint32_t hash=0;
                for (size_t i=0;i<u.length;i++) hash=hash*31+u.data[i];
                out->i=(int32_t)hash;
            } else if (!nargs) out->i=(int32_t)u.length;
            else {
                size_t start=(uint32_t)args[0].i;
                size_t end=nargs==2?(uint32_t)args[1].i:u.length;
                bool at=method[0]=='c';
                if (start>end || end>u.length || (at && start==end))
                    dvm__throw(vm,"java/lang/StringIndexOutOfBoundsException","%s",method);
                else if (at) out->i=u.data[start];
                else out->l=java_string_units(vm,u.data+start,end-start);
            }
            free(u.data);return true;
        }
        if ((!strcmp(method,"lastIndexOf") || !strcmp(method,"indexOf")) && (nargs==1 || nargs==2)) {
            bool rev=method[0]=='l';
            const char *needle=NULL;
            char ch[2]={0};
            if (sig[1]=='I' && args[0].i>0 && args[0].i<128) {ch[0]=args[0].i;needle=ch;}
            else if (sig[1]=='L') needle=dvm_string_utf8(vm,args[0].l);
            if (!needle) return false;
            for (size_t i=0;i<n;i++) if ((unsigned char)text[i]>127) return false;
            int start=nargs==2?args[1].i:rev?(int)n:0;
            if (rev && start>(int)n) start=(int)n;
            if (!rev && start<0) start=0;
            size_t len=strlen(needle);out->i=-1;
            if (!rev && !len && start>(int)n) out->i=(int)n;
            for (int i=start;i>=0 && i<=(int)n;i+=rev?-1:1)
                if (len<=n-i && !memcmp(text+i,needle,len)) {out->i=i;break;}
            return true;
        }
        if (!strcmp(method,"concat") && nargs==1) {
            const char *suffix=dvm_string_utf8(vm,args[0].l);
            if (!suffix) {dvm__throw(vm,"java/lang/NullPointerException","concat");return true;}
            if (!*suffix) {out->l=self;return true;}
            if (n>1048576 || strlen(suffix)>1048576-n) return false;
            char *joined=malloc(n+strlen(suffix)+1);
            if (!joined) return false;
            memcpy(joined,text,n);strcpy(joined+n,suffix);
            out->l=dvm_new_string(vm,joined);free(joined);return out->l!=0;
        }
        if (!strcmp(method,"replace") && !strcmp(sig,"(CC)Ljava/lang/String;") && args[0].i>0 && args[0].i<128 && args[1].i>0 && args[1].i<128) {
            char *copy=strdup(text);if(!copy) return false;
            for (char *p=copy;*p;p++) if (*p==args[0].i) *p=args[1].i;
            out->l=dvm_new_string(vm,copy);free(copy);return out->l!=0;
        }
        if (!strcmp(method,"startsWith") || !strcmp(method,"endsWith")) {
            const char *other=dvm_string_utf8(vm,args[0].l);
            if (!other) return false;
            size_t len=strlen(other);
            size_t off=method[0]=='e'?n-len:nargs==2?(uint32_t)args[1].i:0;
            out->i=off<=n && len<=n-off && !memcmp(text+off,other,len);
            return true;
        }
        if (!strcmp(method,"isEmpty")) { out->i=n==0;return true; }
        if (!strcmp(method,"toString")) { out->l=self;return true; }
        if (!strcmp(method,"equals") && nargs==1) {
            const char *other=dvm_string_utf8(vm,args[0].l);
            out->i=other && !strcmp(text,other);return true;
        }
        if (!strcmp(method,"toLowerCase") || !strcmp(method,"toUpperCase")) {
            char *copy=malloc(n+1);
            if (!copy) return false;
            for (size_t i=0;i<n;i++) {
                unsigned char ch=text[i];
                if (ch>127) { free(copy);return false; }
                copy[i]=method[2]=='L'?tolower(ch):toupper(ch);
            }
            copy[n]=0;
            out->l=dvm_new_string(vm,copy);free(copy);return out->l!=0;
        }
    }
    (void)sig;
    return false;
}
static bool java_static(void *user,struct dvm *vm,const char *cls,const char *field,const char *type,union dvm_value *out)
{
    struct startup_trace *t=user;
    if (!strcmp(cls,"java/util/Locale") && !strcmp(type,"Ljava/util/Locale;") && !strcmp(field,"ROOT")) {
        if (!t->locale_root) {
            t->locale_root=dvm_new_object(vm,dvm_find_class_or_external(vm,cls));
            if (t->locale_root) dvm_pin(vm,t->locale_root);
        }
        out->l=t->locale_root;return out->l!=0;
    }
    if (!strcmp(cls,"android/os/Build") && !strcmp(type,"Ljava/lang/String;") &&
        (!strcmp(field,"CPU_ABI") || !strcmp(field,"CPU_ABI2"))) {
        out->l=dvm_new_string(vm,!strcmp(field,"CPU_ABI")?GUEST_ABI:"");return out->l!=0;
    }
    if (!strcmp(cls,"android/os/Build$VERSION") && !strcmp(type,"Ljava/lang/String;") &&
        !strcmp(field,"RELEASE")) {
        unsigned sdk=guest_sdk(t && t->launch?t->launch->min_sdk:0);
        out->l=dvm_new_string(vm,guest_property(sdk,"ro.build.version.release"));return out->l!=0;
    }
    if (!strcmp(cls,"android/os/Build$VERSION") && !strcmp(field,"SDK_INT") && !strcmp(type,"I")) {
        out->i=guest_sdk(t && t->launch?t->launch->min_sdk:0);return true; /* guest compatibility level, API coverage remains partial */
    }
    if (!strcmp(cls,"java/util/concurrent/TimeUnit") && !strcmp(type,"Ljava/util/concurrent/TimeUnit;")) {
        static const char *names[]={"NANOSECONDS","MICROSECONDS","MILLISECONDS","SECONDS","MINUTES","HOURS","DAYS"};
        for (unsigned i=0;i<7;i++) if (!strcmp(field,names[i])) {
            if (!t->units[i]) {
                t->units[i]=dvm_new_object(vm,dvm_find_class_or_external(vm,cls));
                if (t->units[i]) dvm_pin(vm,t->units[i]);
            }
            out->l=t->units[i];return out->l!=0;
        }
    }
    if (!strcmp(cls,"java/lang/Boolean") && (!strcmp(field,"TRUE") || !strcmp(field,"FALSE"))) {
        out->l=boxed_boolean(t,vm,field[0]=='T');return out->l!=0;
    }
    if (!strcmp(field,"TYPE") && !strncmp(cls,"java/lang/",10)) {
        static const char *names[]={"Void","Boolean","Byte","Character","Short","Integer","Long","Float","Double"};
        for (unsigned i=0;i<9;i++) if (!strcmp(cls+10,names[i])) {
            char desc[]={"VZBCSIJFD"[i],0};
            out->l=dvm_class_object(vm,dvm__define_primitive(vm,desc));return out->l!=0;
        }
    }
    if (!strcmp(cls,"java/lang/System") && !strcmp(type,"Ljava/io/PrintStream;") &&
        (!strcmp(field,"err") || !strcmp(field,"out"))) {
        unsigned k=!strcmp(field,"err");
        if (!t->streams[k]) t->streams[k]=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/io/PrintStream"));
        out->l=t->streams[k];return out->l!=0;
    }
    return false;
}
