/* jarray access always uses guest memory, including critical sections. */
static bool jni_arrays(AppJNI *s,const BionicBus *bus,unsigned slot,uint64_t *x,
                       dvm_ref ref,struct dvm_object *obj)
{
    const char *types="ZBCSIJFD";
    bool critical=slot>=222;
    char type=critical?(obj?obj->elem_kind:0):types[(slot-175)%8];
    if (!type || !strchr(types,type)) return false;
    size_t width=dvm__elem_width(type);
    if (slot<=182) {
        char desc[]={type,0};
        unsigned count=(uint32_t)x[1];
        if (count>1048576) return false;
        x[0]=app_ref(s,dvm_new_array(s->vm,type,desc,count),s->level);return x[0]!=0;
    }
    if (!obj || obj->kind!=DVM_OBJ_ARRAY || obj->elem_kind!=type) return false;
    if (slot>=199 && !critical) {
        uint32_t pos=(uint32_t)x[2],len=(uint32_t)x[3];
        if (pos>obj->length || len>obj->length-pos) return false;
        if (!len) return true;
        void *buffer=bionic_address(bus,x[4],len*width,slot<207);
        if (!buffer) return false;
        uint8_t *bytes=(uint8_t*)obj->data+pos*width;
        if (slot<207) memcpy(buffer,bytes,len*width);
        else memcpy(bytes,buffer,len*width);
        return true;
    }
    size_t size=width*obj->length,len=size?size:1;
    if (slot<=190 || slot==222) {
        unsigned i=0;while (i<64 && s->copies[i].ptr) ++i;
        if (i==64) return false;
        uint8_t *copy=x[2]?bionic_address(bus,x[2],1,true):NULL;
        if (x[2] && !copy) return false;
        uint64_t ptr;
        if (!bionic_resize(bus->heap,0,len,&ptr) || !ptr) return false;
        void *bytes=bionic_heap_span(bus->heap,ptr,len);
        if (!bytes) {bionic_release(bus->heap,ptr);return false;}
        if (size) memcpy(bytes,obj->data,size);
        if (copy) *copy=1;
        s->copies[i].ptr=ptr;s->copies[i].ref=ref;s->copies[i].release=critical?223:slot+8;
        x[0]=ptr;return true;
    }
    unsigned mode=(uint32_t)x[3];
    if (mode>2) return false;
    for (unsigned i=0;i<64;i++) {
        if (s->copies[i].ptr!=x[2] || s->copies[i].ref!=ref || s->copies[i].release!=slot) continue;
        void *bytes=bionic_heap_span(bus->heap,x[2],len);
        if (!bytes) return false;
        if (mode!=2 && size) memcpy(obj->data,bytes,size);
        if (mode==1) return true;
        if (!bionic_release(bus->heap,x[2])) return false;
        memset(&s->copies[i],0,sizeof s->copies[i]);return true;
    }
    return false;
}
