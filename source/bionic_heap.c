#include <string.h>
#include "bionic_heap.h"
#include <stdlib.h>

static bool slot_index(uint64_t p, size_t *index)
{
    if (p<BIONIC_HEAP_BASE || (p-BIONIC_HEAP_BASE)/BIONIC_SLOT_BYTES>=BIONIC_SLOTS)
        return false;
    *index=(size_t)((p-BIONIC_HEAP_BASE)/BIONIC_SLOT_BYTES);
    return true;
}

void *bionic_heap_span(BionicHeap *h, uint64_t p, size_t length)
{
    if (!h) return NULL;
    if (p>=BIONIC_ERRNO && p-BIONIC_ERRNO<4 && length<=4-(p-BIONIC_ERRNO))
        return (unsigned char *)&h->guest_errno+(p-BIONIC_ERRNO);
    size_t k;
    if (!slot_index(p,&k) || !h->slots[k].data) return NULL;
    size_t offset=(size_t)((p-BIONIC_HEAP_BASE)%BIONIC_SLOT_BYTES);
    if (offset>h->slots[k].length || length>h->slots[k].length-offset) return NULL;
    return h->slots[k].data+offset;
}

bool bionic_release(BionicHeap *h, uint64_t p)
{
    if (!h) return false;
    if (!p) return true;
    size_t k;
    if (!slot_index(p,&k) || (p-BIONIC_HEAP_BASE)%BIONIC_SLOT_BYTES ||
        !h->slots[k].data) return false;
    free(h->slots[k].data);
    h->used-=h->slots[k].length;
    h->slots[k].data=NULL;
    h->slots[k].length=0;
    return true;
}

bool bionic_resize(BionicHeap *h,uint64_t p,uint64_t length,uint64_t *result)
{
    if (!h || !result) return false;
    *result=0;
    size_t k=0;
    if (p) {
        if (!slot_index(p,&k) || (p-BIONIC_HEAP_BASE)%BIONIC_SLOT_BYTES ||
            !h->slots[k].data) return false;
        if (!length) return bionic_release(h,p);
    } else {
        for (;k<BIONIC_SLOTS && h->slots[k].data;k++) {}
    }
    if (!length) length=1;
    if (k==BIONIC_SLOTS || length>BIONIC_MAX_BYTES-h->used+h->slots[k].length) {
        h->guest_errno=12; /* Android ENOMEM */
        return true;
    }
    unsigned char *data=realloc(h->slots[k].data,(size_t)length);
    if (!data) { h->guest_errno=12; return true; }
    /* Ensure no host allocator contents are exposed to the guest. */
    for (size_t i=h->slots[k].length;i<length;++i) data[i]=0;
    h->used=h->used-h->slots[k].length+(size_t)length;
    h->slots[k].data=data;
    h->slots[k].length=(size_t)length;
    *result=BIONIC_HEAP_BASE+(uint64_t)k*BIONIC_SLOT_BYTES;
    return true;
}

void bionic_heap_clear(BionicHeap *h)
{
    if (!h) return;
    for (size_t i=0;i<BIONIC_SLOTS;++i) free(h->slots[i].data);
    memset(h,0,sizeof *h);
}
