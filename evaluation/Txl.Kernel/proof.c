/* Actual same-DLL qualification of private API; no device equations copied. */
#include "txl_experiment.h"
#include <float.h>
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
#define PROOF_HISTORY_LIMIT 200001u
static double times[PROOF_HISTORY_LIMIT + 1], values[12 * (PROOF_HISTORY_LIMIT + 1)];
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
  if (argc != 4)
    return 2;
  HMODULE module = LoadLibraryA(argv[2]);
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
  HMODULE hook_module = module, production_module = LoadLibraryA(argv[1]),
          baseline_module = LoadLibraryA(argv[3]);
  CHECK(production_module && baseline_module);
  Evaluate production_eval, baseline_eval;
  int (*baseline_dc)(const TxlTopology *, const TxlBuffers *, TxlResult *),
      (*production_dc)(const TxlTopology *, const TxlBuffers *, TxlResult *);
  uint32_t (*baseline_abi)(void);
  module = production_module;
  LOAD(production_eval, "txl_experiment_evaluate");
  LOAD(production_dc, "txl_experiment_dc");
  CHECK(GetProcAddress(module, "txl_experiment_test_fault") == NULL);
  CHECK(GetProcAddress(module, "txl_experiment_test_hold") == NULL);
  CHECK(GetProcAddress(module, "txl_experiment_test_fatal") == NULL);
  CHECK(GetProcAddress(module, "txl_experiment_test_divide") == NULL);
  module = baseline_module;
  LOAD(baseline_eval, "txl_experiment_evaluate");
  LOAD(baseline_dc, "txl_experiment_dc");
  LOAD(baseline_abi, "txl_experiment_abi_version");
  CHECK(baseline_abi() == 0x00010000u);
  module = hook_module;
  int (*test_divide)(double, double, double *);
  LOAD(test_divide, "txl_experiment_test_divide");
  TxlCatalog catalog;
  CHECK(info(&catalog) == TXL_OK);
  CHECK(catalog.version == TXL_EXPERIMENT_ABI);
  CHECK(catalog.flags & TXL_CATALOG_DC_VOLTAGE_ROW_DIVIDED_BY_RLEN);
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
  int (*roles)(const TxlTopology *, const TxlRoleBuffers *);
  LOAD(roles, "txl_experiment_roles");
  TxlRole row_roles[12], column_roles[12], saved_roles[12];
  TxlRoleBuffers role_buffers = {12, 12, row_roles, column_roles};
  CHECK(roles(&t, &role_buffers) == TXL_OK);
  CHECK(row_roles[0].kind == TXL_ROW_NODE_KCL && row_roles[0].unit == 2 &&
        column_roles[0].unit == 1);
  CHECK(row_roles[3].kind == TXL_ROW_CONSTITUTIVE_ENDPOINT &&
        row_roles[3].native_id == 4 && row_roles[3].line == 0 &&
        row_roles[3].port == 2 &&
        column_roles[3].kind == TXL_COLUMN_PORT_CURRENT);
  memset(row_roles, 0x5a, sizeof(row_roles));
  memcpy(saved_roles, row_roles, sizeof(row_roles));
  TxlRoleBuffers bad_role = role_buffers;
  bad_role.column_capacity = 1;
  CHECK(roles(&t, &bad_role) == TXL_CAPACITY);
  CHECK(memcmp(row_roles, saved_roles, sizeof(row_roles)) == 0);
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
  /* Raw baseline has native voltage row; both current modules must return only
   * that row divided by the exact native Rlen product. Wide scales are domain
   * tests, not claims of physical validity over all finite parameters. */
  for (int variant = 0; variant < 3; variant++) {
    double scale = variant == 0 ? .001 : variant == 1 ? 1 : 1e80;
    TxlTopology scaled = t;
    scaled.parameters = original();
    scaled.parameters.resistance *= scale;
    scaled.parameters.inductance *= scale;
    scaled.parameters.capacitance /= scale;
    TxlTopology raw_topology = scaled;
    raw_topology.version = 0x00010000u;
    TxlEntry raw_entries[42], production_entries[42];
    double raw_rhs[12], production_rhs[12];
    TxlResult raw_result, production_result;
    TxlBuffers raw_buffers = {42, 12, raw_entries, raw_rhs},
               production_buffers = {42, 12, production_entries,
                                     production_rhs};
    CHECK(baseline_dc(&raw_topology, &raw_buffers, &raw_result) == TXL_OK);
    CHECK(dc(&scaled, &buffers, &result) == TXL_OK);
    CHECK(production_dc(&scaled, &production_buffers, &production_result) ==
          TXL_OK);
    double rlen = scaled.parameters.resistance * scaled.parameters.length;
    CHECK(raw_result.entry_count == result.entry_count &&
          production_result.entry_count == result.entry_count);
    for (uint64_t j = 0; j < result.entry_count; j++) {
      CHECK(entries[j].row == raw_entries[j].row &&
            entries[j].column == raw_entries[j].column);
      double expected = raw_entries[j].row == 3 ? raw_entries[j].value / rlen
                                                : raw_entries[j].value;
      CHECK(entries[j].value == expected);
      CHECK(memcmp(&entries[j], &production_entries[j], sizeof(entries[j])) ==
            0);
    }
    for (int row = 0; row < 4; row++) {
      double expected = row == 3 ? raw_rhs[row] / rlen : raw_rhs[row];
      CHECK(rhs[row] == expected && rhs[row] == production_rhs[row]);
    }
    double state[4] = {2, .3, 1.7 / rlen, -1.7 / rlen};
    for (int row = 0; row < 4; row++) {
      double residual = -rhs[row], magnitude = fabs(rhs[row]);
      for (uint64_t j = 0; j < result.entry_count; j++)
        if (entries[j].row == (uint32_t)row) {
          double term = entries[j].value * state[entries[j].column];
          residual += term;
          magnitude += fabs(term);
        }
      if (row < 2) {
        double external = -state[row + 2] -
                          .1 * scaled.parameters.gmin * (state[0] + state[1]);
        residual += external;
        magnitude += fabs(external);
      }
      CHECK(isfinite(residual) &&
            fabs(residual) <= 8 * DBL_EPSILON * magnitude + DBL_MIN);
    }
    printf("DCnormalized scale=%.17g Rlen=%.17g\n", scale, rlen);
  }
  double normalized = 123;
  CHECK(test_divide(DBL_MIN, 2, &normalized) == TXL_UNSUPPORTED &&
        normalized == 123);
  CHECK(test_divide(DBL_MIN, DBL_MAX, &normalized) == TXL_UNSUPPORTED &&
        normalized == 123);
  CHECK(test_divide(DBL_MAX, DBL_MIN, &normalized) == TXL_NUMERICAL &&
        normalized == 123);
  CHECK(test_divide(1, 0, &normalized) == TXL_UNSUPPORTED && normalized == 123);
  CHECK(test_divide(1, INFINITY, &normalized) == TXL_UNSUPPORTED &&
        normalized == 123);
  CHECK(test_divide(0, 1, &normalized) == TXL_OK && normalized == 0);
  double maximum = 0;
  int observations = 0;
  for (int k = 1; k < 226; k++) {
    TxlHistory h = pack(0, k);
    CHECK(eval(&t, &h, terminated_h[k].t, &buffers, &result) == 0);
    CHECK(result.unknown_count == 4 && result.flags & 2);
    TxlEntry compare_entries[42];
    double compare_rhs[12];
    TxlResult compare_result;
    TxlBuffers compare_buffers = {42, 12, compare_entries, compare_rhs};
    CHECK(production_eval(&t, &h, terminated_h[k].t, &compare_buffers,
                          &compare_result) == TXL_OK);
    CHECK(compare_result.entry_count == result.entry_count);
    CHECK(memcmp(entries, compare_entries,
                 result.entry_count * sizeof(*entries)) == 0 &&
          memcmp(rhs, compare_rhs, 4 * sizeof(double)) == 0);
    TxlTopology raw_top = t;
    raw_top.version = 0x00010000u;
    CHECK(baseline_eval(&raw_top, &h, terminated_h[k].t, &compare_buffers,
                        &compare_result) == TXL_OK);
    CHECK(compare_result.entry_count == result.entry_count);
    CHECK(memcmp(entries, compare_entries,
                 result.entry_count * sizeof(*entries)) == 0 &&
          memcmp(rhs, compare_rhs, 4 * sizeof(double)) == 0);
    CHECK(result.trial_tick == compare_result.trial_tick &&
          result.previous_tick == compare_result.previous_tick &&
          result.delta_tick == compare_result.delta_tick &&
          result.native_max_step == compare_result.native_max_step);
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
    TxlEntry shared_compare[42];
    double shared_rhs[12];
    TxlResult shared_result;
    TxlBuffers shared_buffers = {42, 12, shared_compare, shared_rhs};
    CHECK(production_eval(&t, &h, shared_h[k].t, &shared_buffers,
                          &shared_result) == TXL_OK);
    CHECK(shared_result.entry_count == result.entry_count);
    CHECK(memcmp(entries, shared_compare,
                 result.entry_count * sizeof(*entries)) == 0 &&
          memcmp(rhs, shared_rhs, 10 * sizeof(double)) == 0);
    TxlTopology shared_old = t;
    shared_old.version = 0x00010000u;
    CHECK(baseline_eval(&shared_old, &h, shared_h[k].t, &shared_buffers,
                        &shared_result) == TXL_OK);
    CHECK(shared_result.entry_count == result.entry_count);
    CHECK(memcmp(entries, shared_compare,
                 result.entry_count * sizeof(*entries)) == 0 &&
          memcmp(rhs, shared_rhs, 10 * sizeof(double)) == 0);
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
  bad = t;
  bad.parameters.resistance = 1e200;
  bad.parameters.inductance = 1e191;
  bad.parameters.capacitance = 1e-212;
  bad.parameters.length = 1e200;
  CHECK(eval(&bad, &hp, shared_h[15].t, &buffers, &result) == TXL_UNSUPPORTED);
  UNCHANGED();
  bad = t;
  bad.parameters.resistance = 1e-200;
  bad.parameters.length = 1e-200;
  CHECK(eval(&bad, &hp, shared_h[15].t, &buffers, &result) == TXL_UNSUPPORTED);
  UNCHANGED();
  bad = t;
  bad.parameters.inductance = 1e-13;
  bad.parameters.resistance = 1e-4;
  CHECK(eval(&bad, &hp, shared_h[15].t, &buffers, &result) == TXL_UNSUPPORTED);
  UNCHANGED();
  bad = t;
  bad.parameters.resistance = 1e308;
  bad.parameters.inductance = 7.206425702811245e298;
  bad.parameters.capacitance = 4.68e-320;
  bad.parameters.length = 1;
  CHECK(dc(&bad, &buffers, &result) == TXL_UNSUPPORTED);
  UNCHANGED();
  bad = t;
  bad.parameters.length = 1e-310;
  CHECK(dc(&bad, &buffers, &result) == TXL_NUMERICAL);
  UNCHANGED();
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
  for (uint32_t k = 0; k < PROOF_HISTORY_LIMIT; k++) {
    times[k] = k * 1e-10;
    for (int j = 0; j < 12; j++)
      values[k * 12 + j] = 0;
  }
  TxlHistory limit = {PROOF_HISTORY_LIMIT, 12, PROOF_HISTORY_LIMIT, 12ull * PROOF_HISTORY_LIMIT, times, values};
  CHECK(eval(&resource, &limit, PROOF_HISTORY_LIMIT * 1e-10, &buffers, &result) == TXL_OK);
  CHECK(result.unknown_count == 12 && result.entry_count <= 42 &&
        result.retained_bytes == 0);
  /* One-over-capacity is otherwise a valid accessible zero history. Refusal
   * must publish no outputs, then a small unrelated context must still work. */
  TxlEntry capacity_entries[42]; double capacity_rhs[12]; TxlResult capacity_result=result;
  memcpy(capacity_entries,entries,sizeof(entries));memcpy(capacity_rhs,rhs,sizeof(rhs));
  CHECK(catalog.maximum_samples==PROOF_HISTORY_LIMIT);
  CHECK(production_eval(&resource,&limit,PROOF_HISTORY_LIMIT*1e-10,&buffers,&result)==TXL_OK);
  CHECK(result.entry_count==capacity_result.entry_count&&memcmp(entries,capacity_entries,result.entry_count*sizeof(TxlEntry))==0&&memcmp(rhs,capacity_rhs,sizeof(rhs))==0);
  capacity_result=result;memcpy(capacity_entries,entries,sizeof(entries));memcpy(capacity_rhs,rhs,sizeof(rhs));
  times[PROOF_HISTORY_LIMIT]=PROOF_HISTORY_LIMIT * 1e-10;
  for(uint32_t j=0;j<12;j++)values[12 * PROOF_HISTORY_LIMIT+j]=0;
  TxlHistory over_limit={PROOF_HISTORY_LIMIT+1ull,12,PROOF_HISTORY_LIMIT+1ull,12ull*(PROOF_HISTORY_LIMIT+1ull),times,values};
  CHECK(eval(&resource,&over_limit,(PROOF_HISTORY_LIMIT+1ull)*1e-10,&buffers,&result)==TXL_UNSUPPORTED);
  CHECK(memcmp(entries,capacity_entries,sizeof(entries))==0&&memcmp(rhs,capacity_rhs,sizeof(rhs))==0&&memcmp(&result,&capacity_result,sizeof(result))==0);
  CHECK(production_eval(&resource,&over_limit,(PROOF_HISTORY_LIMIT+1ull)*1e-10,&buffers,&result)==TXL_UNSUPPORTED);
  CHECK(memcmp(entries,capacity_entries,sizeof(entries))==0&&memcmp(rhs,capacity_rhs,sizeof(rhs))==0&&memcmp(&result,&capacity_result,sizeof(result))==0);
  CHECK(dc(&t,&buffers,&result)==TXL_OK&&result.retained_bytes==0);
  printf("resource_ceiling samples=200001 nodes=6 lines=3 allocations=%llu "
         "peak=%llu\n",
         (unsigned long long)capacity_result.allocations,
         (unsigned long long)capacity_result.peak_requested_bytes);
  printf("checks=%d native_constitutive_observations=%d terminated_max_A=%.17g "
         "shared_max_A=%.17g allocations=%llu peak_bytes=%llu\n",
         checks, observations, maximum, sharedmax,
         (unsigned long long)capacity_result.allocations,
         (unsigned long long)capacity_result.peak_requested_bytes);
  printf("Known native Padé zero-current5V drift and serialized-time "
         "sensitivity remain; no production qualification.\n");
  FreeLibrary(production_module);
  FreeLibrary(baseline_module);
  FreeLibrary(module);
  return 0;
}
