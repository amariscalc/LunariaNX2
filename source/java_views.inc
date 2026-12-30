/* Views refer to the map handle, never to its resizable storage. */
typedef struct {dvm_ref map;unsigned index,expected,kind;} MapView;
static bool map_view_new(struct dvm *vm,const char *type,MapView view,union dvm_value *out)
{
    out->l=dvm_new_object(vm,dvm_find_class_or_external(vm,type));
    struct dvm_object *o=dvm__obj(vm,out->l);
    if (!o || !(o->data=malloc(sizeof view))) return false;
    *(MapView*)o->data=view;return true;
}
static bool java_view(struct dvm *vm,struct dvm_object *o,const char *method,union dvm_value *out)
{
    const char *name=o->cls->name;
    bool entry=!strcmp(name,"java/util/HashMap$Node");
    bool iter=!strcmp(name,"java/util/HashMap$EntryIterator");
    if (!entry && !iter && strcmp(name,"java/util/HashMap$EntrySet") &&
        strcmp(name,"java/util/HashMap$Values")) return false;
    MapView *v=o->data;
    struct dvm_object *owner=v?dvm__obj(vm,v->map):NULL;
    MiniMap *m=owner?owner->data:NULL;
    if (!m) return false;
    if (entry && v->index<m->count) {
        if (!strcmp(method,"getKey")) {out->l=m->items[v->index].key;return true;}
        if (!strcmp(method,"getValue")) {out->l=m->items[v->index].value;return true;}
    } else if (iter) {
        if (!strcmp(method,"hasNext")) {out->i=v->index<m->count;return true;}
        if (!strcmp(method,"next")) {
            if (m->count!=v->expected) dvm__throw(vm,"java/util/ConcurrentModificationException","map");
            else if (v->index>=m->count) dvm__throw(vm,"java/util/NoSuchElementException","map");
            else if (v->kind==1) out->l=m->items[v->index++].key;
            else if (v->kind==2) out->l=m->items[v->index++].value;
            else {
                MapView item=*v;v->index++;
                return map_view_new(vm,"java/util/HashMap$Node",item,out);
            }
            return true;
        }
    } else {
        if (!strcmp(method,"size")) {out->i=m->count;return true;}
        if (!strcmp(method,"isEmpty")) {out->i=!m->count;return true;}
        if (!strcmp(method,"iterator")) {
            MapView it=*v;it.expected=m->count;
            return map_view_new(vm,"java/util/HashMap$EntryIterator",it,out);
        }
    }
    return false;
}
