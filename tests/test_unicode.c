/* All Unicode scalar values in blocks, checked independently of the VM. */
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "java_codec.inc"

static void check(const uint16_t *src,size_t units,bool modified)
{
    size_t bytes;
    char *text=encode_java(src,units,modified,&bytes);
    assert(text && !text[bytes]);
    if (modified) assert(!memchr(text,0,bytes));
    JavaUnits decoded;
    assert(decode_java((unsigned char*)text,bytes,modified,&decoded));
    assert(decoded.length==units && !memcmp(src,decoded.data,units*2));
    free(text);free(decoded.data);
}
int main(void)
{
    unsigned scalars=0;
    for (unsigned base=0;base<0x110000;base+=256) {
        uint16_t units[512]={0};
        size_t used=0;
        for (unsigned i=base;i<base+256;i++) {
            if (i>=0xd800 && i<=0xdfff) continue;
            if (i<0x10000) units[used++]=i;
            else {
                units[used++]=0xd800+((i-0x10000)>>10);
                units[used++]=0xdc00+((i-0x10000)&1023);
            }
            scalars++;
        }
        check(units,used,false);check(units,used,true);
    }
    const unsigned char invalid[][4]={{0xc0,0x81},{0xc1,0x80},{0xe0,0x80,0x80},
        {0xf0,0x8f,0x80,0x80},{0xf4,0x90,0x80,0x80},{0x80},{0xff}};
    const unsigned lengths[]={2,2,3,4,4,1,1};
    JavaUnits decoded;
    for (unsigned i=0;i<sizeof lengths/sizeof *lengths;i++)
        assert(!decode_java(invalid[i],lengths[i],false,&decoded));
    assert(!decode_java((const unsigned char*)"\xf0\x9f\x8e\xa7",4,true,&decoded));
    assert(!decode_java((const unsigned char*)"\xc0",1,false,&decoded));
    assert(scalars==1112064);
    printf("PASS %u Unicode scalars round-tripped through standard and modified UTF-8, malformed inputs rejected\n",scalars);
}
