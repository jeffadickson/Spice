#pragma once
// ARCH-QUAL-086. The general bridge and the private single-instance load
// share the same checked zero-history probe. Keep the frame capacity in sync.
enum { SOI_PROBE_STATES = 128 };
static __forceinline int soi_probe(CKTcircuit *ckt, double *g, double *i, double cap, int state)
{
    // Probe the kernel's transient Jacobian with zero history. The host
    // integrates the returned terminal charges using its actual time step.
    if (state < 0 || state >= SOI_PROBE_STATES - 1 || cap != 0.0 || !(ckt->CKTmode & MODETRAN))
        return E_BADPARM;
    ckt->CKTstate0[state + 1] = ckt->CKTag[0] * ckt->CKTstate0[state];
    *g = *i = 0.0;
    return OK;
}
