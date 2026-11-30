#ifndef SPICE_BSIM482_PROVIDER_H
#define SPICE_BSIM482_PROVIDER_H
#include <stdint.h>
#ifdef _WIN32
#define BSIM482_API __declspec(dllexport)
#else
#define BSIM482_API __attribute__((visibility("default")))
#endif
#ifdef __cplusplus
extern "C" {
#endif
/* All calls must be serialized by the host. Handles are process-local and must
 * not be used after destroy. Only the host selects this trusted module/log path;
 * neither path is a circuit/model parameter. No foreign circuit object escapes. */
typedef struct bsim482_context bsim482_context;
enum { BSIM482_OK=0, BSIM482_INPUT=1, BSIM482_STATE=2, BSIM482_BUFFER=3,
       BSIM482_UNSUPPORTED=4, BSIM482_MODEL=5, BSIM482_IO=6, BSIM482_MEMORY=7 };
enum { BSIM482_MODEL_PARAMETER=0, BSIM482_INSTANCE_PARAMETER=1 };
enum { BSIM482_REAL=1, BSIM482_INTEGER=2, BSIM482_FLAG=3 };

/* ABI1 exposes DC residual/Jacobian only; it does not advertise AC/transient. */
BSIM482_API uint32_t bsim482_abi_version(void);
/* ABI1.1: actual compiled source lineage, independent of card VERSION. */
BSIM482_API uint32_t bsim482_source_lineage(void);
BSIM482_API int bsim482_create(int polarity,const char *diagnostic_path,bsim482_context **out);
BSIM482_API void bsim482_destroy(bsim482_context *context);
/* Metadata includes only scalar input parameters actually supported by setters. */
BSIM482_API int bsim482_parameter_count(int scope,uint32_t *out);
BSIM482_API int bsim482_parameter_info(int scope,uint32_t index,char *name,uint32_t capacity,int *kind);
BSIM482_API int bsim482_set_real(bsim482_context *context,int scope,const char *name,double value);
BSIM482_API int bsim482_set_integer(bsim482_context *context,int scope,const char *name,int32_t value);
/* Celsius operating temperature, explicit conductance Gmin in siemens. Setup
 * freezes parameters/topology. A failed model setup makes the handle unusable. */
BSIM482_API int bsim482_prepare(bsim482_context *context,double temperature,double gmin,uint32_t *nodes);
/* Node indices0..3 are D/G/S/B; subsequent entries retain upstream internal nodes. */
BSIM482_API int bsim482_node_name(bsim482_context *context,uint32_t index,char *name,uint32_t capacity);
/* Entire ordered local bias, including internal unknowns, is required. F is
 * current entering each node; G=dF/dV is row-major. No Newton solve is performed;
 * any change of supplied bias by upstream limiting is refused. Invalid input
 * leaves ready state and output buffers intact. Output arrays must not overlap. */
BSIM482_API int bsim482_evaluate_dc(bsim482_context *context,const double *bias,uint32_t nodes,
                                  double *f,uint32_t f_capacity,double *g,uint32_t g_capacity);
BSIM482_API int bsim482_last_error(bsim482_context *context,char *message,uint32_t capacity);
#ifdef __cplusplus
}
#endif
#endif
