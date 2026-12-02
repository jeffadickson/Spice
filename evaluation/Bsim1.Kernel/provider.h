#ifndef SPICE_BSIM1_PROVIDER_H
#define SPICE_BSIM1_PROVIDER_H
#include <stdint.h>
#ifdef _WIN32
#define BSIM1_API __declspec(dllexport)
#else
#define BSIM1_API __attribute__((visibility("default")))
#endif
#ifdef __cplusplus
extern "C" {
#endif
/* Calls on each handle must be serialized; distinct handles may run concurrently.
 * Handles are process-local and must
 * not be used after destroy. Only the host selects this trusted module/log path;
 * neither path is a circuit/model parameter. No foreign circuit object escapes. */
typedef struct bsim1_context bsim1_context;
enum { BSIM1_OK=0, BSIM1_INPUT=1, BSIM1_STATE=2, BSIM1_BUFFER=3,
       BSIM1_UNSUPPORTED=4, BSIM1_MODEL=5, BSIM1_IO=6, BSIM1_MEMORY=7 };
enum { BSIM1_MODEL_PARAMETER=0, BSIM1_INSTANCE_PARAMETER=1 };
enum { BSIM1_REAL=1, BSIM1_INTEGER=2, BSIM1_FLAG=3 };

/* ABI1 exposes DC residual/Jacobian only; it does not advertise AC/transient. */
BSIM1_API uint32_t bsim1_abi_version(void);
/* ABI1.1: actual compiled source lineage, independent of card VERSION. */
BSIM1_API uint32_t bsim1_source_lineage(void);
BSIM1_API int bsim1_create(int polarity,const char *diagnostic_path,bsim1_context **out);
BSIM1_API void bsim1_destroy(bsim1_context *context);
/* Metadata includes only scalar input parameters actually supported by setters. */
BSIM1_API int bsim1_parameter_count(int scope,uint32_t *out);
BSIM1_API int bsim1_parameter_info(int scope,uint32_t index,char *name,uint32_t capacity,int *kind);
BSIM1_API int bsim1_set_real(bsim1_context *context,int scope,const char *name,double value);
BSIM1_API int bsim1_set_integer(bsim1_context *context,int scope,const char *name,int32_t value);
/* Celsius operating temperature, explicit conductance Gmin in siemens. Setup
 * freezes parameters/topology. A failed model setup makes the handle unusable. */
BSIM1_API int bsim1_prepare(bsim1_context *context,double temperature,double gmin,uint32_t *nodes);
/* Node indices0..3 are D/G/S/B; subsequent entries retain upstream internal nodes. */
BSIM1_API int bsim1_node_name(bsim1_context *context,uint32_t index,char *name,uint32_t capacity);
/* Entire ordered local bias, including internal unknowns, is required. F is
 * current entering each node; G=dF/dV is row-major. Native current residual is
 * preserved; G includes the analytic missing M*Gmin body-junction term beyond
 * the upstream Newton stamp. No Newton solve is performed;
 * any change of supplied bias by upstream limiting is refused. Invalid input
 * leaves ready state and output buffers intact. Output arrays must not overlap. */
BSIM1_API int bsim1_evaluate_dc(bsim1_context *context,const double *bias,uint32_t nodes,
                                  double *f,uint32_t f_capacity,double *g,uint32_t g_capacity);
BSIM1_API int bsim1_last_error(bsim1_context *context,char *message,uint32_t capacity);
#ifdef __cplusplus
}
#endif
#endif
