/* C interface to the process-wide HeapForge heap. */
#ifndef HEAPFORGE_H
#define HEAPFORGE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct hf_statistics {
    size_t reserved_bytes;
    size_t allocated_bytes;
    size_t requested_bytes;
    size_t free_bytes;
    size_t largest_free_block;
    size_t live_blocks;
    uint64_t allocation_count;
    uint64_t deallocation_count;
    uint64_t failed_allocations;
} hf_statistics;

void* hf_malloc(size_t size);
void* hf_calloc(size_t count, size_t size);
void* hf_realloc(void* pointer, size_t size);
void hf_free(void* pointer);
size_t hf_usable_size(const void* pointer);
void hf_get_statistics(hf_statistics* out);

#ifdef __cplusplus
}
#endif

#endif /* HEAPFORGE_H */
