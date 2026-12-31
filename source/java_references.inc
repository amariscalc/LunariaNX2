/* Explicit enqueue/poll only. This VM retains Java objects until shutdown. */
typedef struct {dvm_ref first,last;} RefQueue;
typedef struct {dvm_ref target,queue,next;bool phantom,queued;} JavaReference;

static bool reference_method(struct dvm *vm,const char *cls,const char *method,dvm_ref self,
                             const union dvm_value *args,int nargs,union dvm_value *out)
{
    struct dvm_object *o=dvm__obj(vm,self);
    if (!o || strncmp(cls,"java/lang/ref/",14)) return false;
    if (!strcmp(cls,"java/lang/ref/ReferenceQueue")) {
        if (!strcmp(method,"<init>") && !nargs && !o->data)
            return (o->data=calloc(1,sizeof(RefQueue)))!=NULL;
        RefQueue *q=o->data;
        if (!q || nargs || (strcmp(method,"poll") && strcmp(method,"remove"))) return false;
        if (!q->first && !strcmp(method,"remove")) {
            if (dvm__logical_main_thread(vm)) return false;
            dvm__throw(vm,"java/lang/InterruptedException","waiting for reference");
            vm->parked=true;return true;
        }
        out->l=q->first;
        if (q->first) {
            struct dvm_object *head=dvm__obj(vm,q->first);
            if (!head || !head->data) return false;
            JavaReference *h=head->data;
            q->first=h->next;h->next=0;h->queued=false;
            if (!q->first) q->last=0;
        }
        return true;
    }
    bool phantom=!strcmp(cls,"java/lang/ref/PhantomReference");
    if (!phantom && strcmp(cls,"java/lang/ref/SoftReference") &&
        strcmp(cls,"java/lang/ref/WeakReference") && strcmp(cls,"java/lang/ref/Reference")) return false;
    if (!strcmp(method,"<init>") && (nargs==1 || nargs==2) && !o->data) {
        dvm_ref queue=nargs==2?args[1].l:0;
        if (queue) {
            struct dvm_object *q=dvm__obj(vm,queue);
            if (!q || !q->cls || strcmp(q->cls->name,"java/lang/ref/ReferenceQueue") || !q->data) return false;
        }
        JavaReference *ref=calloc(1,sizeof *ref);
        if (!ref) return false;
        ref->target=args[0].l;ref->queue=queue;ref->phantom=phantom;
        o->data=ref;return true;
    }
    JavaReference *ref=o->data;
    if (!ref || nargs) return false;
    if (!strcmp(method,"get")) {out->l=ref->phantom?0:ref->target;return true;}
    if (!strcmp(method,"clear")) {ref->target=0;return true;}
    if (!strcmp(method,"isEnqueued")) {out->i=ref->queued;return true;}
    if (strcmp(method,"enqueue")) return false;
    out->i=0;
    if (!ref->queue) return true;
    struct dvm_object *obj=dvm__obj(vm,ref->queue);
    if (!obj || !obj->data) return false;
    RefQueue *q=obj->data;
    if (q->last) {
        struct dvm_object *last=dvm__obj(vm,q->last);
        if (!last || !last->data) return false;
        ((JavaReference*)last->data)->next=self;
    } else q->first=self;
    q->last=self;
    ref->target=0;ref->queue=0;ref->queued=true;out->i=1;
    return true;
}
