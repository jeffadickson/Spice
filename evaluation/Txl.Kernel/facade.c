/* Private model-only TXL facade. Upstream equations included unmodified under
 * their Regents/Modified BSD notices. No circuit parser/solver is linked.
 * One complete topology shares native NODE/history roots. Every trial is fresh
 * replay; rejected calls publish no state. Windows-only experimental host. */
#include "ngspice/cktdefs.h"
#include "ngspice/ngspice.h"
#include "txldefs.h"
#define TXL_BUILD
#include "producer_hash.h"
#include "txl_experiment.h"
#include <float.h>
#include <limits.h>
#include <math.h>
#include <setjmp.h>
#include <stdint.h>
#include <string.h>
#include <windows.h>
#define MAX_NODES 6
#define MAX_LINES 3
#define MAX_UNKNOWN 12
#define MAX_ENTRIES 42
#define MAX_SAMPLES 200001 /* Initial state plus two records per public 100000-step budget. */
#define ARENA_COUNT 8192
static volatile LONG active;
static int held_for_proof, fail_allocation = -1, inject_native_fatal;
static jmp_buf fatal_jump;
static int fatal_code;
static void *arena[ARENA_COUNT];
static size_t sizes[ARENA_COUNT], arena_n, live_bytes, peak_bytes,
    total_allocations;
typedef struct {
  int r, c;
  double value;
} Slot;
static Slot slots[MAX_ENTRIES];
static int slot_n, next_branch, current_nodes, current_unknowns;
static char node_names[MAX_NODES + 1][32];
IFfrontEnd *SPfrontEnd;
void controlled_exit(int status) {
  fatal_code = status ? status : 100;
  longjmp(fatal_jump, 1);
}
void *tmalloc(size_t n) {
  if ((fail_allocation >= 0 && total_allocations == (size_t)fail_allocation) ||
      arena_n == ARENA_COUNT)
    controlled_exit(201);
  void *v = calloc(1, n ? n : 1);
  if (!v)
    controlled_exit(201);
  arena[arena_n] = v;
  sizes[arena_n++] = n;
  total_allocations++;
  if (SIZE_MAX - live_bytes < n)
    controlled_exit(202);
  live_bytes += n;
  if (live_bytes > peak_bytes)
    peak_bytes = live_bytes;
  return v;
}
void txfree(const void *p) {
  if (!p)
    return;
  for (size_t k = 0; k < arena_n; k++)
    if (arena[k] == p) {
      free(arena[k]);
      arena[k] = NULL;
      live_bytes -= sizes[k];
      return;
    }
  controlled_exit(203);
}
void *trealloc(const void *p, size_t n) {
  if (!p)
    return tmalloc(n);
  for (size_t k = 0; k < arena_n; k++)
    if (arena[k] == p) {
      size_t old = sizes[k];
      void *q = tmalloc(n);
      memcpy(q, p, n < old ? n : old);
      txfree(p);
      return q;
    }
  controlled_exit(204);
  return NULL;
}
static void cleanup(void) {
  for (size_t k = 0; k < arena_n; k++)
    free(arena[k]);
  arena_n = live_bytes = 0;
}
/* Stable scalar addresses reproduce SMPmakeElt aliasing/add/assignment order;
 * this is an element store, never a sparse circuit factorization. */
double *SMPmakeElt(SMPmatrix *m, int r, int c) {
  (void)m;
  if (r < 1 || c < 1 || r > current_unknowns || c > current_unknowns)
    controlled_exit(205);
  for (int k = 0; k < slot_n; k++)
    if (slots[k].r == r && slots[k].c == c)
      return &slots[k].value;
  if (slot_n == MAX_ENTRIES)
    controlled_exit(206);
  slots[slot_n] = (Slot){r, c, 0};
  return &slots[slot_n++].value;
}
void SMPprint(SMPmatrix *m, char *s) {
  (void)m;
  (void)s;
  controlled_exit(207);
}
int CKTmkCur(CKTcircuit *c, CKTnode **out, IFuid name, char *suffix) {
  (void)c;
  (void)name;
  (void)suffix;
  if (next_branch > current_unknowns)
    controlled_exit(208);
  *out = tmalloc(sizeof(**out));
  (*out)->number = next_branch++;
  return 0;
}
int CKTdltNNum(CKTcircuit *c, int n) {
  (void)c;
  (void)n;
  return 0;
}
IFuid CKTnodName(CKTcircuit *c, int n) {
  (void)c;
  if (n < 0 || n > current_nodes)
    controlled_exit(209);
  return node_names[n];
}
#include "txlload.c"
#include "txlsetup.c"
static int clock_domain(double t) {
  double q = t * 1e12;
  return isfinite(t) && t >= 0 && isfinite(q) && q <= INT_MAX;
}
static int topology(const TxlTopology *t, TxlSizing *z) {
  if (!t || !z || t->version != TXL_EXPERIMENT_ABI || t->reserved ||
      !t->lines || !t->node_count || !t->line_count)
    return TXL_INVALID;
  if (t->node_count > MAX_NODES || t->line_count > MAX_LINES)
    return TXL_UNSUPPORTED;
  const TxlParameters *p = &t->parameters;
  if (!isfinite(p->resistance) || p->resistance <= 0 ||
      !isfinite(p->inductance) || p->inductance <= 0 ||
      !isfinite(p->capacitance) || p->capacitance <= 0 ||
      !isfinite(p->conductance) || !isfinite(p->length) || p->length <= 0 ||
      !isfinite(p->gmin) || p->gmin < 0)
    return TXL_INVALID;
  if (p->conductance != 0)
    return TXL_UNSUPPORTED;
  double rlen = p->resistance * p->length;
  if (!isfinite(rlen) || rlen <= 0 || p->inductance < 1e-12)
    return TXL_UNSUPPORTED;
  double rl = p->resistance / p->inductance,
         lc = p->inductance * p->capacitance, td = sqrt(lc) * p->length;
  if (!isfinite(rl) || rl < 5e5 || rl > 1.6e10 || !isfinite(lc) || lc <= 0 ||
      !isfinite(td) || td <= 0)
    return TXL_UNSUPPORTED;
  unsigned seen = 0;
  for (uint32_t k = 0; k < t->line_count; k++) {
    uint32_t a = t->lines[k].input_node, b = t->lines[k].output_node;
    if (!a || !b || a > t->node_count || b > t->node_count || a == b)
      return TXL_INVALID;
    seen |= 1u << a;
    seen |= 1u << b;
  }
  if (seen != ((1u << (t->node_count + 1)) - 2))
    return TXL_INVALID;
  *z = (TxlSizing){t->node_count + 2ull * t->line_count,
                   14ull * t->line_count,
                   t->node_count + 2ull * t->line_count,
                   t->node_count + 2ull * t->line_count,
                   1,
                   2,
                   2,
                   0};
  return TXL_OK;
}
__declspec(dllexport) int txl_experiment_catalog(TxlCatalog *out) {
  if (!out)
    return TXL_INVALID;
  TxlCatalog x = {
      TXL_EXPERIMENT_ABI,
      MAX_NODES,
      MAX_LINES,
      TXL_CATALOG_DC_VOLTAGE_ROW_DIVIDED_BY_RLEN |
          TXL_CATALOG_REJECTS_NATIVE_L_CLAMP | TXL_CATALOG_TYPED_ENDPOINT_ROLES,
      MAX_SAMPLES,
      ARENA_COUNT,
      1e12,
      INT_MAX,
      5e5,
      1.6e10,
      sizeof(arena) + sizeof(sizes) + sizeof(slots) + sizeof(node_names) +
          sizeof(active) + sizeof(held_for_proof) + sizeof(fail_allocation) +
          sizeof(inject_native_fatal) + sizeof(fatal_jump) +
          sizeof(fatal_code) + sizeof(arena_n) + sizeof(live_bytes) +
          sizeof(peak_bytes) + sizeof(total_allocations) + sizeof(slot_n) +
          sizeof(next_branch) + sizeof(current_nodes) +
          sizeof(current_unknowns) + sizeof(SPfrontEnd) + sizeof(node_tab) +
          sizeof(ndn_btree) + sizeof(pool_vi_txl) + sizeof(ratio) + sizeof(A) +
          sizeof(AA) + sizeof(sqtCdL) + sizeof(b1) + sizeof(b2) + sizeof(b3) +
          sizeof(b4) + sizeof(b5) + sizeof(p1) + sizeof(p2) + sizeof(p3) +
          sizeof(q1) + sizeof(q2) + sizeof(q3) + sizeof(c1) + sizeof(c2) +
          sizeof(c3) + sizeof(x1) + sizeof(x2) + sizeof(x3) + sizeof(RG) +
          sizeof(tau) + sizeof(RC) + sizeof(GL) + sizeof(a0) + sizeof(a1) +
          sizeof(a2) + sizeof(a3) + sizeof(a4) + sizeof(a5) + sizeof(ep1) +
          sizeof(ep2) + sizeof(ep3) + sizeof(eq1) + sizeof(eq2) + sizeof(eq3) +
          sizeof(ec1) + sizeof(ec2) + sizeof(ec3) + sizeof(ex1) + sizeof(ex2) +
          sizeof(ex3) + sizeof(ifImg),
      "e8285746c73a8229cf922487c8ccfcf6bea61bce",
      TXL_MODEL_HASH,
      TXL_FACADE_HASH};
  *out = x;
  return TXL_OK;
}
__declspec(dllexport) int txl_experiment_size(const TxlTopology *t,
                                              TxlSizing *out) {
  TxlSizing z;
  int rc = topology(t, &z);
  if (rc)
    return rc;
  if (!out)
    return TXL_INVALID;
  *out = z;
  return TXL_OK;
}
static int history(const TxlHistory *h, const TxlSizing *z, double trial) {
  if (!h || !h->times || !h->values || !h->count || h->time_count != h->count ||
      h->stride != z->unknown_count)
    return TXL_INVALID;
  if (h->count > MAX_SAMPLES)
    return TXL_UNSUPPORTED;
  if (h->count > UINT64_MAX / h->stride ||
      h->value_count != h->count * h->stride ||
      h->value_count > SIZE_MAX / sizeof(double))
    return TXL_INVALID;
  if (h->times[0] != 0 || !clock_domain(trial) ||
      trial <= h->times[h->count - 1])
    return TXL_INVALID;
  for (uint64_t k = 0; k < h->count; k++) {
    double q = h->times[k];
    if (!clock_domain(q) || (k && q <= h->times[k - 1]))
      return TXL_INVALID;
    for (uint64_t j = 0; j < h->stride; j++)
      if (!isfinite(h->values[k * h->stride + j]))
        return TXL_INVALID;
  }
  for (uint64_t k = 1; k <= h->count; k++) {
    double q = k < h->count ? h->times[k] : trial, dt = q - h->times[k - 1];
    if (!clock_domain(dt) || dt <= 0 || !clock_domain(q - dt))
      return TXL_INVALID;
  }
  return TXL_OK;
}
static int cmp_entry(const void *a, const void *b) {
  const TxlEntry *x = a, *y = b;
  if (x->row != y->row)
    return x->row < y->row ? -1 : 1;
  return x->column == y->column ? 0 : x->column < y->column ? -1 : 1;
}
/* Native DC's second equation/line is V1-V2-Rlen*I1=0 (volts).
 * Only that row is divided by the exact represented native Rlen product.
 * Refuse nonfinite or unqualified subnormal results, never erase a coefficient.
 * All TRAN coefficients/RHS bypass this helper unchanged. */
static int dc_divide(double value, double divisor, double *out) {
  if (!isfinite(value))
    return TXL_NUMERICAL;
  if (!isfinite(divisor) || divisor <= 0)
    return TXL_UNSUPPORTED;
  double q = value / divisor;
  if (!isfinite(q))
    return TXL_NUMERICAL;
  if (value != 0 && (q == 0 || fabs(q) < DBL_MIN))
    return TXL_UNSUPPORTED;
  *out = q;
  return TXL_OK;
}
static int run(const TxlTopology *t, const TxlHistory *h, double trial,
               const TxlBuffers *b, TxlResult *out, int dc) {
  TxlSizing z;
  int rc = topology(t, &z);
  if (rc)
    return rc;
  if (!out || !b || (!b->entries && b->entry_capacity) ||
      (!b->rhs && b->rhs_capacity) ||
      b->entry_capacity > SIZE_MAX / sizeof(TxlEntry) ||
      b->rhs_capacity > SIZE_MAX / sizeof(double))
    return TXL_INVALID;
  /* Native DC voltage row contains only +/-1 and -Rlen. Check its reciprocal
   * before entering native setup, so an unrepresentable normalized conductance
   * cannot be silently underflowed by preprocessing or a later row write. */
  if (dc) {
    double reciprocal;
    rc = dc_divide(1, t->parameters.resistance * t->parameters.length,
                   &reciprocal);
    if (rc)
      return rc;
  }
  if (!dc && (rc = history(h, &z, trial)) != TXL_OK)
    return rc;
  if (b->entry_capacity < z.coo_entry_capacity ||
      b->rhs_capacity < z.rhs_capacity)
    return TXL_CAPACITY;
  if (!b->entries || !b->rhs)
    return TXL_INVALID;
  if (InterlockedCompareExchange(&active, 1, 0) != 0)
    return TXL_BUSY;
  TxlResult result = {0};
  TxlEntry entries[MAX_ENTRIES];
  double staged_rhs[MAX_UNKNOWN];
  fatal_code = 0;
  arena_n = live_bytes = peak_bytes = total_allocations = 0;
  slot_n = 0;
  memset(slots, 0, sizeof(slots));
  node_tab = NULL;
  ndn_btree = NULL;
  pool_vi_txl = NULL;
  current_nodes = (int)t->node_count;
  current_unknowns = (int)z.unknown_count;
  next_branch = current_nodes + 1;
  for (int k = 0; k <= current_nodes; k++)
    snprintf(node_names[k], sizeof(node_names[k]), "txl_node_%d", k);
  if (setjmp(fatal_jump)) {
    rc = fatal_code == 201 ? TXL_ALLOCATION : TXL_NATIVE_FATAL;
    goto done;
  }
  TXLmodel m = {0};
  TXLinstance ins[MAX_LINES] = {{0}};
  CKTcircuit c = {0};
  CKTnode nodes[MAX_NODES] = {{0}};
  double old[MAX_UNKNOWN + 1] = {0}, rhs[MAX_UNKNOWN + 1] = {0};
  int states = 0;
  m.R = t->parameters.resistance;
  m.L = t->parameters.inductance;
  m.G = t->parameters.conductance;
  m.C = t->parameters.capacitance;
  m.length = t->parameters.length;
  m.Rgiven = m.Lgiven = m.Ggiven = m.Cgiven = m.lengthgiven = 1;
  m.gen.GENinstances = (GENinstance *)ins;
  for (uint32_t k = 0; k < t->node_count; k++) {
    nodes[k].name = node_names[k + 1];
    nodes[k].number = k + 1;
    nodes[k].next = k + 1 == t->node_count ? NULL : &nodes[k + 1];
  }
  for (uint32_t k = 0; k < t->line_count; k++) {
    ins[k].gen.GENmodPtr = (GENmodel *)&m;
    ins[k].gen.GENname = "txl_private";
    ins[k].gen.GENnextInstance =
        k + 1 == t->line_count ? NULL : (GENinstance *)&ins[k + 1];
    ins[k].TXLposNode = t->lines[k].input_node;
    ins[k].TXLnegNode = t->lines[k].output_node;
  }
  c.CKTnodes = nodes;
  c.CKTrhsOld = old;
  c.CKTrhs = rhs;
  c.CKTgmin = t->parameters.gmin;
  rc = TXLsetup(NULL, (GENmodel *)&m, &c, &states);
  if (rc) {
    rc = TXL_NATIVE_FATAL;
    goto done;
  }
  if (inject_native_fatal)
    controlled_exit(7);
  if (!dc)
    for (uint64_t j = 0; j < h->stride; j++)
      old[j + 1] = h->values[j];
  c.CKTmode = MODETRANOP | MODEINITFLOAT;
  rc = TXLload((GENmodel *)&m, &c);
  if (rc) {
    rc = TXL_NATIVE_FATAL;
    goto done;
  }
  if (!dc)
    for (uint64_t k = 1; k <= h->count; k++) {
      double q = k < h->count ? h->times[k] : trial;
      c.CKTtime = q;
      c.CKTdelta = q - h->times[k - 1];
      c.CKTmode = MODETRAN | (k == 1 ? MODEINITTRAN : MODEINITPRED);
      for (uint64_t j = 0; j < h->stride; j++)
        old[j + 1] = h->values[(k - 1) * h->stride + j];
      for (int j = 0; j < slot_n; j++)
        slots[j].value = 0;
      memset(rhs, 0, sizeof(rhs));
      rc = TXLload((GENmodel *)&m, &c);
      if (rc) {
        rc = TXL_NATIVE_FATAL;
        goto done;
      }
    }
  if (dc) {
    const double rlen = t->parameters.resistance * t->parameters.length;
    for (uint32_t line = 0; line < t->line_count; line++) {
      /* Identify actual setup-created equation, not a guessed generic row role.
       */
      const int native_voltage_row = ins[line].TXLibr2;
      for (int k = 0; k < slot_n; k++)
        if (slots[k].r == native_voltage_row) {
          double q;
          rc = dc_divide(slots[k].value, rlen, &q);
          if (rc)
            goto done;
          slots[k].value = q;
        }
      double q;
      rc = dc_divide(rhs[native_voltage_row], rlen, &q);
      if (rc)
        goto done;
      rhs[native_voltage_row] = q;
    }
  }
  for (int k = 0; k < slot_n; k++) {
    if (!isfinite(slots[k].value)) {
      rc = TXL_NUMERICAL;
      goto done;
    }
    entries[k] = (TxlEntry){slots[k].r - 1, slots[k].c - 1, slots[k].value};
  }
  for (uint64_t k = 0; k < z.unknown_count; k++) {
    staged_rhs[k] = rhs[k + 1];
    if (!isfinite(staged_rhs[k])) {
      rc = TXL_NUMERICAL;
      goto done;
    }
  }
  qsort(entries, slot_n, sizeof(*entries), cmp_entry);
  result.entry_count = slot_n;
  result.unknown_count = z.unknown_count;
  result.retained_bytes = 0;
  result.peak_requested_bytes = peak_bytes;
  result.allocations = total_allocations;
  result.abi_version = TXL_EXPERIMENT_ABI;
  if (!dc) {
    result.trial_tick = (int)(trial * 1e12);
    result.previous_tick = (int)((trial - c.CKTdelta) * 1e12);
    result.accepted_previous_tick = (int)(h->times[h->count - 1] * 1e12);
    result.delta_tick = (int)(c.CKTdelta * 1e12);
    result.flags |= TXL_RESULT_CLOCKS_SET;
  }
  if (c.CKTmaxStep != 0) {
    if (!isfinite(c.CKTmaxStep) || c.CKTmaxStep <= 0) {
      rc = TXL_NUMERICAL;
      goto done;
    }
    result.native_max_step = c.CKTmaxStep;
    result.flags |= TXL_RESULT_MAX_STEP_SET;
  }
  rc = TXL_OK;
done:
  node_tab = NULL;
  ndn_btree = NULL;
  pool_vi_txl = NULL;
  cleanup();
  InterlockedExchange(&active, 0);
  if (rc == TXL_OK) {
    memcpy(b->entries, entries, result.entry_count * sizeof(*entries));
    memcpy(b->rhs, staged_rhs, result.unknown_count * sizeof(*staged_rhs));
    *out = result;
  }
  return rc;
}
__declspec(dllexport) int txl_experiment_evaluate(const TxlTopology *t,
                                                  const TxlHistory *h, double q,
                                                  const TxlBuffers *b,
                                                  TxlResult *out) {
  return run(t, h, q, b, out, 0);
}
__declspec(dllexport) int
txl_experiment_dc(const TxlTopology *t, const TxlBuffers *b, TxlResult *out) {
  return run(t, NULL, 0, b, out, 1);
}
#ifdef TXL_ENABLE_PROOF_HOOKS
__declspec(dllexport) int txl_experiment_test_fault(int index) {
  if (index < -1)
    return TXL_INVALID;
  if (InterlockedCompareExchange(&active, 1, 0))
    return TXL_BUSY;
  fail_allocation = index;
  InterlockedExchange(&active, 0);
  return TXL_OK;
}
__declspec(dllexport) int txl_experiment_test_hold(int hold) {
  if (hold) {
    if (InterlockedCompareExchange(&active, 1, 0))
      return TXL_BUSY;
    held_for_proof = 1;
    return TXL_OK;
  }
  if (!held_for_proof)
    return TXL_INVALID;
  held_for_proof = 0;
  InterlockedExchange(&active, 0);
  return TXL_OK;
}

__declspec(dllexport) int txl_experiment_test_fatal(int enabled) {
  if (enabled != 0 && enabled != 1)
    return TXL_INVALID;
  if (InterlockedCompareExchange(&active, 1, 0))
    return TXL_BUSY;
  inject_native_fatal = enabled;
  InterlockedExchange(&active, 0);
  return TXL_OK;
}
__declspec(dllexport) int
txl_experiment_test_divide(double value, double divisor, double *out) {
  if (!out)
    return TXL_INVALID;
  double q;
  int rc = dc_divide(value, divisor, &q);
  if (!rc)
    *out = q;
  return rc;
}
#endif
__declspec(dllexport) int txl_experiment_get_info(TxlCatalog *out) {
  return txl_experiment_catalog(out);
}

__declspec(dllexport) uint32_t txl_experiment_abi_version(void) {
  return TXL_EXPERIMENT_ABI;
}

/* Topology-only role catalog; no native setup/history mutation and atomic
 * publication after both capacity contracts validate. */
__declspec(dllexport) int txl_experiment_roles(const TxlTopology *t,
                                               const TxlRoleBuffers *b) {
  TxlSizing z;
  int rc = topology(t, &z);
  if (rc)
    return rc;
  if (!b || (!b->rows && b->row_capacity) ||
      (!b->columns && b->column_capacity) ||
      b->row_capacity > SIZE_MAX / sizeof(TxlRole) ||
      b->column_capacity > SIZE_MAX / sizeof(TxlRole))
    return TXL_INVALID;
  if (b->row_capacity < z.unknown_count || b->column_capacity < z.unknown_count)
    return TXL_CAPACITY;
  if (!b->rows || !b->columns)
    return TXL_INVALID;
  TxlRole rows[MAX_UNKNOWN], columns[MAX_UNKNOWN];
  for (uint32_t k = 0; k < t->node_count; k++) {
    rows[k] = (TxlRole){k + 1, TXL_ROW_NODE_KCL, 2, UINT32_MAX, 0};
    columns[k] = (TxlRole){k + 1, TXL_COLUMN_NODE_VOLTAGE, 1, UINT32_MAX, 0};
  }
  for (uint32_t k = 0; k < t->line_count; k++)
    for (uint32_t port = 1; port <= 2; port++) {
      uint32_t j = t->node_count + 2 * k + port - 1;
      rows[j] = (TxlRole){j + 1, TXL_ROW_CONSTITUTIVE_ENDPOINT, 2, k, port};
      columns[j] = (TxlRole){j + 1, TXL_COLUMN_PORT_CURRENT, 2, k, port};
    }
  memcpy(b->rows, rows, z.unknown_count * sizeof(*rows));
  memcpy(b->columns, columns, z.unknown_count * sizeof(*columns));
  return TXL_OK;
}