/* Compiled as C to prove the header is usable from C. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "heapforge/heapforge.h"

int main(void) {
    char* text = hf_malloc(16);
    assert(text != NULL);
    strcpy(text, "heapforge");
    text = hf_realloc(text, 4096);
    assert(text != NULL && strcmp(text, "heapforge") == 0);
    assert(hf_usable_size(text) >= 4096);

    unsigned char* zeros = hf_calloc(100, 8);
    assert(zeros != NULL);
    for (int i = 0; i < 800; ++i) assert(zeros[i] == 0);
    assert(hf_calloc(SIZE_MAX / 2, 4) == NULL);

    hf_statistics stats;
    hf_get_statistics(&stats);
    assert(stats.live_blocks == 2);

    hf_free(text);
    hf_free(zeros);
    hf_free(NULL);
    hf_get_statistics(&stats);
    assert(stats.live_blocks == 0);
    puts("ok");
    return 0;
}
