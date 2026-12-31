/* Integer and reference fields. A field ID is local to the current JVM.
 * FP fields use the SIMD register bank and must not go through x0/x3. */
static bool jni_field_access(AppJNI *s,unsigned slot,uint64_t *x,dvm_ref receiver,
                             struct dvm_object *obj)
{
    bool stat=slot>=145;
    unsigned op=slot-(stat?145:95);
    bool write=op>=9;
    if (!obj || x[2]<0x20000 || x[2]-0x20000>=s->nfields) return false;
    struct dvm_field *f=s->fields[x[2]-0x20000];
    struct dvm_class *owner=stat?obj->klass:obj->cls;
    char kind="LZBCSIJFD"[op%9];
    if (!owner || !f || !f->type || !!(f->access&8)!=stat ||
        kind=='F' || kind=='D' || (*f->type=='['?'L':*f->type)!=kind ||
        !dvm__class_assignable(s->vm,owner,f->cls)) return false;
    union dvm_value value={0};
    if (write) {
        switch (kind) {
        case 'L':
            if (x[3]>=MAX_REFS || (x[3] && !s->refs[x[3]].ref)) return false;
            value.l=s->refs[x[3]].ref;
            if (value.l && !dvm__class_assignable(s->vm,dvm_object_class(s->vm,value.l),
                                                   dvm__class_by_desc(s->vm,f->type))) return false;
            break;
        case 'J':value.ju=x[3];break;
        case 'Z':value.i=(uint8_t)x[3]!=0;break;
        case 'B':value.i=(int8_t)x[3];break;
        case 'C':value.i=(uint16_t)x[3];break;
        case 'S':value.i=(int16_t)x[3];break;
        default:value.u=x[3];break;
        }
        return stat?dvm_set_static(s->vm,f->cls,f->name,f->type,value):
                    (dvm__set_field_from)(s->vm,receiver,f->cls,f->name,f->type,value);
    }
    bool ok=stat?dvm_get_static(s->vm,f->cls,f->name,f->type,&value):
                 (dvm__get_field_from)(s->vm,receiver,f->cls,f->name,f->type,&value);
    if (!ok) return false;
    if (kind=='L') {x[0]=app_ref(s,value.l,s->level);return !value.l || x[0];}
    x[0]=kind=='J'?value.ju:value.u;
    return true;
}
