/* Actual same-DLL qualification of private API; no device equations copied. */
#include "txl_experiment.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>
typedef struct {
  double t, x[4];
} Sample;
typedef struct {
  double t, x[10];
} SharedSample;
#include "shared-history.h"
#include "terminated-history.h"
typedef int (*Evaluate)(const TxlTopology *, const TxlHistory *, double,
                        const TxlBuffers *, TxlResult *);
static Evaluate eval;
static int (*dc)(const TxlTopology *, const TxlBuffers *, TxlResult *),
    (*size_api)(const TxlTopology *, TxlSizing *), (*info)(TxlCatalog *),
    (*fault)(int), (*hold)(int), (*fatal_hook)(int);
static int checks;
#define CHECK(c)                                                               \
  do {                                                                         \
    checks++;                                                                  \
    if (!(c)) {                                                                \
      fprintf(stderr, "check%d line%d\n", checks, __LINE__);                   \
      return 1;                                                                \
    }                                                                          \
  } while (0)
static double times[1024], values[12288];
static TxlParameters original(void) {
  TxlParameters p = {12.45, 8.972e-9, 0, .468e-12, 16, 1e-12};
  return p;
}
static TxlHistory pack(int shared, int n) {
  int stride = shared ? 10 : 4;
  for (int k = 0; k < n; k++) {
    times[k] = shared ? shared_h[k].t : terminated_h[k].t;
    for (int j = 0; j < stride; j++)
      values[k * stride + j] = shared ? shared_h[k].x[j] : terminated_h[k].x[j];
  }
  return (TxlHistory){n, stride, n, (uint64_t)n * stride, times, values};
}
static void dense(const TxlEntry *e, const TxlResult *r, double a[12][12]) {
  memset(a, 0, 12 * 12 * sizeof(double));
  for (uint64_t k = 0; k < r->entry_count; k++)
    a[e[k].row][e[k].column] = e[k].value;
}
static DWORD WINAPI busy_worker(void *arg) {
  int *result = arg;
  TxlLine line = {1, 2};
  TxlTopology t = {TXL_EXPERIMENT_ABI, 2, 1, 0, {0}, &line};
  t.parameters = original();
  TxlEntry e[42];
  double b[12];
  TxlBuffers buffers = {42, 12, e, b};
  TxlResult r;
  TxlHistory h = pack(0, 1);
  *result = eval(&t, &h, 1e-12, &buffers, &r);
  return 0;
}
int main(int argc, char **argv) {
  if (argc != 2)
    return 2;
  HMODULE module = LoadLibraryA(argv[1]);
  CHECK(module != NULL);
#define LOAD(v, n)                                                             \
  do {                                                                         \
    FARPROC address = GetProcAddress(module, n);                               \
    CHECK(address != NULL);                                                    \
    _Static_assert(sizeof(address) == sizeof(v),                               \
                   "Windows function pointer width");                          \
    memcpy(&(v), &address, sizeof(v));                                         \
  } while (0)
  LOAD(eval, "txl_experiment_evaluate");
  LOAD(dc, "txl_experiment_dc");
  LOAD(size_api, "txl_experiment_size");
  LOAD(info, "txl_experiment_get_info");
  LOAD(fault, "txl_experiment_test_fault");
  LOAD(hold, "txl_experiment_test_hold");
  LOAD(fatal_hook, "txl_experiment_test_fatal");
  uint32_t (*abi_version)(void);
  LOAD(abi_version, "txl_experiment_abi_version");
  CHECK(abi_version() == TXL_EXPERIMENT_ABI);
  TxlCatalog catalog;
  CHECK(info(&catalog) == TXL_OK);
  CHECK(catalog.version == TXL_EXPERIMENT_ABI);
  CHECK(strlen(catalog.source_pin) == 40 &&
        strlen(catalog.model_sources_sha256) == 64 &&
        strlen(catalog.facade_sha256) == 64);
  CHECK(catalog.maximum_nodes == 6 && catalog.maximum_lines == 3);
  TxlLine lines[3] = {{1, 2}, {2, 3}, {3, 4}};
  TxlTopology t = {TXL_EXPERIMENT_ABI, 2, 1, 0, {0}, lines};
  t.parameters = original();
  TxlSizing z;
  CHECK(size_api(&t, &z) == 0);
  CHECK(z.unknown_count == 4 && z.coo_entry_capacity == 14 &&
        z.node_column_unit == 1 && z.branch_column_unit == 2 &&
        z.row_unit == 2);
  TxlEntry entries[42], saved_entries[42];
  double rhs[12], saved_rhs[12];
  TxlResult result, saved;
  TxlBuffers buffers = {42, 12, entries, rhs};
  /* Independent DC branch equations, original and changed validated parameters.
   * Current entering first port is (V1-V2)/(R*length); opposite port balances.
   */
  CHECK(dc(&t, &buffers, &result) == 0);
  double dcstate[4] = {1, 0,
                       1 / (t.parameters.resistance * t.parameters.length),
                       -1 / (t.parameters.resistance * t.parameters.length)};
  for (int row = 2; row < 4; row++) {
    double residual = -rhs[row];
    for (uint64_t q = 0; q < result.entry_count; q++)
      if (entries[q].row == (uint32_t)row)
        residual += entries[q].value * dcstate[entries[q].column];
    CHECK(fabs(residual) < 1e-14);
  }
  TxlTopology changed = t;
  changed.parameters.resistance = 20;
  changed.parameters.length = 8;
  changed.parameters.inductance *= .5;
  changed.parameters.capacitance *= 2;
  CHECK(dc(&changed, &buffers, &result) == 0);
  dcstate[2] = 1 / (20. * 8);
  dcstate[3] = -dcstate[2];
  for (int row = 2; row < 4; row++) {
    double residual = -rhs[row];
    for (uint64_t q = 0; q < result.entry_count; q++)
      if (entries[q].row == (uint32_t)row)
        residual += entries[q].value * dcstate[entries[q].column];
    CHECK(fabs(residual) < 1e-14);
  }
  TxlHistory initial = pack(0, 1);
  CHECK(eval(&changed, &initial, 1e-12, &buffers, &result) == 0);
  /* Oversized raw candidate is observational only: native sets its own cap.
   * Future controller must respect explicit flag; facade never rewrites time.
   */
  CHECK(eval(&t, &initial, 1.1e-9, &buffers, &result) == 0);
  CHECK((result.flags & TXL_RESULT_MAX_STEP_SET) != 0 &&
        isfinite(result.native_max_step) && result.native_max_step > 0);
  CHECK(info(NULL) == TXL_INVALID);
  CHECK(size_api(&t, NULL) == TXL_INVALID);
  double maximum = 0;
  int observations = 0;
  for (int k = 1; k < 226; k++) {
    TxlHistory h = pack(0, k);
    CHECK(eval(&t, &h, terminated_h[k].t, &buffers, &result) == 0);
    CHECK(result.unknown_count == 4 && result.flags & 2);
    for (uint64_t q = 0; q < result.entry_count; q++) {
      CHECK(entries[q].row < 4 && entries[q].column < 4);
      if (q)
        CHECK(entries[q - 1].row < entries[q].row ||
              (entries[q - 1].row == entries[q].row &&
               entries[q - 1].column < entries[q].column));
    }
    for (int r = 2; r < 4; r++) {
      double residual = -rhs[r], scale = fabs(rhs[r]);
      for (uint64_t q = 0; q < result.entry_count; q++)
        if (entries[q].row == (uint32_t)r) {
          double term = entries[q].value * terminated_h[k].x[entries[q].column];
          residual += term;
          scale += fabs(term);
        }
      CHECK(isfinite(residual) && fabs(residual) <= 1e-9 + 1e-4 * scale);
      maximum = fmax(maximum, fabs(residual));
      observations++;
    }
  }
  /* Missing nonzero off-diagonal or reversed sign must be observable, not just
   * accepted because all source ports are clamped. */
  int missing_caught = 0, sign_caught = 0;
  for (uint64_t q = 0; q < result.entry_count; q++)
    if (entries[q].row >= 2 && entries[q].row != entries[q].column) {
      double term = entries[q].value * terminated_h[225].x[entries[q].column];
      if (fabs(term) > 1e-6) {
        missing_caught = fabs(term) > 1e-9 + 1e-4 * fabs(term);
        sign_caught = fabs(2 * term) > 1e-9 + 1e-4 * fabs(2 * term);
        break;
      }
    }
  CHECK(missing_caught && sign_caught);
  /* Entire shared graph, two branch rows/line, same observed native history. */
  t.node_count = 4;
  t.line_count = 3;
  double sharedmax = 0;
  for (int k = 1; k < 16; k++) {
    TxlHistory h = pack(1, k);
    CHECK(eval(&t, &h, shared_h[k].t, &buffers, &result) == 0);
    for (int r = 4; r < 10; r++) {
      double residual = -rhs[r];
      for (uint64_t q = 0; q < result.entry_count; q++)
        if (entries[q].row == (uint32_t)r)
          residual += entries[q].value * shared_h[k].x[entries[q].column];
      CHECK(fabs(residual) <= 1e-10);
      sharedmax = fmax(sharedmax, fabs(residual));
      observations++;
    }
  }
  double base[12][12], base_rhs[12];
  dense(entries, &result, base);
  memcpy(base_rhs, rhs, sizeof(base_rhs));
  /* Permute both compact node labels and line declaration order, independently
   * map columns/rows/history; not a same-output-only symmetry assertion. */
  int node_map[4] = {2, 0, 3, 1}, line_order[3] = {2, 0, 1}, map[10];
  TxlLine permuted[3];
  for (int j = 0; j < 4; j++)
    map[j] = node_map[j];
  for (int k = 0; k < 3; k++) {
    int old = line_order[k];
    permuted[k] = (TxlLine){node_map[lines[old].input_node - 1] + 1,
                            node_map[lines[old].output_node - 1] + 1};
    map[4 + 2 * old] = 4 + 2 * k;
    map[5 + 2 * old] = 5 + 2 * k;
  }
  TxlHistory hp = pack(1, 15);
  double temp[12288];
  memcpy(temp, values, 150 * sizeof(double));
  for (int k = 0; k < 15; k++)
    for (int j = 0; j < 10; j++)
      values[k * 10 + map[j]] = temp[k * 10 + j];
  t.lines = permuted;
  CHECK(eval(&t, &hp, shared_h[15].t, &buffers, &result) == 0);
  double perm[12][12];
  dense(entries, &result, perm);
  for (int r = 0; r < 10; r++) {
    CHECK(rhs[map[r]] == base_rhs[r]);
    for (int c = 0; c < 10; c++)
      CHECK(perm[map[r]][map[c]] == base[r][c]);
  }
  t.lines = lines;
  /* Interleave different validated parameter contexts then restore original. */
  t.parameters.resistance = 20;
  hp = pack(1, 15);
  CHECK(eval(&t, &hp, shared_h[15].t, &buffers, &result) == 0);
  t.parameters = original();
  CHECK(eval(&t, &hp, shared_h[15].t, &buffers, &result) == 0);
  dense(entries, &result, perm);
  CHECK(memcmp(base, perm, sizeof(base)) == 0);
  /* Every negative preserves all caller output bytes, including result
   * metadata. */
  memset(entries, 0x5a, sizeof(entries));
  memset(rhs, 0xa5, sizeof(rhs));
  memset(&result, 0x77, sizeof(result));
  memcpy(saved_entries, entries, sizeof(entries));
  memcpy(saved_rhs, rhs, sizeof(rhs));
  saved = result;
#define UNCHANGED()                                                            \
  CHECK(memcmp(entries, saved_entries, sizeof(entries)) == 0 &&                \
        memcmp(rhs, saved_rhs, sizeof(rhs)) == 0 &&                            \
        memcmp(&result, &saved, sizeof(result)) == 0)
  CHECK(fault(1) == 0);
  CHECK(eval(&t, &hp, shared_h[15].t, &buffers, &result) == TXL_ALLOCATION);
  UNCHANGED();
  CHECK(fault(-1) == 0);
  CHECK(fatal_hook(1) == 0);
  CHECK(eval(&t, &hp, shared_h[15].t, &buffers, &result) == TXL_NATIVE_FATAL);
  UNCHANGED();
  CHECK(fatal_hook(0) == 0);
  CHECK(hold(1) == 0);
  int busy_result = -1;
  HANDLE worker = CreateThread(NULL, 0, busy_worker, &busy_result, 0, NULL);
  CHECK(worker != NULL);
  CHECK(WaitForSingleObject(worker, 5000) == WAIT_OBJECT_0);
  CloseHandle(worker);
  CHECK(busy_result == TXL_BUSY);
  CHECK(hold(0) == 0);
  UNCHANGED();
  hp = pack(1, 15);
  TxlBuffers undersized = buffers;
  undersized.entry_capacity = 1;
  CHECK(eval(&t, &hp, shared_h[15].t, &undersized, &result) == TXL_CAPACITY);
  UNCHANGED();
  undersized = buffers;
  undersized.entry_capacity = UINT64_MAX;
  CHECK(eval(&t, &hp, shared_h[15].t, &undersized, &result) == TXL_INVALID);
  UNCHANGED();
  undersized = buffers;
  undersized.rhs = NULL;
  CHECK(eval(&t, &hp, shared_h[15].t, &undersized, &result) == TXL_INVALID);
  UNCHANGED();
  TxlTopology bad = t;
  bad.reserved = 1;
  CHECK(eval(&bad, &hp, shared_h[15].t, &buffers, &result) == TXL_INVALID);
  UNCHANGED();
  bad = t;
  bad.parameters.capacitance = NAN;
  CHECK(eval(&bad, &hp, shared_h[15].t, &buffers, &result) == TXL_INVALID);
  UNCHANGED();
  bad = t;
  bad.parameters.conductance = 1;
  CHECK(eval(&bad, &hp, shared_h[15].t, &buffers, &result) == TXL_UNSUPPORTED);
  UNCHANGED();
  bad = t;
  bad.node_count = UINT32_MAX;
  CHECK(eval(&bad, &hp, shared_h[15].t, &buffers, &result) == TXL_UNSUPPORTED);
  UNCHANGED();
  TxlHistory bh = hp;
  bh.value_count--;
  CHECK(eval(&t, &bh, shared_h[15].t, &buffers, &result) == TXL_INVALID);
  UNCHANGED();
  bh = hp;
  bh.count = UINT64_MAX;
  bh.time_count = UINT64_MAX;
  CHECK(eval(&t, &bh, shared_h[15].t, &buffers, &result) == TXL_UNSUPPORTED);
  UNCHANGED();
  CHECK(eval(NULL, &hp, 1, &buffers, &result) == TXL_INVALID);
  UNCHANGED();
  CHECK(eval(&t, NULL, 1, &buffers, &result) == TXL_INVALID);
  UNCHANGED();
  CHECK(eval(&t, &hp, INFINITY, &buffers, &result) == TXL_INVALID);
  UNCHANGED();
  CHECK(eval(&t, &hp, -1, &buffers, &result) == TXL_INVALID);
  UNCHANGED();
  CHECK(eval(&t, &hp, (double)INT32_MAX / 1e12 + 1, &buffers, &result) ==
        TXL_INVALID);
  UNCHANGED();
  bad = t;
  bad.parameters.gmin = -1;
  CHECK(eval(&bad, &hp, shared_h[15].t, &buffers, &result) == TXL_INVALID);
  UNCHANGED();
  bad = t;
  bad.parameters.resistance = 0;
  CHECK(eval(&bad, &hp, shared_h[15].t, &buffers, &result) == TXL_INVALID);
  UNCHANGED();
  bad = t;
  bad.parameters.inductance = 1e-30;
  CHECK(eval(&bad, &hp, shared_h[15].t, &buffers, &result) == TXL_UNSUPPORTED);
  UNCHANGED();
  bad = t;
  bad.version = 0;
  CHECK(eval(&bad, &hp, shared_h[15].t, &buffers, &result) == TXL_INVALID);
  UNCHANGED();
  CHECK(fault(-2) == TXL_INVALID);
  CHECK(fatal_hook(2) == TXL_INVALID);
  bh = hp;
  bh.times = NULL;
  CHECK(eval(&t, &bh, shared_h[15].t, &buffers, &result) == TXL_INVALID);
  UNCHANGED();
  bh = hp;
  bh.stride = 0;
  CHECK(eval(&t, &bh, shared_h[15].t, &buffers, &result) == TXL_INVALID);
  UNCHANGED();
  bh = hp;
  bh.time_count--;
  CHECK(eval(&t, &bh, shared_h[15].t, &buffers, &result) == TXL_INVALID);
  UNCHANGED();
  double old_value = values[3];
  values[3] = NAN;
  CHECK(eval(&t, &hp, shared_h[15].t, &buffers, &result) == TXL_INVALID);
  UNCHANGED();
  values[3] = old_value;
  double old_time = times[3];
  times[3] = times[2];
  CHECK(eval(&t, &hp, shared_h[15].t, &buffers, &result) == TXL_INVALID);
  UNCHANGED();
  times[3] = old_time;
  CHECK(eval(&t, &hp, nextafter((double)INT32_MAX / 1e12, INFINITY), &buffers,
             &result) == TXL_INVALID);
  UNCHANGED();
  for (int field = 0; field < 4; field++) {
    bad = t;
    if (field == 0)
      bad.parameters.inductance = 0;
    if (field == 1)
      bad.parameters.capacitance = -1;
    if (field == 2)
      bad.parameters.length = INFINITY;
    if (field == 3)
      bad.parameters.gmin = NAN;
    CHECK(eval(&bad, &hp, shared_h[15].t, &buffers, &result) == TXL_INVALID);
    UNCHANGED();
  }
  CHECK(dc(&t, &buffers, &result) == 0);
  CHECK(result.flags == 0);
  CHECK(result.retained_bytes == 0 && result.peak_requested_bytes > 0);
  CHECK(eval(&t, &hp, shared_h[15].t, &buffers, &result) == 0);
  /* Declared resource ceiling, six nodes/three disjoint lines, zero physical
   * history. This challenges pool recycling/arena teardown beyond delay. */
  TxlLine largest[3] = {{1, 2}, {3, 4}, {5, 6}};
  TxlTopology resource = t;
  resource.node_count = 6;
  resource.lines = largest;
  for (int k = 0; k < 1024; k++) {
    times[k] = k * 1e-10;
    for (int j = 0; j < 12; j++)
      values[k * 12 + j] = 0;
  }
  TxlHistory limit = {1024, 12, 1024, 12288, times, values};
  CHECK(eval(&resource, &limit, 1024e-10, &buffers, &result) == TXL_OK);
  CHECK(result.unknown_count == 12 && result.entry_count <= 42 &&
        result.retained_bytes == 0);
  printf("resource_ceiling samples=1024 nodes=6 lines=3 allocations=%llu "
         "peak=%llu\n",
         (unsigned long long)result.allocations,
         (unsigned long long)result.peak_requested_bytes);
  printf("checks=%d native_constitutive_observations=%d terminated_max_A=%.17g "
         "shared_max_A=%.17g allocations=%llu peak_bytes=%llu\n",
         checks, observations, maximum, sharedmax,
         (unsigned long long)result.allocations,
         (unsigned long long)result.peak_requested_bytes);
  printf("Known native Padé zero-current5V drift and serialized-time "
         "sensitivity remain; no production qualification.\n");
  FreeLibrary(module);
  return 0;
}
