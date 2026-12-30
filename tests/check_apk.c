#include "manifest.h"
#include "surface.h"
#include <stdlib.h>
#include "probe_root.h"
#include <assert.h>
#include <string.h>
int main(int argc, char **argv)
{
    assert(argc==2 && !strcmp(apk_mode(),argv[1]));
    if (!apk_active()) {
        assert(!app_open(ROOT "apple/classes.dex"));
        return 0;
    }
    AppFile *manifest=app_open(ROOT "apple/AndroidManifest.xml");
    LaunchInfo info;
    assert(manifest && manifest_parse(manifest->data,manifest->length,&info));
    assert(!strcmp(info.activity,"com/apple/android/music/common/MainActivity"));
    assert(!strcmp(info.application,"com/apple/android/music/AppleMusicApplication"));
    bool modern=!strcmp(argv[1],"apk_7_1_0");
    unsigned dex_count=modern?5:4;
    assert(info.min_sdk==(modern?32u:30u) && info.target_sdk==36 && info.version_code==(modern?1635u:1626u));
    assert(!manifest_parse(manifest->data,manifest->length-1,&info));
    memset(manifest->data+12,0xff,4);
    assert(!manifest_parse(manifest->data,manifest->length,&info));
    app_close(manifest);
    Icon icon;
    assert(icon_load(&icon) && icon.side==144);
    unsigned char frame[160][648];
    memset(frame,0x55,sizeof frame);
    assert(!icon_render(&icon,*frame,160,160,639));
    assert(!icon_render(&icon,*frame,100,160,648));
    assert(icon_render(&icon,*frame,160,160,648));
    for (unsigned y=0;y<160;y++) {
        assert(frame[y][639]==255);
        for (unsigned i=640;i<648;i++) assert(frame[y][i]==0x55);
    }
    free(icon.pixels);
    assert(!app_open(ROOT "apple/../fixture.dex"));
    assert(app_exists(ROOT "apple/classes5.dex")==modern);
    for (unsigned i=0;i<25+dex_count;i++) {
        char path[256];
        if (!i) strcpy(path,ROOT "apple/classes.dex");
        else if (i<dex_count) snprintf(path,sizeof path,ROOT "apple/classes%u.dex",i+1);
        else snprintf(path,sizeof path,ROOT "apple/lib/arm64-v8a/%s",apk_library(i-dex_count));
        AppFile *file=app_open(path);
        assert(file);
        char magic[4];
        assert(app_read(magic,1,4,file)==4);
        assert(!memcmp(magic,i<dex_count?"dex\n":"\177ELF",4));
        assert(app_seek(file,-1,SEEK_SET)!=0);
        assert(app_seek(file,0,SEEK_END)==0);
        assert(!app_read(magic,1,1,file));
        app_close(file);
    }
    assert(!apk_library(25));
    return 0;
}
