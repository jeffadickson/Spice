#pragma once
#include <stddef.h>

// All buffers belong to the caller and expire when the call returns.
// Open a fresh UTF-8 path. Columns include time in seconds at index zero.
// Finalize only after successful simulation. Always release the opaque state.
struct SpiceArrowV1 {
    void* (*open)(const char*, size_t, const char* const*, const char* const*, char*, size_t);
    int (*append)(void*, size_t, const double* const*, char*, size_t);
    int (*finish)(void*, char*, size_t);
    void (*release)(void*);
};
extern "C" const SpiceArrowV1* spice_arrow_v1();
