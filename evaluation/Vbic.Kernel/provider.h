#ifndef SPICE_VBIC_PROVIDER_H
#define SPICE_VBIC_PROVIDER_H
#include <stdint.h>
#ifdef _WIN32
#define VBIC_API __declspec(dllexport)
#else
#define VBIC_API __attribute__((visibility("default")))
#endif
#ifdef __cplusplus
extern "C" {
#endif
/* All calls must be serialized by the host. Handles are process-local and must
 * not be used after destroy. Only the host selects this trusted module/log path;
 * neither path is a circuit/model parameter. No foreign circuit object escapes. */
typedef struct vbic_context vbic_context;
enum { VBIC_OK=0, VBIC_INPUT=1, VBIC_STATE=2, VBIC_BUFFER=3,
       VBIC_UNSUPPORTED=4, VBIC_MODEL=5, VBIC_IO=6, VBIC_MEMORY=7 };
enum { VBIC_MODEL_PARAMETER=0, VBIC_INSTANCE_PARAMETER=1 };
enum { VBIC_REAL=1, VBIC_INTEGER=2, VBIC_FLAG=3 };

/* ABI1 exposes DC residual/Jacobian only; it does not advertise AC/transient. */
VBIC_API uint32_t vbic_abi_version(void);
/* Exact pinned compiled source lineage, independent of card VERSION. */
VBIC_API uint32_t vbic_source_lineage(void);
VBIC_API int vbic_create(int polarity,const char *diagnostic_path,vbic_context **out);
VBIC_API void vbic_destroy(vbic_context *context);
/* Metadata includes only scalar input parameters actually supported by setters. */
VBIC_API int vbic_parameter_count(int scope,uint32_t *out);
VBIC_API int vbic_parameter_info(int scope,uint32_t index,char *name,uint32_t capacity,int *kind);
VBIC_API int vbic_set_real(vbic_context *context,int scope,const char *name,double value);
VBIC_API int vbic_set_integer(vbic_context *context,int scope,const char *name,int32_t value);
/* Celsius operating temperature, explicit conductance Gmin in siemens. Setup
 * freezes parameters/topology. A failed model setup makes the handle unusable. */
VBIC_API int vbic_prepare(vbic_context *context,double temperature,double gmin,uint32_t *nodes);
/* Node indices0..3 are C/B/E/S; subsequent entries retain upstream internal nodes. */
VBIC_API int vbic_node_name(vbic_context *context,uint32_t index,char *name,uint32_t capacity);
/* Electrical potentials=0; normalized excess-phase state=1. The latter is not
 * an independently observable physical port voltage. Thermal port is ambient. */
VBIC_API int vbic_node_role(vbic_context *context,uint32_t index,int *role);
/* Entire ordered local bias, including internal unknowns, is required. F is
 * current entering each node; G=dF/dV is row-major. No Newton solve is performed;
 * any change of supplied bias by upstream limiting is refused. Invalid input
 * leaves ready state and output buffers intact. Output arrays must not overlap. */
VBIC_API int vbic_evaluate_dc(vbic_context *context,const double *bias,uint32_t nodes,
                                  double *f,uint32_t f_capacity,double *g,uint32_t g_capacity);
VBIC_API int vbic_last_error(vbic_context *context,char *message,uint32_t capacity);
#ifdef __cplusplus
}
#endif
#endif
