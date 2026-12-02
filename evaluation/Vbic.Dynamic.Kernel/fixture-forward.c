/* Owned malformed-group test shim only. ONE sibling real module owns every
 * model handle; no context is decoded or passed to another implementation. */
#include <windows.h>
#include <string.h>
#include "provider_qc.h"
static HMODULE real_module;
static FARPROC real_symbol(const char *name){
 if(!real_module){char path[32768];HMODULE self=NULL;if(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,(LPCSTR)&real_symbol,&self))return NULL;DWORD n=GetModuleFileNameA(self,path,sizeof(path));if(!n||n>=sizeof(path))return NULL;char *slash=strrchr(path,'\\');if(!slash)return NULL;*++slash=0;if(strlen(path)+strlen("spice_vbic_qc_v1.dll")>=sizeof(path))return NULL;strcat(path,"spice_vbic_qc_v1.dll");real_module=LoadLibraryExA(path,NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);}
 return real_module?GetProcAddress(real_module,name):NULL;
}
#define FORWARD(ret,name,params,args,fallback) VBIC_API ret name params {typedef ret (*fn) params;fn call=(fn)real_symbol(#name);if(!call)return fallback;return call args;}
FORWARD(uint32_t,vbic_abi_version,(void),(),0)
FORWARD(uint32_t,vbic_source_lineage,(void),(),0)
FORWARD(int,vbic_create,(int p,const char *log,vbic_context **ctx),(p,log,ctx),4)
VBIC_API void vbic_destroy(vbic_context *ctx){typedef void(*fn)(vbic_context*);fn call=(fn)real_symbol("vbic_destroy");if(call)call(ctx);}
FORWARD(int,vbic_parameter_count,(int s,uint32_t *n),(s,n),4)
FORWARD(int,vbic_parameter_info,(int s,uint32_t i,char *t,uint32_t z,int *k),(s,i,t,z,k),4)
FORWARD(int,vbic_set_real,(vbic_context*c,int s,const char*n,double v),(c,s,n,v),4)
FORWARD(int,vbic_set_integer,(vbic_context*c,int s,const char*n,int32_t v),(c,s,n,v),4)
FORWARD(int,vbic_prepare,(vbic_context*c,double t,double g,uint32_t*n),(c,t,g,n),4)
FORWARD(int,vbic_node_name,(vbic_context*c,uint32_t i,char*t,uint32_t n),(c,i,t,n),4)
FORWARD(int,vbic_node_role,(vbic_context*c,uint32_t i,int*r),(c,i,r),4)
FORWARD(int,vbic_evaluate_dc,(vbic_context*c,const double*x,uint32_t n,double*f,uint32_t nf,double*g,uint32_t ng),(c,x,n,f,nf,g,ng),4)
FORWARD(int,vbic_last_error,(vbic_context*c,char*t,uint32_t n),(c,t,n),4)
#if FIXTURE_KIND==1
VBIC_API uint32_t vbic_qc_abi_version(void){return 0x00020000u;}
#else
FORWARD(uint32_t,vbic_qc_abi_version,(void),(),0)
#endif
FORWARD(uint32_t,vbic_qc_capabilities,(void),(),0)
VBIC_API int vbic_qc_get_info_v1(vbic_context*c,uint32_t n,vbic_qc_info_v1*i){typedef int(*fn)(vbic_context*,uint32_t,vbic_qc_info_v1*);fn call=(fn)real_symbol("vbic_qc_get_info_v1");if(!call)return 4;int status=call(c,n,i);
#if FIXTURE_KIND==2
 if(!status)i->reference_current_a=2.;
#elif FIXTURE_KIND==3
 if(!status)return 2; /* malformed handshake: ready real context remains valid */
#endif
 return status;}
#if FIXTURE_KIND!=0
FORWARD(int,vbic_evaluate_fq_v1,(vbic_context*c,const double*x,uint32_t n,double*f,uint32_t nf,double*g,uint32_t ng,double*q,uint32_t nq,double*k,uint32_t nk),(c,x,n,f,nf,g,ng,q,nq,k,nk),4)
#endif
