/* Reference lists. Arrays.asList keeps the original array as backing store. */
typedef struct {dvm_ref array;uint32_t count,capacity,version;bool fixed,immutable,set;} GuestList;
typedef struct {dvm_ref list;uint32_t at,version;bool removable,read_only;} GuestIterator;
static bool list_type(const char *name)
{
    return !strcmp(name,"java/util/concurrent/CopyOnWriteArrayList") || !strcmp(name,"java/util/ArrayDeque") || !strcmp(name,"java/util/LinkedList") ||
           !strcmp(name,"java/util/concurrent/ConcurrentLinkedQueue") || !strcmp(name,"java/util/ArrayList") || !strcmp(name,"java/util/Arrays$ArrayList") ||
           !strcmp(name,"java/util/HashSet") || !strcmp(name,"java/util/LinkedHashSet") ||
           !strcmp(name,"java/util/Collections$SingletonList") || !strcmp(name,"java/util/Collections$EmptyList");
}
static GuestList *guest_list(struct dvm *vm,dvm_ref self)
{
    struct dvm_object *o=dvm__obj(vm,self);
    return o && o->cls && list_type(o->cls->name)?o->data:NULL;
}
static bool list_init(struct dvm *vm,dvm_ref ref,dvm_ref array,unsigned capacity,bool fixed,bool immutable)
{
    struct dvm_object *o=dvm__obj(vm,ref);
    if (!o || !o->cls || !list_type(o->cls->name) || o->data || capacity>65536) return false;
    GuestList *list=calloc(1,sizeof *list);
    if (!list) return false;
    o->data=list;
    list->fixed=fixed;list->immutable=immutable;list->set=strstr(o->cls->name,"Set")!=NULL;
    if (array) {
        struct dvm_object *a=dvm__obj(vm,array);
        if (!a || a->kind!=DVM_OBJ_ARRAY || a->elem_kind!='L') return false;
        list->capacity=list->count=a->length;list->array=array;
    } else {
        list->capacity=capacity;
        list->array=dvm_new_array(vm,'L',NULL,capacity);
    }
    return list->array!=0;
}
static bool list_add(struct dvm *vm,GuestList *list,dvm_ref value,union dvm_value *out)
{
    if (list->fixed || list->immutable) {
        dvm__throw(vm,"java/lang/UnsupportedOperationException","add");return true;
    }
    dvm_ref *items=dvm__obj(vm,list->array)->data;
    if (list->set) {
        const char *text=dvm_string_utf8(vm,value);
        for (unsigned i=0;i<list->count;i++) {
            const char *s=dvm_string_utf8(vm,items[i]);
            if (value==items[i] || (text && s && !strcmp(text,s))) {out->i=0;return true;}
        }
    }
    if (list->count==list->capacity) {
        if (list->capacity>=65536) return false;
        unsigned n=list->capacity?list->capacity*2:8;
        if (n>65536) n=65536;
        dvm_ref array=dvm_new_array(vm,'L',NULL,n);
        if (!array) return false;
        dvm_ref *next=dvm__obj(vm,array)->data;
        memcpy(next,items,list->count*sizeof *items);
        list->array=array;list->capacity=n;items=next;
    }
    items[list->count++]=value;list->version++;out->i=1;return true;
}
static bool java_lists(struct dvm *vm,const char *cls,const char *method,const char *sig,
                       dvm_ref self,const union dvm_value *args,int nargs,union dvm_value *out)
{
    const char *wrapper="java/util/Collections$UnmodifiableSet";
    if (!self && !strcmp(cls,"java/util/Collections") && !strcmp(method,"unmodifiableSet") &&
        !strcmp(sig,"(Ljava/util/Set;)Ljava/util/Set;")) {
        struct dvm_object *original=dvm__obj(vm,args[0].l);
        if (original && original->cls && !strcmp(original->cls->name,wrapper) && original->data) {
            out->l=args[0].l;return true;
        }
        GuestList *set=guest_list(vm,args[0].l);
        if (!set || !set->set) return false;
        out->l=dvm_new_object(vm,dvm_find_class_or_external(vm,wrapper));
        struct dvm_object *view=dvm__obj(vm,out->l);
        if (!view || !(view->data=malloc(sizeof(dvm_ref)))) return false;
        dvm_pin(vm,args[0].l);
        *(dvm_ref*)view->data=args[0].l;return true;
    }
    struct dvm_object *view=dvm__obj(vm,self);
    if (view && view->cls && !strcmp(view->cls->name,wrapper) && view->data) {
        if (!strcmp(method,"add") || !strcmp(method,"remove") || !strcmp(method,"clear") ||
            !strcmp(method,"addAll") || !strcmp(method,"removeAll") || !strcmp(method,"retainAll")) {
            dvm__throw(vm,"java/lang/UnsupportedOperationException","unmodifiableSet");return true;
        }
        if (!strcmp(method,"iterator")) {
            /* The iterator of a read-only view must reject remove. */
            dvm_ref source=*(dvm_ref*)view->data;
            if (!java_lists(vm,"java/util/Set",method,sig,source,args,nargs,out)) return false;
            GuestIterator *iter=dvm__obj(vm,out->l)->data;
            iter->read_only=true;return true;
        }
        self=*(dvm_ref*)view->data;
    }
    if (!self && !strcmp(cls,"java/util/Arrays") && !strcmp(method,"asList") && nargs==1) {
        if (!args[0].l) {dvm__throw(vm,"java/lang/NullPointerException","asList");return true;}
        out->l=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/util/Arrays$ArrayList"));
        return list_init(vm,out->l,args[0].l,0,true,false);
    }
    if (!self && !strcmp(cls,"java/util/Collections") &&
            ((!strcmp(method,"singletonList") && nargs==1) || (!strcmp(method,"emptyList") && !nargs))) {
        out->l=dvm_new_object(vm,dvm_find_class_or_external(vm,nargs?"java/util/Collections$SingletonList":"java/util/Collections$EmptyList"));
        if (!list_init(vm,out->l,0,nargs,true,true)) return false;
        GuestList *l=guest_list(vm,out->l);
        if (nargs) ((dvm_ref*)dvm__obj(vm,l->array)->data)[l->count++]=args[0].l;
        return true;
    }
    if (!self) return false;
    if (!strcmp(method,"<init>") && list_type(cls) && (!nargs || !strcmp(sig,"(I)V") || !strcmp(sig,"(IF)V")))
        return list_init(vm,self,0,nargs?(unsigned)args[0].i:0,false,false);
    struct dvm_object *o=dvm__obj(vm,self);
    if (o && o->cls && !strcmp(o->cls->name,"java/util/ArrayList$Itr") && o->data) {
        GuestIterator *it=o->data;
        GuestList *l=guest_list(vm,it->list);
        if (!l) return false;
        if (!strcmp(method,"hasNext")) {out->i=it->at<l->count;return true;}
        if (!strcmp(method,"next")) {
            if (it->version!=l->version) dvm__throw(vm,"java/util/ConcurrentModificationException","next");
            else if (it->at>=l->count) dvm__throw(vm,"java/util/NoSuchElementException","next");
            else {
                out->l=((dvm_ref*)dvm__obj(vm,l->array)->data)[it->at++];
                it->removable=true;
            }
            return true;
        }
        if (!strcmp(method,"remove") && !strcmp(sig,"()V")) {
            if (it->read_only || l->fixed || l->immutable) dvm__throw(vm,"java/lang/UnsupportedOperationException","remove");
            else if (!it->removable) dvm__throw(vm,"java/lang/IllegalStateException","remove");
            else if (it->version!=l->version || it->at>l->count)
                dvm__throw(vm,"java/util/ConcurrentModificationException","remove");
            else {
                dvm_ref *a=dvm_array_data(vm,l->array);
                memmove(a+it->at-1,a+it->at,(l->count-it->at)*sizeof *a);
                a[--l->count]=0;
                it->at--;it->version=++l->version;it->removable=false;
            }
            return true;
        }
    }
    GuestList *list=guest_list(vm,self);
    if (!list || !list->array) return false;
    bool linked=!strcmp(o->cls->name,"java/util/LinkedList");
    if (linked || !strcmp(o->cls->name,"java/util/ArrayDeque") ||
        !strcmp(o->cls->name,"java/util/concurrent/ConcurrentLinkedQueue")) {
        bool first=!strcmp(method,"push") || !strcmp(method,"offerFirst") || !strcmp(method,"addFirst");
        if (nargs==1 && (first || !strcmp(method,"offer") || !strcmp(method,"add") ||
                         !strcmp(method,"offerLast") || !strcmp(method,"addLast"))) {
            if (!linked && !args[0].l) {dvm__throw(vm,"java/lang/NullPointerException","offer");return true;}
            if (!list_add(vm,list,args[0].l,out)) return false;
            if (first && !dvm_exception(vm)) {
                dvm_ref *a=dvm_array_data(vm,list->array);
                memmove(a+1,a,(list->count-1)*sizeof *a);a[0]=args[0].l;
            }
            return true;
        }
        bool peek=!strcmp(method,"peek") || !strcmp(method,"peekFirst") || !strcmp(method,"peekLast");
        bool poll=!strcmp(method,"poll") || !strcmp(method,"pollFirst") || !strcmp(method,"pollLast");
        bool get=!strcmp(method,"getFirst") || !strcmp(method,"getLast") || !strcmp(method,"element");
        if (!nargs && (peek || poll || get || !strcmp(method,"pop") || !strcmp(method,"remove") ||
                       !strcmp(method,"removeFirst") || !strcmp(method,"removeLast"))) {
            if (!list->count) {
                if (!peek && !poll) dvm__throw(vm,"java/util/NoSuchElementException","empty deque");
                out->l=0;return true;
            }
            dvm_ref *a=dvm_array_data(vm,list->array);
            unsigned pos=strstr(method,"Last")?list->count-1:0;
            out->l=a[pos];
            if (!peek && !get) {
                list->count--;list->version++;
                if (!pos) memmove(a,a+1,list->count*sizeof *a);
                a[list->count]=0;
            }
            return true;
        }
    }
    if (!strcmp(method,"size")) {out->i=list->count;return true;}
    if (!strcmp(method,"isEmpty")) {out->i=list->count==0;return true;}
    if (!strcmp(method,"add") && nargs==2 && sig[1]=='I' && !list->set) {
        unsigned pos=(unsigned)args[0].i;
        if (pos>list->count) {dvm__throw(vm,"java/lang/IndexOutOfBoundsException","add");return true;}
        if (!list_add(vm,list,args[1].l,out)) return false;
        if (dvm_exception(vm)) return true;
        dvm_ref *a=dvm__obj(vm,list->array)->data;
        memmove(a+pos+1,a+pos,(list->count-pos-1)*sizeof *a);
        a[pos]=args[1].l;return true;
    }
    if (!strcmp(method,"add") && nargs==1) return list_add(vm,list,args[0].l,out);
    if (!strcmp(method,"iterator") && !nargs) {
        /* Cooperative VM. Freeze a private copy for each snapshot iterator. */
        if (!strcmp(o->cls->name,"java/util/concurrent/CopyOnWriteArrayList")) {
            self=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/util/ArrayList"));
            if (!self || !list_init(vm,self,0,list->count,true,true)) return false;
            GuestList *copy=guest_list(vm,self);
            if (list->count) memcpy(dvm_array_data(vm,copy->array),dvm_array_data(vm,list->array),
                                    list->count*sizeof(dvm_ref));
            copy->count=list->count;
            list=copy;
        }
        out->l=dvm_new_object(vm,dvm_find_class_or_external(vm,"java/util/ArrayList$Itr"));
        struct dvm_object *it=dvm__obj(vm,out->l);
        if (!it || !(it->data=malloc(sizeof(GuestIterator)))) return false;
        *(GuestIterator*)it->data=(GuestIterator){self,0,list->version,false,false};return true;
    }
    dvm_ref *items=dvm__obj(vm,list->array)->data;
    if (nargs==1 && (!strcmp(method,"contains") || !strcmp(method,"remove") || !strcmp(method,"indexOf")) &&
        sig[1]=='L') {
        const char *key=dvm_string_utf8(vm,args[0].l);
        unsigned i=0;
        for (;i<list->count;i++) {
            const char *s=dvm_string_utf8(vm,items[i]);
            if (items[i]==args[0].l || (s && key && !strcmp(s,key))) break;
        }
        bool found=i<list->count;
        if (!strcmp(method,"indexOf")) out->i=found?(int)i:-1;
        else out->i=found;
        if (found && !strcmp(method,"remove")) {
            if (list->fixed || list->immutable) {
                dvm__throw(vm,"java/lang/UnsupportedOperationException","remove");return true;
            }
            memmove(items+i,items+i+1,(list->count-1-i)*sizeof *items);
            items[--list->count]=0;list->version++;
        }
        return true;
    }
    if (!strcmp(method,"get") && nargs==1) {
        if ((unsigned)args[0].i>=list->count) dvm__throw(vm,"java/lang/IndexOutOfBoundsException","get");
        else out->l=items[args[0].i];
        return true;
    }
    if (!strcmp(method,"toArray") && !nargs) {
        out->l=dvm_new_array(vm,'L',NULL,list->count);
        if (!out->l) return false;
        memcpy(dvm__obj(vm,out->l)->data,items,list->count*sizeof *items);return true;
    }
    return false;
}
