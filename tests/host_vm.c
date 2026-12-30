#include "bionic.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
void probe_java_loader(FILE *);
void probe_apple_startup(FILE *);
void probe_android_inventory(FILE *);
bool probe_read_dex(void);
bool probe_execute_dex(int *);
bool probe_native(uint64_t *);

int main(int argc, char **argv)
{
    int sum=0;
    uint64_t result=0;
    if (!bionic_selftest() || !probe_read_dex() ||
        !probe_execute_dex(&sum) || !probe_native(&result)) return 1;
    printf("dex_execute=pass sum=%d\ndex_native=pass\njni_registered_roundtrip=pass\n",sum);
    FILE *log=tmpfile();
    if (!log) return 1;
    probe_java_loader(log);
    rewind(log);
    char buffer[512];
    int ok=0;
    while (fgets(buffer,sizeof buffer,log)) {
        fputs(buffer,stdout);
        if (!strcmp(buffer,"java_load_library=pass\n")) ok=1;
    }
    fclose(log);
    if (!ok) return 1;
    if (argc==2 && !strcmp(argv[1],"--startup")) {
        probe_android_inventory(stdout);
        probe_apple_startup(stdout);
    }
    return 0;
}
