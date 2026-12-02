/* ABI3: SI electrical quantities; per-length quantities share the length unit.
 * Immutable accepted prefix, no pointer retention or native acceptance of trials. */
#ifndef SPICE_LTRA_ABI_H
#define SPICE_LTRA_ABI_H
#include <stdint.h>
#include <stddef.h>
#define SPICE_LTRA_ABI_VERSION 0x00030000u
typedef struct { double resistance,inductance,capacitance,conductance,length;
 double breakpoint_relative_tolerance,breakpoint_absolute_tolerance;
 double compact_relative_tolerance,compact_absolute_tolerance;
 uint32_t step_limit,trunc_dont_cut; } Parameters;
typedef struct { double t,v[6]; } Sample;
typedef struct { double delay,maximum_step; } Limits;
_Static_assert(sizeof(Limits)==16,"Limits ABI3 size");
typedef struct { double a[6][6],b[6],breakpoint,delay,maximum_step; } Stamp;
_Static_assert(sizeof(Parameters)==80,"Parameters ABI3 size");
_Static_assert(offsetof(Parameters,step_limit)==72,"Parameters ABI3 flags");
_Static_assert(sizeof(Sample)==56,"Sample ABI3 size");
_Static_assert(sizeof(Stamp)==360,"Stamp ABI3 size");
_Static_assert(offsetof(Stamp,maximum_step)==352,"Stamp ABI3 safe step");
/* Requested owned heap bytes, excluding allocator metadata/process RSS. */
typedef struct { uint64_t retained_bytes,peak_bytes,retained_samples; } Allocation;
_Static_assert(sizeof(Allocation)==24,"Allocation ABI3 size");
_Static_assert(offsetof(Allocation,retained_samples)==16,"Allocation ABI3 sample offset");
#endif
