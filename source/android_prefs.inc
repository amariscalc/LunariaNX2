/* Private, volatile preferences. No APK data or account information is logged.
 * commit() reports that no durable write was made. */
typedef struct { dvm_ref key;char kind;union dvm_value value; } Preference;
typedef struct { unsigned count;bool clear;dvm_ref parent;Preference items[128]; } PrefStore;
static int pref_index(struct dvm *vm,PrefStore *store,dvm_ref key)
{
    const char *s=dvm_string_utf8(vm,key);
    if (!s) return -1;
    for (unsigned i=0;i<store->count;i++) {
        const char *k=dvm_string_utf8(vm,store->items[i].key);
        if (k && !strcmp(k,s)) return (int)i;
    }
    return -1;
}
static dvm_ref pref_object(struct dvm *vm,dvm_ref parent)
{
    dvm_ref ref=dvm_new_object(vm,dvm_find_class_or_external(vm,parent?
        "android/content/SharedPreferences$Editor":"android/content/SharedPreferences"));
    struct dvm_object *o=dvm__obj(vm,ref);
    if (!o || !(o->data=calloc(1,sizeof(PrefStore)))) return 0;
    ((PrefStore*)o->data)->parent=parent;
    return ref;
}
static bool prefs(struct startup_trace *trace,struct dvm *vm,const char *cls,
    const char *method,dvm_ref self,const union dvm_value *args,int nargs,union dvm_value *out)
{
    if (!self || !trace->attached) return false;
    if ((self==trace->application || self==trace->base || self==trace->activity) &&
        !strcmp(method,"getSharedPreferences") && nargs==2 && !args[1].i) {
        const char *name=dvm_string_utf8(vm,args[0].l);
        if (!name || strchr(name,'/')) return false;
        for (unsigned i=0;i<32;i++) {
            if (!trace->prefs[i].ref) {
                dvm_ref ref=pref_object(vm,0);
                if (!ref) return false;
                trace->prefs[i].ref=ref;trace->prefs[i].name=args[0].l;
                dvm_pin(vm,ref);dvm_pin(vm,args[0].l);
                if (trace->log) fputs("preferences_open=volatile\n",trace->log);
            }
            if (!strcmp(name,dvm_string_utf8(vm,trace->prefs[i].name))) {
                out->l=trace->prefs[i].ref;return true;
            }
        }
        return false;
    }
    if (strcmp(cls,"android/content/SharedPreferences") && strcmp(cls,"android/content/SharedPreferences$Editor")) return false;
    struct dvm_object *o=dvm__obj(vm,self);
    if (!o || !o->cls || strcmp(o->cls->name,cls) || !o->data) return false;
    PrefStore *p=o->data;
    if (!p->parent && !strcmp(method,"getAll") && !nargs) {
        out->l=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/util/HashMap"));
        struct dvm_object *copy=dvm__obj(vm,out->l);
        if (!copy || !(copy->data=calloc(1,sizeof(MiniMap)+p->count*sizeof(MapItem)))) return false;
        MiniMap *map=copy->data;
        map->cap=map->count=p->count;
        for (unsigned i=0;i<p->count;i++) {
            Preference item=p->items[i];
            dvm_ref value=item.value.l;
            if (item.kind=='Z') value=boxed_boolean(trace,vm,item.value.i);
            else if (item.kind!='S' && item.kind!='T') {
                const char *type=item.kind=='J'?"java/lang/Long":item.kind=='I'?"java/lang/Integer":"java/lang/Float";
                value=dvm_new_object(vm,dvm_find_class_or_external(vm,type));
                struct dvm_object *boxed=dvm__obj(vm,value);
                if (!boxed || !(boxed->data=malloc(sizeof item.value))) return false;
                memcpy(boxed->data,&item.value,sizeof item.value);
            }
            if (!value) return false;
            map->items[i]=(MapItem){item.key,value};
        }
        return true;
    }
    if (!p->parent && !strcmp(method,"edit") && !nargs) {
        out->l=pref_object(vm,self);return out->l!=0;
    }
    if (p->parent && !nargs) {
        if (!strcmp(method,"clear")) {p->clear=true;out->l=self;return true;}
        if (strcmp(method,"apply") && strcmp(method,"commit")) return false;
        struct dvm_object *target=dvm__obj(vm,p->parent);
        if (!target || !target->data) return false;
        PrefStore *store=target->data;
        PrefStore next=*store;
        if (p->clear) next.count=0;
        for (unsigned i=0;i<p->count;i++) {
            Preference item=p->items[i];
            int pos=pref_index(vm,&next,item.key);
            if (!item.kind) {
                if (pos>=0) next.items[pos]=next.items[--next.count];
            } else {
                if (pos<0 && next.count==128) return false;
                if (pos<0) pos=next.count++;
                next.items[pos]=item;
            }
        }
        *store=next;p->count=0;p->clear=false;out->i=0;return true;
    }
    if (nargs<1 || !dvm_string_utf8(vm,args[0].l)) return false;
    int pos=pref_index(vm,p,args[0].l);
    if (!p->parent && !strcmp(method,"contains")) {out->i=pos>=0;return true;}
    bool remove=p->parent && !strcmp(method,"remove") && nargs==1;
    if (!remove && (nargs!=2 || strncmp(method,p->parent?"put":"get",3))) return false;
    const char *suffix=method+3;
    char kind=remove?0:!strcmp(suffix,"String")?'S':!strcmp(suffix,"StringSet")?'T':
        !strcmp(suffix,"Boolean")?'Z':!strcmp(suffix,"Int")?'I':!strcmp(suffix,"Long")?'J':!strcmp(suffix,"Float")?'F':0;
    if (!remove && !kind) return false;
    if (!p->parent) {
        if (pos<0) *out=args[1];
        else if (p->items[pos].kind!=kind) dvm__throw(vm,"java/lang/ClassCastException","preference type");
        else *out=p->items[pos].value;
        return true;
    }
    if (pos<0 && p->count==128) return false;
    if (pos<0) pos=p->count++;
    if ((kind=='S' || kind=='T') && !args[1].l) kind=0;
    p->items[pos]=(Preference){.key=args[0].l,.kind=kind};
    if (kind) p->items[pos].value=args[1];
    out->l=self;return true;
}
