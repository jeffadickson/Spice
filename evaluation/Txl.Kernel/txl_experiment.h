/* PRIVATE experiment ABI implemented by the isolated model-only facade.
 * Units: SI inputs; native clock conversion truncates seconds*1e12 to
 * signedint. Grounded-only TXL kernel. No parser, native circuit solve, or
 * hidden state. */
#ifndef TXL_EXPERIMENT_ABI_H
#define TXL_EXPERIMENT_ABI_H
#include <stdint.h>
#ifdef TXL_BUILD
#define TXL_API __declspec(dllexport)
#else
#define TXL_API
#endif
#define TXL_EXPERIMENT_ABI 0x00010001u
/* One shared original-family model; future different-model contexts need proof.
 */
typedef struct {
  double resistance, inductance, conductance, capacitance, length, gmin;
} TxlParameters;
/* Signal node IDs are compact1..node_count; references are exactly ground0.
 * Branch unknowns are node_count+1+2*k and node_count+2+2*k. No alias fallback.
 */
typedef struct {
  uint32_t input_node, output_node;
} TxlLine;
typedef struct {
  uint32_t version, node_count, line_count, reserved;
  TxlParameters parameters;
  const TxlLine *lines;
} TxlTopology;
/* Each accepted sample supplies all node voltages followed by BOTH currents
 * per line, entering the two positive signal terminals. stride=node_count+2N.
 * t0=0 finite DC state; strictly increasing real times; no interpolated
 * records. Delta is recomputed using exact binary64 subtraction, matching proof
 * only; native-internal CKTdelta parity is NOT yet generally qualified. */
typedef struct {
  uint64_t count, stride, time_count, value_count;
  const double *times, *values;
} TxlHistory;
/* Local COO/RHS indices are ZERO-BASED; topology native IDs remain ONE-BASED.
 * Local A*x=b. All rows are amperes, node columns volts/branch columns amperes.
 * COO sorted(row,column), duplicates summed in native load order. Ground row
 * omitted; topology references remain explicitly ground, never shorted commons.
 */
typedef struct {
  uint32_t row, column;
  double value;
} TxlEntry;
typedef struct {
  uint64_t entry_capacity, rhs_capacity;
  TxlEntry *entries;
  double *rhs;
} TxlBuffers;
typedef struct {
  uint64_t entry_count, unknown_count, retained_bytes, peak_requested_bytes,
      allocations;
  double
      native_max_step; /* Read only when TXL_RESULT_MAX_STEP_SET is present. */
  int32_t trial_tick, previous_tick, accepted_previous_tick, delta_tick;
  /* previous_tick is exact native cast((trial-delta)*1e12);
   * accepted_previous_tick is cast(lastAccepted*1e12). They may differ and must
   * never be conflated. */
  uint32_t abi_version, flags;
} TxlResult;
#define TXL_CATALOG_DC_VOLTAGE_ROW_DIVIDED_BY_RLEN 1u
#define TXL_CATALOG_TYPED_ENDPOINT_ROLES 4u
#define TXL_CATALOG_REJECTS_NATIVE_L_CLAMP 2u /* L must be >=1e-12 H. */
#define TXL_RESULT_MAX_STEP_SET 1u
#define TXL_RESULT_CLOCKS_SET 2u
/* Static catalog is immutable and topology-only sizing performs no native load.
 * Positive quantities without a validity flag must not be invented as zero. */
typedef struct {
  uint32_t version, maximum_nodes, maximum_lines, flags;
  uint64_t maximum_samples, proof_arena_allocation_count_ceiling;
  double native_clock_units_per_second, maximum_clock_product;
  double minimum_R_over_L, maximum_R_over_L;
  uint64_t
      facade_static_bookkeeping_bytes; /* Sum of sizeof mutable global storage;
                                          excludes link padding/code/RSS. */
  char source_pin[41];
  char model_sources_sha256[65], facade_sha256[65];
  /* Parameter profile is bounded original-family G0/RLC; full finite/range
   * predicates documented by catalog version. Limits are experiment scope,
   * not a production matrix capacity expansion or machine-memory ceiling. */
} TxlCatalog;
typedef struct {
  uint64_t unknown_count, coo_entry_capacity, rhs_capacity;
  uint64_t expected_history_stride;
  uint32_t node_column_unit, branch_column_unit, row_unit, reserved;
} TxlSizing; /* Unit IDs:1=V,2=A. Every row A, no LTRA V-row convention. */
/* Caller checks exact version before using any layout-bearing export. */
TXL_API uint32_t txl_experiment_abi_version(void);
TXL_API int txl_experiment_catalog(TxlCatalog *);
TXL_API int txl_experiment_size(const TxlTopology *, TxlSizing *);
/* All-A units do NOT imply TR averaging: node rows are physical KCL while
 * line constitutive rows are endpoint equations. External V-source endpoint
 * rows remain owned by the future circuit integrator, not this facade. */
enum TxlRowKind { TXL_ROW_NODE_KCL = 1, TXL_ROW_CONSTITUTIVE_ENDPOINT = 2 };
enum TxlColumnKind { TXL_COLUMN_NODE_VOLTAGE = 1, TXL_COLUMN_PORT_CURRENT = 2 };
typedef struct {
  uint32_t native_id, kind, unit, line, port;
} TxlRole;
/* Arrays are local0-based. Node role line=UINT32_MAX,port=0; line roles retain
 * declaration-order line0-based/port1or2 and native1-based unknown identifier.
 */
typedef struct {
  uint64_t row_capacity, column_capacity;
  TxlRole *rows, *columns;
} TxlRoleBuffers;
TXL_API int txl_experiment_roles(const TxlTopology *, const TxlRoleBuffers *);
/* All additions/multiplications checked before conversion/allocation. times has
 * time_count doubles and values has value_count doubles; require time_count==
 * count and value_count==count*stride. Caller guarantees actual accessible
 * lengths and nonoverlapping output/input storage; arbitrary invalid pointers
 * are outside a C ABI's safe validation. Nulls allowed only for zero
 * capacities. Entry/RHS capacities count typed elements, not bytes. On
 * capacity/fatal/etc no result or output element changes. No hidden partial
 * sizing information. */
enum TxlStatus {
  TXL_OK = 0,
  TXL_INVALID = 1,
  TXL_UNSUPPORTED = 2,
  TXL_NUMERICAL = 3,
  TXL_CAPACITY = 4,
  TXL_ALLOCATION = 5,
  TXL_NATIVE_FATAL = 6,
  TXL_BUSY = 7
};
/* Proposed only. Failure leaves caller buffers/result byte-identical.
 * Validation precedes native casts/allocation. All evaluation memory dies
 * before return. Serialized global arena/pool scope; no caller pointer
 * retained, no retry. Buffer sizing query must be topology-only: it cannot
 * mutate native model. Fatal during evaluation is trapped, arena freed, global
 * roots reset. */
TXL_API int txl_experiment_evaluate(const TxlTopology *, const TxlHistory *,
                                    double trial_time, const TxlBuffers *,
                                    TxlResult *);
/* DC uses actual MODETRANOP stamp, then divides each line's native voltage
 * equation (second branch row) by checked positive R*length. All facade rows
 * are therefore A. No hidden operating-point solve. Nonzero subnormal or
 * nonfinite normalization results are refused, never silently zeroed. */
TXL_API int txl_experiment_dc(const TxlTopology *, const TxlBuffers *,
                              TxlResult *);
/* Private qualification hooks; absent any production promise. -1 disables;
 * nonnegative selects failing allocation index, including0. */
#ifdef TXL_ENABLE_PROOF_HOOKS
TXL_API int txl_experiment_test_fault(int allocation_index);
TXL_API int txl_experiment_test_hold(int hold);
TXL_API int txl_experiment_test_fatal(int enabled);
TXL_API int txl_experiment_test_divide(double value, double divisor,
                                       double *out);
#endif
TXL_API int txl_experiment_get_info(TxlCatalog *);
#endif
