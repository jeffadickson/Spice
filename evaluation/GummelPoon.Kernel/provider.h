#ifndef SPICE_GP_PROVIDER_H
#define SPICE_GP_PROVIDER_H
#include <stdint.h>
#ifdef _WIN32
#define GP_API __declspec(dllexport)
#else
#define GP_API __attribute__((visibility("default")))
#endif
/* Experimental ABI: trusted module; per-handle calls serialized. Contexts own
 * their model/state; no caller pointer retained. Destroy before module unload. */
typedef struct gp_context gp_context;
enum{GP_OK=0,GP_INPUT=1,GP_STATE=2,GP_BUFFER=3,GP_UNSUPPORTED=4,GP_MODEL=5,GP_IO=6,GP_MEMORY=7};
enum{GP_REAL=1,GP_INTEGER=2,GP_FLAG=3};
/* ABI1.1 temperature_kelvin is native postprocessed instance TEMP (K): explicit
   TEMP overrides DTEMP; otherwise ambient plus DTEMP. nominal_kelvin is model TNOM. */
typedef struct{uint32_t nodes,states,true_jacobian,charge_available;double effective_rb_ohms,effective_rbm_ohms,temperature_kelvin,nominal_kelvin,gmin_siemens;}gp_profile_info;
GP_API uint32_t gp_abi_version(void);
GP_API uint32_t gp_source_lineage(void);
GP_API int gp_source_pin(char*,uint32_t);
GP_API int gp_create(int polarity,gp_context**out);
GP_API void gp_destroy(gp_context*);
/* Scalar catalog retains aliases and native IDs; equal IDs share duplicate
 * detection. Model scope0, instance scope1. Kelvin conversion is native. */
GP_API int gp_parameter_count(int,uint32_t*);
GP_API int gp_parameter_info(int,uint32_t,char*,uint32_t,int*,int*);
GP_API int gp_set_real(gp_context*,int,const char*,double);
GP_API int gp_set_integer(gp_context*,int,const char*,int32_t);
GP_API int gp_prepare(gp_context*,double temperature_celsius,double gmin_siemens,uint32_t*nodes);
GP_API int gp_profile(gp_context*,uint32_t,gp_profile_info*);
/* Local0-based array order C/B/E/S, followed by actual setup-created nodes.
 * Ground0 in native storage is reserved; all local unknowns are volts. */
/* Intrinsic C/B/E and substrate-reference indices into that same local vector. */
GP_API int gp_intrinsic_nodes(gp_context*,uint32_t*,uint32_t);
GP_API int gp_node_name(gp_context*,uint32_t,char*,uint32_t);
/* F entering each node, A; true G row-major S, only qualified constant-RB.
 * Complete local bias required. No integration and no Q zero substitution.
 * Invalid input/output capacity leaves buffers intact. Arrays must not overlap. */
GP_API int gp_evaluate_dc(gp_context*,const double*,uint32_t,double*,uint32_t,double*,uint32_t);
GP_API int gp_last_error(gp_context*,char*,uint32_t);
#ifdef GP_PROOF
int gp_evaluate_native_for_proof(gp_context*,const double*,uint32_t,double*,uint32_t,double*,uint32_t);
#endif
#endif
