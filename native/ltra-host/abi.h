#ifndef SPICE_LTRA_HISTORY_ABI_H
#define SPICE_LTRA_HISTORY_ABI_H
#include "ltra_abi.h"
typedef Parameters SpiceLtraParameters;
typedef Sample SpiceLtraSample;
typedef Stamp SpiceLtraTrial;
typedef Limits SpiceLtraLimits;
unsigned spice_ltra_abi_version(void);
/* 0 success; -1 history; -2 safe-step cap; -3 model/control; -4 allocation. */
int spice_ltra_evaluate(const SpiceLtraParameters*,const SpiceLtraSample*,int,double,SpiceLtraTrial*);
int spice_ltra_limits(const SpiceLtraParameters*,SpiceLtraLimits*);
typedef Allocation SpiceLtraAllocation;
/* Explicit owned model-only context. NULL means invalid configuration. Native
 * upstream allocation failure aborts: no recoverable OOM/isolation guarantee.
 * No caller pointers retained. Caller alone accepts values by passing its FULL
 * immutable prefix. Evaluations are observationally pure, including rejection.
 * Serialize all calls per handle; free before unloading the owning DLL. */
void *spice_ltra_context_create(const SpiceLtraParameters*);
int spice_ltra_context_evaluate(void*,const SpiceLtraSample*,int,double,SpiceLtraTrial*);
void spice_ltra_context_free(void*);
/* 0 success, -1 null argument. Retained includes both cached prefixes and all
 * actual allocated capacities/event arrays; peak includes temporary construction
 * before cache eviction and candidate clones. Allocator overhead excluded. */
int spice_ltra_context_allocation(void*,SpiceLtraAllocation*);
#endif
