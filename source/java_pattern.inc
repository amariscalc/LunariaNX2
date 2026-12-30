/* Bounded ASCII literal + captured decimal sequence + literal pattern. */
typedef struct { size_t prefix,suffix;char single;char literal[]; } DecimalPattern;
typedef struct { dvm_ref pattern,text;size_t first,last,next; bool matched; } DecimalMatcher;
static bool java_pattern(struct dvm *vm,const char *cls,const char *method,dvm_ref self,
                         const union dvm_value *args,int nargs,union dvm_value *out)
{
    if (!strcmp(cls,"java/util/regex/Pattern") && nargs==1) {
        if (!strcmp(method,"compile")) {
            const char *expr=dvm_string_utf8(vm,args[0].l);
            if (expr && strlen(expr)==2 && expr[0]=='\\' && ispunct((unsigned char)expr[1])) {
                out->l=dvm_new_object(vm,dvm_find_class_or_external(vm,cls));
                struct dvm_object *obj=dvm__obj(vm,out->l);
                DecimalPattern *p=obj?calloc(1,sizeof *p):NULL;
                if (!p) return false;
                p->single=expr[1];obj->data=p;return true;
            }
            const char *digits=expr?strstr(expr,"(\\d+)"):NULL;
            if (!digits || strlen(expr)>4096) return false;
            const char *meta="[]{}.*+?()^$|\\";
            if (strcspn(expr,meta)!=(size_t)(digits-expr) || strpbrk(digits+5,meta)) return false;
            out->l=dvm_new_object(vm,dvm_find_class_or_external(vm,cls));
            struct dvm_object *o=dvm__obj(vm,out->l);
            if (!o) return false;
            DecimalPattern *p=calloc(1,sizeof *p+strlen(expr)+1);
            if (!p) return false;
            o->data=p;p->prefix=digits-expr;p->suffix=strlen(digits+5);
            memcpy(p->literal,expr,p->prefix);
            strcpy(p->literal+p->prefix,digits+5);
            return true;
        }
        if (!strcmp(method,"matcher") && self && dvm_string_utf8(vm,args[0].l)) {
            out->l=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/util/regex/Matcher"));
            struct dvm_object *o=dvm__obj(vm,out->l);
            DecimalMatcher *m=o?calloc(1,sizeof *m):NULL;
            if (!m) return false;
            o->data=m;m->text=args[0].l;m->pattern=self;return true;
        }
    }
    if (!strcmp(cls,"java/util/regex/Matcher") && self) {
        struct dvm_object *o=dvm__obj(vm,self);
        DecimalMatcher *m=o?o->data:NULL;
        if (!m) return false;
        struct dvm_object *pat=dvm__obj(vm,m->pattern);
        DecimalPattern *p=pat?pat->data:NULL;
        const char *text=dvm_string_utf8(vm,m->text);
        if (!p || !text) return false;
        if (!strcmp(method,"matches") || !strcmp(method,"find")) {
            bool full=!strcmp(method,"matches");
            size_t n=strlen(text);
            m->matched=false;
            if (p->single) {
                size_t start=full?0:m->next;
                const char *hit=start<n?strchr(text+start,p->single):NULL;
                if (hit && (!full || n==1)) {
                    m->first=hit-text;m->next=m->last=m->first+1;m->matched=true;
                }
                out->i=m->matched;return true;
            }
            for (size_t i=full?0:m->next;i+p->prefix+p->suffix<n;i++) {
                if (full && i) break;
                if (memcmp(text+i,p->literal,p->prefix)) continue;
                size_t start=i+p->prefix,len=strspn(text+start,"0123456789");
                if (!len || start+len+p->suffix>n || (full && start+len+p->suffix!=n)) continue;
                if (memcmp(text+start+len,p->literal+p->prefix,p->suffix)) continue;
                m->first=start;m->last=start+len;m->next=m->last+p->suffix;
                m->matched=true;break;
            }
            out->i=m->matched;return true;
        }
        if (!strcmp(method,"group") && m->matched && (!nargs || (uint32_t)args[0].i<=1)) {
            bool sub=nargs && args[0].i;
            if (p->single && sub) return false;
            size_t begin=sub?m->first:m->first-p->prefix;
            out->l=dvm_new_string_n(vm,text+begin,(sub?m->last:m->next)-begin);
            return out->l!=0;
        }
    }
    return false;
}
