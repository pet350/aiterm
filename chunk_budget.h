// Part of the aiterm project
// chunk_budget.h header file
// Provider-independent automatic budgeting payload chunking
// By: Peter Talbott

#ifndef CHUNK_BUDGET_H
#define CHUNK_BUDGET_H

#include <stddef.h>

#define AITERM_CHUNK_MAX_PASSES		32U
#define AITERM_CHUNK_MIN_BYTES		256U

/* Logical text budget; reserves space for protocol/markup, not a token count. */
size_t chunk_context_capacity(size_t request, size_t prompt, int history);
size_t chunk_next_end(const char *text, size_t start, size_t length, size_t capacity);
size_t chunk_plan_count(const char *text, size_t length, size_t capacity);
size_t chunk_utf8_prefix(const char *text, size_t length, size_t limit);

#endif
