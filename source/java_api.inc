/* Explicit boot-class signatures for method ID lookup. Resolution is distinct
 * from invocation. An unsupported invocation must stop the guest. */
static const struct { const char *owner,*name,*sig;bool is_static; } java_api[]={
    {"java/nio/Buffer","array","()Ljava/lang/Object;",false},
    {"java/nio/Buffer","hasArray","()Z",false},
    {"java/nio/Buffer","arrayOffset","()I",false},
    {"java/nio/Buffer","capacity","()I",false},
    {"java/nio/Buffer","position","()I",false},
    {"java/nio/Buffer","limit","()I",false},
    {"java/nio/Buffer","isDirect","()Z",false},
    {"java/lang/String","<init>","([B)V",false},
    {"java/lang/String","<init>","([BLjava/nio/charset/Charset;)V",false},
    {"java/lang/String","getBytes","()[B",false},
    {"java/lang/String","getBytes","(Ljava/nio/charset/Charset;)[B",false},
    {"java/lang/Object","toString","()Ljava/lang/String;",false},
    {"java/lang/Object","getClass","()Ljava/lang/Class;",false},
    {"java/lang/Class","getName","()Ljava/lang/String;",false},
    {"java/nio/charset/Charset","forName","(Ljava/lang/String;)Ljava/nio/charset/Charset;",true},
    {"java/nio/charset/Charset","defaultCharset","()Ljava/nio/charset/Charset;",true},
};
static uint64_t api_id(const char *cls,const char *name,const char *sig,bool is_static)
{
    for (unsigned i=0;i<sizeof java_api/sizeof java_api[0];i++)
        if (is_static==java_api[i].is_static && !strcmp(cls,java_api[i].owner) &&
            !strcmp(name,java_api[i].name) && !strcmp(sig,java_api[i].sig)) return 0x30000+i;
    return 0;
}
