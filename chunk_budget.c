// Part of the aiterm project
// chunk_budget.c
// Provider-independent automatic budgeting payload chunking
// By: Peter Talbott

#include "chunk_budget.h"
#include <ctype.h>

size_t chunk_context_capacity(size_t request, size_t prompt, int history) {
    const size_t overhead = 1536;
    if (request <= overhead || prompt >= request - overhead) return 0;
    size_t available = request - overhead - prompt;
    return history ? available - available / 4 : available;
}

size_t chunk_utf8_prefix(const char *text, size_t length, size_t limit) {
    if (limit >= length) return length;
    while (limit && (((unsigned char)text[limit] & 0xc0) == 0x80)) --limit;
    return limit;
}

size_t chunk_next_end(const char *text, size_t start, size_t length, size_t capacity) {
    if (!capacity || start >= length) return start;
    if (length - start <= capacity) return length;
    size_t n = chunk_utf8_prefix(text + start, length - start, capacity);
    if (!n) return start;
    /* Prefer a newline near the end, never a tiny leading fragment. */
    for (size_t i = n; i > n - n / 4; --i)
        if (text[start + i - 1] == '\n') return start + i;
    return start + n;
}

size_t chunk_plan_count(const char *text, size_t length, size_t capacity) {
    size_t start = 0, count = 0;
    while (start < length) {
        size_t end = chunk_next_end(text, start, length, capacity);
        if (end <= start || ++count > AITERM_CHUNK_MAX_PASSES) return 0;
        start = end;
    }
    return count;
}
