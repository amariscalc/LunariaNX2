#include "ndk_image.h"
#include <stdio.h>
#include <inttypes.h>
#include <string.h>

int main(int argc,char **argv)
{
    if (argc<2) return 2;
    NdkReport report;
    NdkImage *im=ndk_prepare_cxx(argv[1],&report,stdout);
    if (argc==3 && !strcmp(argv[2],"--reject")) {
        if (im) { ndk_discard(im); return 1; }
        return report.error[0] && !report.segments ? 0 : 1;
    }
    if (!im || !ndk_import_selftest(im)) { ndk_discard(im); return 1; }
    if (argc==3 && !strcmp(argv[2],"--init")) { bool ok=ndk_initialize(im,stdout);ndk_discard(im);return ok?0:1; }
    uint64_t off,value;
    while (scanf("%" SCNx64, &off)==1) {
        if (!ndk_read64(im,off,&value)) { ndk_discard(im); return 1; }
        printf("slot=%" PRIx64 " value=%" PRIx64 "\n",off,value);
    }
    ndk_discard(im);
    return ferror(stdin) ? 1 : 0;
}
