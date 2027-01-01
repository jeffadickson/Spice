// ARCH-QUAL-086. Exercise the private probe without loading an OSDI module.
// A minimal circuit exposes only fields the zero-history contract permits.
#include <math.h>
#include <stdio.h>
enum { OK = 0, E_BADPARM = 1, MODETRAN = 8 };
typedef struct {
    int CKTmode;
    double CKTag[1];
    double *CKTstate0;
} CKTcircuit;
#ifndef _MSC_VER
// The Windows bridge requests forced inlining. The portable contract test
// needs only the C11 spelling and makes no claims about generated code.
#define __forceinline inline
#endif
#include "../scripts/SoiProbe.h"

int main(void)
{
    double state[SOI_PROBE_STATES];
    CKTcircuit ckt = {MODETRAN | 2, {1e12}, state};
    // Cover both legal endpoints and each possible charge/current slot.
    for (int k = 0; k < SOI_PROBE_STATES - 1; ++k)
    {
        for (int j = 0; j < SOI_PROBE_STATES; ++j)
            state[j] = (j - 64) * 1e-15;
        double g = 2, i = 3;
        if (soi_probe(&ckt, &g, &i, 0, k) != OK || g != 0 || i != 0)
            return 1;
        for (int j = 0; j < SOI_PROBE_STATES; ++j)
        {
            const double expected = j == k + 1 ? 1e12 * ((k - 64) * 1e-15) : (j - 64) * 1e-15;
            if (state[j] != expected)
                return 2;
        }
    }
    // A rejected call must not store even a partial companion current.
    const int indices[] = {-1, SOI_PROBE_STATES - 1, 0, 0, 0};
    const double caps[] = {0, 0, 1e-30, NAN, 0};
    for (int k = 0; k < 5; ++k)
    {
        double g = 2, i = 3;
        ckt.CKTmode = k == 4 ? 2 : MODETRAN;
        state[0] = 4;
        state[1] = 5;
        if (soi_probe(&ckt, &g, &i, caps[k], indices[k]) != E_BADPARM ||
            g != 2 || i != 3 || state[0] != 4 || state[1] != 5)
            return 3;
    }
    puts("127 probe slots and 5 invalid calls checked");
    return 0;
}
