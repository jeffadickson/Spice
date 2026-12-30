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

// ABI mirror of WaveformIO transient.h. Resolve only on the same module
// that supplied the native v1 writer, never on the legacy Apache adapter.
/* Optional extension for either v1 handle from this same module. One producer
 * may hold one lease. acquire returns width contiguous columns, each with
 * capacity doubles. Fill every lane for rows 0..n-1. submit(n) ends the lease
 * and transfers ownership. Never retain pointers after submit or release.
 * Both operations may block or return failure. On failure release the handle.
 * No finish or append with a lease outstanding. Release cancels a lease. */
typedef struct WfTransientBuffersV1 {
    double* (*acquire)(void*, size_t width, size_t capacity, char*, size_t);
    int (*submit)(void*, size_t rows, char*, size_t);
} WfTransientBuffersV1;
extern "C" const WfTransientBuffersV1* wf_transient_buffers_v1();
