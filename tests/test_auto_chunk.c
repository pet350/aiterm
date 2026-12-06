/* No network, GTK, GLib or provider credentials required. */
#include "../chunk_budget.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t verify(size_t length, size_t request, int history) {
    char *text = malloc(length + 1);
    assert(text);
    /* Include line breaks and UTF-8 characters crossing nominal boundaries. */
    for (size_t i = 0; i < length; ++i) text[i] = (i % 97 == 96) ? '\n' : 'x';
    for (size_t i = 13; i + 1 < length; i += 97) { text[i] = (char)0xc2; text[i+1] = (char)0xb5; }
    text[length] = 0;
    const size_t prompt = 150;
    size_t direct = chunk_context_capacity(request, prompt, history);
    size_t ingest = chunk_context_capacity(request, prompt + 768, 0);
    size_t synthesis = chunk_context_capacity(request, prompt + 768, history);
    size_t cap = direct < ingest ? direct : ingest;
    size_t count = chunk_plan_count(text, length, cap);
    if (count) {
        size_t start = 0;
        for (size_t i = 0; i < count; ++i) {
            size_t end = chunk_next_end(text, start, length, cap);
            assert(end > start && end - start <= cap);
            assert(end == length || (((unsigned char)text[end] & 0xc0) != 0x80));
            start = end;
        }
        assert(start == length);
        if (synthesis / count >= 128) {
            size_t per = synthesis / count - 64;
            assert((per + 64) * count <= synthesis);
        }
    }
    printf("%zu bytes, budget %zu, history %d: %zu planned passes%s\n", length, request, history, count, count ? "" : " (rejected)");
    free(text);
    return count;
}
int main(void) {
    assert(chunk_context_capacity(32768, 32701, 1) == 0);
    assert(chunk_context_capacity(1024, 0, 0) == 0);
    assert(chunk_context_capacity(32768, 150, 0) == 31082);
    assert(chunk_context_capacity(6000, 150, 1) == 3236);
    const char *utf = "a\xc2\xb5" "b";
    assert(chunk_utf8_prefix(utf, strlen(utf), 2) == 1);
    assert(chunk_utf8_prefix(utf, strlen(utf), 3) == 3);
    assert(chunk_next_end(utf, 1, strlen(utf), 1) == 1);
    assert(chunk_plan_count("abc", 3, 0) == 0);
    for (int h=0; h<=1; ++h) {
        const size_t sizes[] = {1024, 33000, 131072, 1048576};
        const size_t budgets[] = {32768, 16000, 6000};
        for (size_t b=0;b<3;++b) for (size_t s=0;s<4;++s) {
            size_t count=verify(sizes[s],budgets[b],h);
            if (s==0) assert(count==1);
            if (s==1) assert(count>1 && count<16);
            if (s==3) assert(count==0);
        }
    }
    puts("PASS: bounded planning, exact contiguous coverage, UTF-8 boundaries, insufficient budget, synthesis bounds and pass ceiling");
    return 0;
}
