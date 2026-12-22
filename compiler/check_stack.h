//! @file compiler/check_stack.h
//! @brief Called to check stack usage and exit if over limit.
//! @ingroup compiler

#ifndef CHECK_STACK_H
#define CHECK_STACK_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

// Defaults are 8M on linux and 2M on windows
// We choose a conservative value here of 1M
#define MAX_STACK_BYTES (1024 * 1024)

// We'll put this in a C file somewhere
extern uintptr_t g_stack_begin;

static inline void check_stack(void) {
    uint8_t marker;
    uintptr_t here = (uintptr_t)&marker;

    if (g_stack_begin == 0) {
        g_stack_begin = here;
        return;
    }

    uintptr_t size = (g_stack_begin > here)
        ? (g_stack_begin - here)
        : (here - g_stack_begin);

    if (size > MAX_STACK_BYTES) {
        fprintf(stderr, "Error: stack limit exceeded (nesting too deep)\n");
        exit(-1);
    }
}
#endif
