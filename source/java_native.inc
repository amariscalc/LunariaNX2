static bool jni_name_part(char *symbol,size_t cap,const char *p,size_t n)
{
    size_t off=strlen(symbol);
    for (size_t i=0;i<n;i++) {
        unsigned char ch=p[i];
        if (ch>127 || off+7>cap) return false;
        if ((ch>='a' && ch<='z') || (ch>='A' && ch<='Z') || (ch>='0' && ch<='9'))
            symbol[off++]=ch;
        else if (ch=='/') symbol[off++]='_';
        else if (ch=='_' || ch==';' || ch=='[') {
            symbol[off++]='_';symbol[off++]=ch=='_'?'1':ch==';'?'2':'3';
        } else {
            snprintf(symbol+off,cap-off,"_0%04x",ch);off+=6;
        }
        symbol[off]=0;
    }
    return true;
}
static bool java_native(void *user,struct dvm *vm,const char *cls,const char *method,
                        const char *sig,bool is_static,dvm_ref self,const union dvm_value *args,
                        int nargs,union dvm_value *out)
{
    struct startup_trace *trace=user;
    AppJNI *jni=trace->jni;
    if (!jni || jni->level || !trace->cxx || nargs<0 || nargs>6 || !sig || *sig!='(') return false;
    char symbol[768]="Java_",qualified[1536];
    const char *end=strchr(sig,')');
    if (!end || !end[1] || !strchr("VZBCSIJL[",end[1])) return false;
    if (!jni_name_part(symbol,sizeof symbol,cls,strlen(cls))) return false;
    strcat(symbol,"_");
    if (!jni_name_part(symbol,sizeof symbol,method,strlen(method))) return false;
    snprintf(qualified,sizeof qualified,"%s__",symbol);
    if (!jni_name_part(qualified,sizeof qualified,sig+1,end-sig-1)) return false;
    if (is_static) {
        struct dvm_class *owner=dvm_find_class(vm,cls);
        if (!owner) return false;
        self=dvm_class_object(vm,owner);
    }
    if (!self) return false;
    jni->level=1;
    uint64_t regs[7]={app_ref(jni,self,1)},raw=0;
    const char *arg=sig+1;
    bool ok=regs[0]!=0;
    for (int i=0;ok && i<nargs;i++,arg++) {
        if (arg>=end) {ok=false;break;}
        if (*arg=='L' || *arg=='[') {
            regs[i+1]=app_ref(jni,args[i].l,1);
            if (args[i].l && !regs[i+1]) ok=false;
            while (*arg=='[') arg++;
            if (*arg=='L') {arg=strchr(arg,';');if (!arg || arg>=end) {ok=false;break;}}
        } else if (*arg=='J') regs[i+1]=(uint64_t)args[i].j;
        else if (strchr("ZBCSI",*arg)) regs[i+1]=(uint32_t)args[i].i;
        else ok=false;
    }
    if (ok && arg==end) {
        if (trace->log) {
            fprintf(trace->log,"native_enter=%s.%s\n",cls,method);
            fflush(trace->log);
        }

    }
    NdkCallStatus status=ok && arg==end?
        ndk_java_method(trace->cxx,symbol,qualified,regs,nargs+1,&raw):NDK_UNRESOLVED;
    ok=status==NDK_RETURNED && !dvm_exception(vm);
    if (status==NDK_BLOCKED && !dvm_exception(vm)) {
        trace->native_stop=true;
        dvm__throw(vm,"java/lang/InternalError","Guest JNI execution stopped in %.96s",method);
    }
    if (ok) {
        switch (end[1]) {
            case 'L': case '[':
                if (raw>=MAX_REFS || (raw && !jni->refs[raw].ref)) ok=false;
                else out->l=jni->refs[raw].ref;
                break;
            case 'V':break;
            case 'J':out->j=(int64_t)raw;break;
            case 'Z':out->i=(uint8_t)raw!=0;break;
            case 'B':out->i=(int8_t)raw;break;
            case 'C':out->i=(uint16_t)raw;break;
            case 'S':out->i=(int16_t)raw;break;
            default:out->i=(int32_t)raw;
        }
    }
    while (jni->level) app_pop(jni);
    if (ok) {
        ++trace->jni_completed;
        if (trace->control) atomic_store(&trace->control->completed,trace->jni_completed);
    }
    trace->has_code=false;
    if (trace->control && ok && end[1]=='I') {
        snprintf(trace->last_method,sizeof trace->last_method,"%.63s",method);
        trace->last_code=out->i;
        trace->has_code=true;
    }

    if (ok && end[1]=='I' && trace->log) fprintf(trace->log,"dex_jni_status=%" PRId32 "\n",out->i);
    if (trace->log) fprintf(trace->log,"dex_jni=%s.%s result=%s\n",cls,method,ok?"returned":"blocked");
    if (trace->log) fflush(trace->log);
    return ok && !dvm_exception(vm);
}
