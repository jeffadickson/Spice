/* Optional x64 MSVC qualification bridge for pinned Berkeley device kernels.
 * One OSDI library per kernel. No ngspice netlist, circuit solver or integrator.
 * V2 owns all electrical unknowns, including the floating body on DD and PD. */
#include "ngspice/cktdefs.h"
#include "ngspice/devdefs.h"
#include "ngspice/ngspice.h"
#include "ngspice/sperror.h"
#undef access
#include "osdi_abi.h"
#include "SoiStamp.h"
#include <setjmp.h>

#ifdef FD_KERNEL
#include "b3soifddef.h"
#define K(x) B3SOIFD##x
#define MODULE "b3soifd"
#define FLOAT_N 4
#elif defined(DD_KERNEL)
#include "b3soidddef.h"
#define K(x) B3SOIDD##x
#define MODULE "b3soidd"
#define FLOAT_N 5
#else
#include "b3soipddef.h"
#define K(x) B3SOIPD##x
#define MODULE "b3soipd"
#define FLOAT_N 5
#endif
#undef access
#undef printf
#undef fprintf
#undef fclose
#undef fopen
#undef vfprintf
#undef vprintf
#include <stdarg.h>
extern IFparm K(mPTable)[];
extern int K(mPTSize);
#ifdef PD_KERNEL
// The PD qualification cards have a resistive contact (separate P and B).
#define TIED_N 6
#else
#define TIED_N 5
#endif
enum
{
    N = 48,
    DIM = 49,
    FIELDS = 1024,
    STATES = 128
};
typedef struct
{
    double values[FIELDS];
    bool given[FIELDS];
} Card;
typedef struct
{
    double width, length, gmin, ad, as, pd, ps, debug;
    uint32_t map[N];
    double **gptr, **cptr, *g, *c;
    double f[N], q[N];
    unsigned pins, count;
    double temp;
} Instance;
/* The kernel pointers remain inside the instance. A thread-local
 * allocation cursor targets the instance-owned size-dependent block. This avoids
 * heap ownership in copyable OSDI bytes and cross-instance Newton history. */
typedef struct
{
    K(model) model;
    K(instance) dev;
    CKTcircuit ckt;
    CKTnode nodes[DIM];
    K(instance) initial;
    void *owner;
    // Keep real/imaginary pairs adjacent for the kernel. Only the active
    // square, including row and column zero, participates in each trial.
    double (*stamp)[2], rhs[DIM], v[DIM], state[STATES];
    unsigned stride;
    double pool[2048];
    unsigned used, next;
    int capture_dynamic;
#ifndef PD_KERNEL
    double body_factor;
#endif
} Frame;
// ARCH-QUAL-075. Put the pointer tables and numeric scratch after the
// fixed header. Only diagnostic descriptors need the extra debug nodes.
// Rebind these views whenever a copied instance first becomes active.
enum { TERMINALS = 6 };
typedef struct
{
    double *gptr[TERMINALS * TERMINALS], *cptr[TERMINALS * TERMINALS];
    double g[TERMINALS * TERMINALS], c[TERMINALS * TERMINALS];
    double stamp[(TERMINALS + 1) * (TERMINALS + 1)][2];
} TerminalMatrices;
typedef struct
{
    double *gptr[N * N], *cptr[N * N];
    double g[N * N], c[N * N];
    double stamp[DIM * DIM][2];
} DiagnosticMatrices;
#define MATRIX_OFFSET(member) (sizeof(Instance) + sizeof(Frame) + (diagnostic ? offsetof(DiagnosticMatrices, member) : offsetof(TerminalMatrices, member)))
static void bind_matrices(Instance *s, Frame *f)
{
    if (s->count > TERMINALS)
    {
        DiagnosticMatrices *m = (DiagnosticMatrices *)(f + 1);
        s->gptr = m->gptr;
        s->cptr = m->cptr;
        s->g = m->g;
        s->c = m->c;
        f->stamp = m->stamp;
    }
    else
    {
        TerminalMatrices *m = (TerminalMatrices *)(f + 1);
        s->gptr = m->gptr;
        s->cptr = m->cptr;
        s->g = m->g;
        s->c = m->c;
        f->stamp = m->stamp;
    }
}
static __declspec(thread) Frame *active;
#define frame (*active)
#ifndef PD_KERNEL
// ARCH-QUAL-076. Only the geometry coefficient is invariant. Voltage
// and temperature dependent terms and derivatives remain in the load.
double spice_body_factor(void)
{
    return frame.body_factor;
}
#endif
static __declspec(thread) jmp_buf failure;
double CONSTroot2 = 1.4142135623730951, CONSTvt0 = 0.025864925786328753;
static void message(int kind, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
}
static IFfrontEnd front = {.IFerrorf = message};
IFfrontEnd *SPfrontEnd = &front;
void *tmalloc(size_t n)
{
    if (n > sizeof(frame.pool) - frame.used)
        longjmp(failure, 1);
    void *p = (char *)frame.pool + frame.used;
    frame.used += (unsigned)((n + 7) & ~(size_t)7);
    return p;
}
void txfree(const void *p)
{
    (void)p;
}
void controlled_exit(int code)
{
    (void)code;
    longjmp(failure, 1);
}
/* Keep the upstream model checker active without creating per-process files. */
FILE *newfopen(const char *path, const char *mode)
{
    return fopen("NUL", "w");
}
int win_x_fclose(FILE *f)
{
    return fclose(f);
}
int win_x_fprintf(FILE *f, const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    int n = vfprintf(f, fmt, a);
    va_end(a);
    return n;
}
int win_x_printf(const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    int n = vfprintf(stderr, fmt, a);
    va_end(a);
    return n;
}
int CKTmkVolt(CKTcircuit *ckt, CKTnode **node, IFuid name, char *suffix)
{
    if (frame.next >= DIM || !strcmp(suffix, "Temp") || !strcmp(suffix, "drain") || !strcmp(suffix, "source"))
        return E_BADPARM;
    *node = &frame.nodes[frame.next];
    (*node)->number = frame.next++;
    return OK;
}
int CKTdltNNum(CKTcircuit *ckt, int node)
{
    return OK;
}
int CKTinst2Node(CKTcircuit *ckt, void *inst, int pin, CKTnode **node, IFuid *name)
{
    return E_BADPARM;
}
static inline void clear_stamp(void)
{
    memset(frame.stamp, 0, frame.stride * frame.stride * sizeof frame.stamp[0]);
}

double *SMPmakeElt(SMPmatrix *m, int r, int c)
{
    if ((unsigned)r >= frame.stride || (unsigned)c >= frame.stride)
        longjmp(failure, 1);
    return frame.stamp[(unsigned)r * frame.stride + (unsigned)c];
}
int NIintegrate(CKTcircuit *ckt, double *g, double *i, double cap, int state)
{
    // Probe the kernel's transient Jacobian with zero history. The host
    // integrates the returned terminal charges using its actual time step.
    if (state < 0 || state >= STATES - 1 || cap != 0.0 || !(ckt->CKTmode & MODETRAN))
        return E_BADPARM;
    ckt->CKTstate0[state + 1] = ckt->CKTag[0] * ckt->CKTstate0[state];
    *g = *i = 0.0;
    return OK;
}
static const IFparm *fields[FIELDS];
static void *access_param(void *inst, void *model, uint32_t id, uint32_t flags)
{
    Instance *s = inst;
    if (id >= FIELDS)
        return NULL;
    if (id == 0)
        return &s->width;
    if (id == 1)
        return &s->length;
    if (id == 2)
        return &s->gmin;
    if (id == 3)
        return &s->ad;
    if (id == 4)
        return &s->as;
    if (id == 5)
        return &s->pd;
    if (id == 6)
        return &s->ps;
    if (id == 7)
        return &s->debug;
    Card *card = model;
    if (flags & SPICE_OSDI_ACCESS_FLAG_SET)
        card->given[id] = true;
    return &card->values[id];
}
static void setup_model(void *h, void *model, const SpiceOsdiSimParas *p, SpiceOsdiInitInfo *res)
{
    Card *card = model;
    if (fabs(card->values[8]) != 1)
        res->flags = SPICE_OSDI_EVAL_RET_FLAG_FATAL;
}
static const char *diagnostics[] = {
#ifdef PD_KERNEL
    "Vbs",   "Ids",  "Ic",  "Ibs", "Ibd", "Iii", "Ig",  "Gigg", "Gigd", "Gigb",
    "Igidl", "Itun", "Ibp", "Cbb", "Cbd", "Cbg", "Qbf", "Qjs",  "Qjd"
#else
    "Vbs",    "Ids",   "Ic",       "Ibs",   "Ibd",     "Iii",   "Igidl", "Itun",  "Ibp",    "Abeff",  "Vbs0eff",
    "Vbseff", "Xc",    "Cbb",      "Cbd",   "Cbg",     "Qbody", "Qbf",   "Qjs",   "Qjd",    "Gm",     "Gmbs",
    "Gds",    "Gme",   "Vbs0teff", "Vth",   "Vgsteff", "Xcsat", "Qac0",  "Qsub0", "Qsubs1", "Qsubs2", "Qsub",
    "Qdrn",   "Qgate", "Vdscv",    "Vcscv", "Cbe",     "Dum1",  "Dum2",  "Dum3",  "Dum4",   "Dum5"
#endif
};
#define DEBUG_COUNT (sizeof diagnostics / sizeof diagnostics[0])
static void setup_checked(bool diagnostic, bool resistive, void *h, void *inst, void *model, double t, uint32_t pins,
                          const SpiceOsdiSimParas *p, SpiceOsdiInitInfo *res)
{
    Instance *s = inst;
    s->pins = pins;
    const unsigned base = resistive ? 6 : (pins == 5 ? TIED_N : FLOAT_N);
    s->count = base;
    s->temp = t;
    if (s->debug == -1
#ifdef PD_KERNEL
        || s->debug == 1
#endif
    )
        s->count += DEBUG_COUNT;
    if (diagnostic != (s->count > base) || s->count > N || (resistive && pins != 5))
        res->flags = SPICE_OSDI_EVAL_RET_FLAG_FATAL;
    ((Frame *)(s + 1))->owner = NULL;
    if (s->debug != 0 && s->debug != 1 && s->debug != -1)
        res->flags = SPICE_OSDI_EVAL_RET_FLAG_FATAL;
    if (s->ad < 0 || s->as < 0 || s->pd < 0 || s->ps < 0)
        res->flags = SPICE_OSDI_EVAL_RET_FLAG_FATAL;
    if (!(s->width > 0 && s->length > 0 && s->gmin >= 0 && t > 0))
        res->flags = SPICE_OSDI_EVAL_RET_FLAG_FATAL;
}
#define SETUP_WRAPPER(fn, flag, contact)                                                                                        \
    static void fn(void *h, void *inst, void *model, double t, uint32_t pins, const SpiceOsdiSimParas *p,              \
                   SpiceOsdiInitInfo *res)                                                                             \
    {                                                                                                                  \
        setup_checked(flag, contact, h, inst, model, t, pins, p, res);                                                          \
    }
SETUP_WRAPPER(setup_normal, false, false)
SETUP_WRAPPER(setup_debug, true, false)
SETUP_WRAPPER(setup_resistive, false, true)
#define BAD SPICE_OSDI_EVAL_RET_FLAG_FATAL
// ARCH-QUAL-081. Setup fixes stride to n+1 for this frame. Exposing the
// small constant dimensions lets the compiler unroll the complex-to-real
// gather and clear exactly the local square before conductive replay.
static __forceinline void capture_square(Instance *s, Frame *a, unsigned n)
{
    const unsigned stride = n + 1;
    for (unsigned r = 0; r < n; ++r)
        for (unsigned c = 0; c < n; ++c)
            s->c[r * n + c] = a->stamp[(r + 1) * stride + c + 1][0];
    memset(a->stamp, 0, stride * stride * sizeof a->stamp[0]);
    memset(a->rhs, 0, stride * sizeof a->rhs[0]);
}

// Finish both Jacobians while the small square is hot. Preserve the
// kernel's residual summation order even on cancellation-heavy rows.
static __forceinline void finish_square(Instance *s, Frame *a, unsigned n, bool extract)
{
    for (unsigned r = 0; r < n; ++r)
    {
        double f = -a->rhs[r + 1];
        for (unsigned c = 0; c < n; ++c)
        {
            const double g = a->stamp[(r + 1) * (n + 1) + c + 1][0];
            s->g[r * n + c] = g;
            f += g * a->v[c + 1];
        }
        s->f[r] = f;
    }
    if (extract)
        soi_extract_capacitance(s->c, s->g, n * n, 1e12);
}

// Called once at the end of the dynamic stamp and once after re-stamping
// with zero charge conductances. Only the first visit requests a replay.
// Keep the kernel's charge states intact and reset just the matrix and RHS.
int spice_capture_dynamic(void)
{
    if (!frame.capture_dynamic)
        return 0;
    frame.capture_dynamic = 0;
    Instance *s = frame.owner;
    // Only ordinary transient descriptors request replay. Include ground
    // in the reset, never in the exported Jacobian.
#ifdef SPICE_SOI_ISOTHERMAL
    switch (s->count)
    {
    case 4: capture_square(s, active, 4); break;
    case 5: capture_square(s, active, 5); break;
    case 6: capture_square(s, active, 6); break;
    default: capture_square(s, active, s->count); break;
    }
#else
    capture_square(s, active, s->count);
#endif
    return 1;
}

#ifdef SPICE_SOI_ISOTHERMAL
extern int spice_isothermal_load(GENmodel *, CKTcircuit *);
#endif

static uint32_t evaluate(void *h, void *inst, void *model, const SpiceOsdiSimInfo *info)
{
    Instance *s = inst;
    Card *card = model;
    if (setjmp(failure))
        return BAD;
    active = (Frame *)(s + 1);
    const int sign = (int)card->values[8];
    K(model) *m = &frame.model;
    K(instance) *d = &frame.dev;
    CKTcircuit *ckt = &frame.ckt;
    if (frame.owner != s)
    {
        memset(&frame, 0, sizeof frame);
        bind_matrices(s, active);
        frame.stride = s->count + 1;
        frame.next = s->pins + 1;
        const K(instance) terminals = {.K(dNode) = 1,
                                       .K(gNode) = 2,
                                       .K(sNode) = 3,
                                       .K(eNode) = 4,
#ifdef PD_KERNEL
                                       // The PD input order is D G S E B T P. With P absent,
                                       // upstream setup allocates a floating body even when B is supplied.
                                       .K(bNodeExt) = s->pins == 5 ? 5 : -1,
                                       .K(tempNodeExt) = -1,
                                       .K(pNodeExt) = -1};
        if (s->pins == 5)
            fprintf(stderr, "BSIM3SOI PD: fifth node alone leaves the body floating (no P contact).\n");
#else
                                       .K(bNodeExt) = s->pins == 5 ? 5 : -1,
                                       .K(tempNodeExt) = -1,
                                       .K(pNodeExt) = 0};
#endif
        memcpy(d, &terminals, sizeof terminals);
        m->gen.GENinstances = &d->gen;
        m->gen.GENmodName = "soi";
        d->gen.GENmodPtr = &m->gen;
        d->gen.GENname = "m";

        IFvalue v = {.iValue = 1};
        if (K(mParam)(sign > 0 ? K(_MOD_NMOS) : K(_MOD_PMOS), &v, (GENmodel *)m))
            return BAD;
        for (int i = 9; i < FIELDS && fields[i]; i++)
            if (card->given[i])
            {
                double x = card->values[i];
                if (fields[i]->dataType & IF_REAL)
                    v.rValue = x;
                else if (x >= INT_MIN && x <= INT_MAX && x == trunc(x))
                    v.iValue = (int)x;
                else
                    return BAD;
                if (K(mParam)(fields[i]->id, &v, (GENmodel *)m))
                    return BAD;
            }
        d->K(w) = s->width;
        d->K(l) = s->length;
        d->K(wGiven) = d->K(lGiven) = 1;
        d->K(drainArea) = s->ad;
        d->K(sourceArea) = s->as;
        d->K(drainPerimeter) = s->pd;
        d->K(sourcePerimeter) = s->ps;
        d->K(drainAreaGiven) = d->K(sourceAreaGiven) = 1;
        d->K(drainPerimeterGiven) = d->K(sourcePerimeterGiven) = 1;
        d->K(debugMod) = (int)s->debug;
        d->K(debugModGiven) = 1;
        ckt->CKTtemp = s->temp;
        ckt->CKTnomTemp = 300.15;
        ckt->CKTgmin = s->gmin;
        ckt->CKTreltol = 1e-3;
        ckt->CKTabstol = 1e-12;
        ckt->CKTvoltTol = 1e-6;
        ckt->CKTmode = MODEDCOP | MODEINITFLOAT;
        ckt->CKTrhs = frame.rhs;
        ckt->CKTrhsOld = frame.v;
        ckt->CKTstate0 = frame.state;
        int states = 0;
        if (K(setup)(NULL, (GENmodel *)m, ckt, &states) || states != K(numStates) || states > STATES || frame.next != s->count + 1 ||
            d->K(pNode) < 0 || d->K(pNode) >= DIM || d->K(bNode) < 0 || d->K(bNode) >= DIM ||
            K(temp)((GENmodel *)m, ckt))
            return BAD;
#ifdef DD_KERNEL
        // The charge row belongs to B, never the external contact P.
        if (s->pins == 5 && s->count == 6 && (d->K(pNode) != 5 || d->K(bNode) != 6))
            return BAD;
#endif
#ifndef PD_KERNEL
        // Recomputed after every setup, including temperature changes and
        // relocated copies. Preserve the two independently rounded exp calls.
        const double exponent = -d->pParam->K(dvbd1) * d->pParam->K(leff) / d->pParam->K(litl);
        frame.body_factor = d->pParam->K(dvbd0) * (exp(0.5 * exponent) + 2 * exp(exponent));
#endif
        memcpy(&frame.initial, d, sizeof *d);
        frame.owner = s;
    }
    // Restore the pristine instance for every Newton trial and rejected step.
#ifdef SPICE_SOI_ISOTHERMAL
    // The pinned layouts place every mutable load field before pParam.
    // Size parameters, Given bits and stamp pointers are setup-only. Restore
    // all operating-point fields even on rejected trials and AC/DC changes.
    memcpy(d, &frame.initial, offsetof(K(instance), pParam));
    memset(frame.state, 0, K(numStates) * sizeof frame.state[0]);
#else
    memcpy(d, &frame.initial, sizeof *d);
    memset(frame.state, 0, sizeof frame.state);
#endif
    memset(frame.rhs, 0, sizeof frame.rhs);
    // Floating-body DC bias constraints must not clamp a transient trial.
    const bool dynamic = info->abstime > 0.0;
    ckt->CKTmode = MODEINITFLOAT | (dynamic ? 0 : MODEDCOP);
    clear_stamp();
    for (unsigned i = 0; i < s->count; i++)
        frame.v[i + 1] = info->prev_solve[s->map[i]];
    // Seed the voltage limiter at the actual trial bias, not at ground.
    frame.state[d->K(vg)] = frame.v[2];
    frame.state[d->K(vd)] = frame.v[1];
    frame.state[d->K(vs)] = frame.v[3];
    frame.state[d->K(ve)] = frame.v[4];
    frame.state[d->K(vds)] = sign * (frame.v[1] - frame.v[3]);
    frame.state[d->K(vbd)] = sign * (frame.v[d->K(bNode)] - frame.v[1]);
    frame.state[d->K(vp)] = frame.v[d->K(pNode)];
    frame.state[d->K(vbs)] = sign * (frame.v[d->K(bNode)] - frame.v[3]);
#ifdef DD_KERNEL
    // The body-to-source shunt can balance a saturated contact at an
    // enormous finite bias. If adding one thermal voltage (kT/q) leaves
    // the junction bias unchanged, the diode law cannot resolve that
    // scale in binary64. Reject the trial rather than clipping the body.
    if (d->K(bodyMod) == 1)
    {
        const double vbs = frame.state[d->K(vbs)];
        const double vbd = frame.state[d->K(vbd)];
        if (vbs + m->K(vtm) == vbs || vbd + m->K(vtm) == vbd)
            return BAD;
    }
#endif
    const double rate = 1e12;
    const bool fused = dynamic && s->debug == 0;
    frame.capture_dynamic = fused;
    if (fused)
    {
        ckt->CKTmode = MODETRAN | MODEINITFLOAT;
        ckt->CKTag[0] = rate;
    }
    // ARCH-QUAL-080. The specialized kernel has one instance and folds
    // only these invariant branches. Keep the ordinary load for all others.
#ifdef SPICE_SOI_ISOTHERMAL
    const bool ordinary = fused && d->K(debugMod) == 0 && !ckt->CKTbypass &&
        !(m->K(shMod) == 1 && d->K(rth0) != 0.0) &&
        ckt->CKTmode == (MODETRAN | MODEINITFLOAT) && ckt->CKTag[0] == 1e12;
    const int status = ordinary ? spice_isothermal_load((GENmodel *)m, ckt) : K(load)((GENmodel *)m, ckt);
#else
    const int status = K(load)((GENmodel *)m, ckt);
#endif
    if (status || frame.capture_dynamic)
        return BAD;
#ifdef SPICE_SOI_ISOTHERMAL
    if (ordinary)
    {
        switch (s->count)
        {
        case 4: finish_square(s, active, 4, true); break;
        case 5: finish_square(s, active, 5, true); break;
        case 6: finish_square(s, active, 6, true); break;
        default: return BAD;
        }
    }
    else
#endif
        finish_square(s, active, s->count, false);
    // Negative debug mode in these kernels requests diagnostic equations
    // with no displacement-current stamps (their line850 path).
    if (s->debug < 0)
    {
        memset(s->q, 0, sizeof s->q);
        memset(s->c, 0, s->count * s->count * sizeof(double));
        return 0;
    }
    // The transient and AC paths do not stamp identical derivatives.
    // Recover C from (G + a*C) - G at a fixed probe rate in reciprocal
    // seconds. A picosecond scale keeps femtofarads visible alongside mS.

    if (dynamic && !fused)
    {
        ckt->CKTmode = MODETRAN | MODEINITFLOAT;
        ckt->CKTag[0] = rate;
        clear_stamp();
    }
    else if (!dynamic)
    {
        ckt->CKTmode = MODEINITSMSIG | MODEAC;
        ckt->CKTomega = 1;
    }
    if (!fused && K(load)((GENmodel *)m, ckt))
        return BAD;
    memset(s->q, 0, s->count * sizeof s->q[0]);
    s->q[0] = sign * frame.state[d->K(qd)];
    s->q[1] = sign * frame.state[d->K(qg)];
    s->q[3] = sign * frame.state[d->K(qe)];
    double body_q = sign * frame.state[d->K(qb)];
    if (d->K(bNode) > 0)
        s->q[d->K(bNode) - 1] = body_q;
    s->q[2] = -(s->q[0] + s->q[1] + s->q[3] + body_q);
#ifdef SPICE_SOI_ISOTHERMAL
    if (ordinary)
        return 0;
#endif
    if (dynamic)
    {
        if (!fused)
            for (unsigned r = 0; r < s->count; ++r)
                for (unsigned c = 0; c < s->count; ++c)
                    s->c[r * s->count + c] = frame.stamp[(r + 1) * frame.stride + c + 1][0];
        soi_extract_capacitance(s->c, s->g, s->count * s->count, rate);
        return 0;
    }
    // At omega = 1 rad/s the imaginary admittance is dQ/dV in farads.
    clear_stamp();
    if (K(acLoad)((GENmodel *)m, ckt))
        return BAD;
    for (unsigned r = 0; r < s->count; r++)
        for (unsigned c = 0; c < s->count; c++)
            s->c[r * s->count + c] = frame.stamp[(r + 1) * frame.stride + c + 1][1];
    return 0;
}
static void load_f(void *inst, void *m, double *dst)
{
    Instance *s = inst;
    for (unsigned i = 0; i < s->count; i++)
        dst[s->map[i]] += s->f[i];
}
static void load_q(void *inst, void *m, double *dst)
{
    Instance *s = inst;
    for (unsigned i = 0; i < s->count; i++)
        dst[s->map[i]] += s->q[i];
}
static void load_g(void *inst, void *m)
{
    Instance *s = inst;
    for (unsigned i = 0; i < s->count * s->count; i++)
        *s->gptr[i] += s->g[i];
}
static void load_c(void *inst, void *m, double alpha)
{
    Instance *s = inst;
    for (unsigned i = 0; i < s->count * s->count; i++)
        *s->cptr[i] += alpha * s->c[i];
}
#define EXPORT __declspec(dllexport)
#ifdef DD_KERNEL
#define DESCRIPTOR_COUNT 5
#else
#define DESCRIPTOR_COUNT 4
#endif
EXPORT uint32_t OSDI_VERSION_MAJOR = 0, OSDI_VERSION_MINOR = 3, OSDI_NUM_DESCRIPTORS = DESCRIPTOR_COUNT;
// Private loader contract, independent of the standard OSDI ABI. These
// noise-free devices reconstruct trial outputs from the pristine kernel
// and the supplied bias. No trial byte is accepted integration history.
EXPORT uint32_t SPICE_REPLAYABLE_SCRATCH_V1 = 1;
// ARCH-QUAL-072. After serial initialization separate instances may
// evaluate concurrently. The generated load has a trial-local NaN latch.
EXPORT uint32_t SPICE_PARALLEL_INSTANCE_V1 = 1;
EXPORT uint32_t OSDI_DESCRIPTOR_SIZE = sizeof(SpiceOsdiDescriptor);
EXPORT SpiceOsdiDescriptor OSDI_DESCRIPTORS[DESCRIPTOR_COUNT];
static SpiceOsdiNode nodes[DESCRIPTOR_COUNT][N];
static const char *node_names[] = {"d", "g", "s", "e", "Body", "Body"};
static SpiceOsdiJacobianEntry jac[DESCRIPTOR_COUNT][N * N];
static SpiceOsdiParamOpvar params[FIELDS];
static const char *names[FIELDS] = {"w", "l", "junction_gmin", "ad", "as", "pd", "ps", "debug", "polarity"};
// DllMain publishes immutable type metadata, never per-circuit state.
int __stdcall DllMain(void *module, unsigned reason, void *reserved)
{
    if (reason != 1)
        return 1;
    unsigned count = 9;
    for (int i = 0; i < K(mPTSize); i++)
    {
        IFparm *field = &K(mPTable)[i];
        if (!(field->dataType & (IF_REAL | IF_INTEGER)) || !(field->dataType & IF_SET))
            continue;
        if (count == FIELDS)
            return 0;
        names[count] = field->keyword;
        fields[count++] = field;
    }
    for (unsigned i = 0; i < count; i++)
    {
        params[i].name = &names[i];
        params[i].flags = i < 8 ? SPICE_OSDI_PARA_KIND_INST : SPICE_OSDI_PARA_KIND_MODEL;
    }
    for (unsigned t = 0; t < DESCRIPTOR_COUNT; t++)
    {
        const bool resistive = t == 4;
        const bool diagnostic = t == 2 || t == 3;
        unsigned n = resistive ? 6 : ((t & 1) ? TIED_N : FLOAT_N);
        for (unsigned j = 0; j < n; j++)
            nodes[t][j].name = node_names[j];
        if (resistive)
            nodes[t][4].name = "p";
        if (diagnostic)
            for (unsigned j = 0; j < DEBUG_COUNT; j++)
                nodes[t][n++].name = diagnostics[j];
        for (unsigned j = 0; j < n * n; j++)
        {
            jac[t][j].nodes = (SpiceOsdiNodePair){j / n, j % n};
            jac[t][j].flags = SPICE_OSDI_JACOBIAN_ENTRY_RESIST | SPICE_OSDI_JACOBIAN_ENTRY_REACT;
            jac[t][j].react_ptr_off = MATRIX_OFFSET(cptr) + j * sizeof(double *);
        }
        OSDI_DESCRIPTORS[t] = (SpiceOsdiDescriptor){.name = resistive ? MODULE "_resistive"
                                                            : t == 3   ? MODULE "_tied_diagnostic"
                                                            : t == 2 ? MODULE "_diagnostic"
                                                            : t == 1 ? MODULE "_tied"
                                                                     : MODULE,
                                                    .num_nodes = n,
                                                    .num_terminals = (resistive || (t & 1)) ? 5 : 4,
                                                    .nodes = nodes[t],
                                                    .num_jacobian_entries = n * n,
                                                    .jacobian_entries = jac[t],
                                                    .num_params = count,
                                                    .num_instance_params = 8,
                                                    .param_opvar = params,
                                                    .node_mapping_offset = offsetof(Instance, map),
                                                    .jacobian_ptr_resist_offset = MATRIX_OFFSET(gptr),
                                                    .bound_step_offset = UINT32_MAX,
                                                    .instance_size = sizeof(Instance) + sizeof(Frame) +
                                                        (diagnostic ? sizeof(DiagnosticMatrices) : sizeof(TerminalMatrices)),
                                                    .model_size = sizeof(Card),
                                                    .access = access_param,
                                                    .setup_model = setup_model,
                                                    .setup_instance = resistive ? setup_resistive
                                                                      : diagnostic ? setup_debug : setup_normal,
                                                    .eval = evaluate,
                                                    .load_residual_resist = load_f,
                                                    .load_residual_react = load_q,
                                                    .load_jacobian_resist = load_g,
                                                    .load_jacobian_react = load_c};
    }
    return 1;
}
