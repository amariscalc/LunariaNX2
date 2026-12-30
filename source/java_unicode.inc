#include "java_codec.inc"
static bool java_units(struct dvm_object *obj,JavaUnits *out)
{
    return obj && obj->kind==DVM_OBJ_STRING &&
        decode_java((const unsigned char*)obj->utf8,obj->utf8_len,false,out);
}
static dvm_ref java_string_units(struct dvm *vm,const uint16_t *units,size_t length)
{
    size_t bytes;
    char *text=encode_java(units,length,true,&bytes);
    if (!text) return 0;
    dvm_ref result=bytes<=JAVA_TEXT_LIMIT?dvm_new_string_n(vm,text,bytes):0;
    free(text);return result;
}
static dvm_ref java_utf8_array(struct dvm *vm,dvm_ref str)
{
    JavaUnits u;
    if (!java_units(dvm__obj(vm,str),&u)) return 0;
    size_t bytes;
    char *text=encode_java(u.data,u.length,false,&bytes);
    free(u.data);
    if (!text) return 0;
    dvm_ref array=dvm_new_array(vm,'B',"B",bytes);
    if (array) memcpy(dvm__obj(vm,array)->data,text,bytes);
    free(text);return array;
}
