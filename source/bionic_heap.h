/* Per-thread guest heap and errno cell. Only guest offsets leave the allocator. */
#pragma once
#include "bionic.h"
#define BIONIC_HEAP_BASE UINT64_C(0x700100000000)
#define BIONIC_ERRNO (BIONIC_HEAP_BASE-16)
#define BIONIC_SLOT_BYTES (16u*1024u*1024u)
#define BIONIC_SLOTS 2048u
#define BIONIC_MAX_BYTES (8u*1024u*1024u)

struct BionicHeap {
    struct { unsigned char *data; size_t length; } slots[BIONIC_SLOTS];
    size_t used;
    uint32_t guest_errno;
    unsigned char utf8[2][4];
};

void *bionic_heap_span(BionicHeap *heap, uint64_t p, size_t length);
bool bionic_resize(BionicHeap *heap, uint64_t address, uint64_t length,
                   uint64_t *result);
bool bionic_release(BionicHeap *heap, uint64_t p);
void bionic_heap_clear(BionicHeap *heap);
