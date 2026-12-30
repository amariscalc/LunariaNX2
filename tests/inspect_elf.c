#include "android_elf.h"
#include <stdio.h>
int main(int argc,char **argv)
{
    if(argc<2) return 2;
    struct android_elf_info info;
    char error[96];
    if (!android_elf_inspect(argv[1],&info,error,sizeof error)) {
        printf("ELF: FAIL %s\n",error);
        return 1;
    }
    printf("ELF: PASS (%llu bytes, %u dependencies, soname=%s)\n",
           (unsigned long long)info.file_size,info.needed_count,
           info.soname[0]?info.soname:"-");
    for(unsigned i=0;i<info.needed_count;++i)printf("needed=%s\n",info.needed[i]);
    return 0;
}
