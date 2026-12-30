/* JNI uses little-endian 16-bit guest jchars. Copy via memcpy to allow
 * unaligned guest memory. Every returned copy belongs to its release API. */
static bool jni_strings(AppJNI *s,const BionicBus *bus,unsigned slot,uint64_t *x,
                        dvm_ref ref,struct dvm_object *obj)
{
    if (slot==163 || slot==167) {
        dvm_ref string=0;
        if (slot==163) {
            size_t count=(uint32_t)x[2];
            if (count>JAVA_TEXT_LIMIT) return false;
            const void *raw=count?bionic_address(bus,x[1],count*2,false):NULL;
            if (count && !raw) return false;
            uint16_t *units=malloc((count+1)*2);
            if (!units) return false;
            if (count) memcpy(units,raw,count*2);
            string=java_string_units(s->vm,units,count);
            free(units);
        } else {
            const char *text=app_text(bus,x[1]);
            JavaUnits u;
            if (!text || !decode_java((const unsigned char*)text,strlen(text),true,&u)) return false;
            string=java_string_units(s->vm,u.data,u.length);free(u.data);
        }
        x[0]=app_ref(s,string,s->level);return x[0]!=0;
    }
    if (!ref || !obj || obj->kind!=DVM_OBJ_STRING) return false;
    if (slot==166 || slot==170) {
        for (unsigned i=0;i<64;i++) {
            if (s->copies[i].ptr!=x[2] || s->copies[i].ref!=ref || s->copies[i].release!=slot) continue;
            if (!bionic_release(bus->heap,x[2])) return false;
            memset(&s->copies[i],0,sizeof s->copies[i]);return true;
        }
        return false;
    }
    JavaUnits u;
    if (!java_units(obj,&u)) return false;
    bool ok=false,region=slot==220 || slot==221;
    size_t first=region?(uint32_t)x[2]:0,count=region?(uint32_t)x[3]:u.length;
    char *encoded=NULL;
    if (first>u.length || count>u.length-first) {
        dvm__throw(s->vm,"java/lang/StringIndexOutOfBoundsException","JNI string region");
        goto done;
    }
    if (slot==164) {x[0]=u.length;ok=true;goto done;}
    size_t bytes=count*2;
    const void *src=u.data+first;
    if (slot==168 || slot==169 || slot==221) {
        encoded=encode_java(u.data+first,count,true,&bytes);
        if (!encoded) goto done;
        src=encoded;
        if (slot==168) {x[0]=bytes;ok=true;goto done;}
        if (slot==169) bytes++;
    }
    if (region) {
        if (bytes) {
            void *dst=bionic_address(bus,x[4],bytes,true);
            if (!dst) goto done;
            memcpy(dst,src,bytes);
        }
        ok=true;goto done;
    }
    if (slot!=165 && slot!=169) goto done;
    unsigned index=0;
    while (index<64 && s->copies[index].ptr) ++index;
    if (index==64) goto done;
    uint8_t *copy=x[2]?bionic_address(bus,x[2],1,true):NULL;
    if (x[2] && !copy) goto done;
    uint64_t ptr;
    if (!bionic_resize(bus->heap,0,bytes?bytes:2,&ptr) || !ptr) goto done;
    void *dst=bionic_heap_span(bus->heap,ptr,bytes);
    if (!dst) {bionic_release(bus->heap,ptr);goto done;}
    memcpy(dst,src,bytes);
    if (copy) *copy=1;
    s->copies[index].ptr=ptr;s->copies[index].ref=ref;s->copies[index].release=slot+1;
    x[0]=ptr;ok=true;
done:
    free(encoded);free(u.data);return ok;
}
