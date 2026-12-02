#ifndef SPICE_VBIC_PROVIDER_QC_H
#define SPICE_VBIC_PROVIDER_QC_H
#include "provider.h"
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Additive OPTIONAL group. Legacy vbic_abi_version and DC exports stay ABI1.
 * A missing group is valid DC-only; a partial/malformed advertised group is
 * unavailable QC, never zero-charge fallback and never a reason to lose DC. */
enum { VBIC_QC_ABI_V1=0x00010000u, VBIC_QC_FIXED_BIAS_FGQC_V1=1u };
enum { VBIC_QC_PUBLIC_NORMALIZED_1AMP=1u };
enum { VBIC_QC_AMBIENT_ONLY=1u, VBIC_QC_HOST_SERIALIZED=2u,
       VBIC_QC_REQUIRED_POLICIES=3u };
typedef struct vbic_qc_info_v1 {
    uint32_t struct_bytes;
    uint32_t node_count;
    uint32_t capability_bits;
    uint32_t coordinate_convention;
    uint32_t row_convention;
    uint32_t policy_flags;
    double reference_current_a;
} vbic_qc_info_v1;
typedef char vbic_qc_info_size_is_32[(sizeof(vbic_qc_info_v1)==32)?1:-1];
typedef char vbic_qc_reference_offset_is_24[(offsetof(vbic_qc_info_v1,reference_current_a)==24)?1:-1];
VBIC_API uint32_t vbic_qc_abi_version(void);
VBIC_API uint32_t vbic_qc_capabilities(void);
/* Exact flags=3, capbits=1, both conventions=1, Iref=1A. Existing names/roles
 * describe each full coordinate. Electrical: x[V], F[A], Q[C]. Auxiliary:
 * u=I/Iref [1], r=F/Iref [1], q=Q/Iref [s]. Matrices are derivatives with
 * these row/column units, already PUBLIC; a host MUST NOT normalize twice.
 * Ambient reference means thermal node zero, not a disabled selfheat flag. */
VBIC_API int vbic_qc_get_info_v1(vbic_context *context,uint32_t info_capacity_bytes,
                                vbic_qc_info_v1 *info);
/* All calls across the loaded module, including distinct contexts, require
 * ONE external serialization lock shared with legacy lifecycle/DC calls.
 * bias and each output must be accessible, live, aligned caller allocations.
 * Guarded written extents (not unused capacity tails) must not overlap.
 * Complete F,Q use n doubles; row-major G,C use n*n. Invalid inputs do not
 * poison ready state. Native failure poisons and never retries; destroy and
 * explicitly recreate before separate later valid work. All4 outputs publish
 * only after complete finite evaluation. No accepted history/integrator runs. */
VBIC_API int vbic_evaluate_fq_v1(vbic_context *context,const double *bias,uint32_t nodes,
    double *f,uint32_t f_capacity,double *g,uint32_t g_capacity,
    double *q,uint32_t q_capacity,double *cap,uint32_t c_capacity);
#ifdef __cplusplus
}
#endif
#endif
