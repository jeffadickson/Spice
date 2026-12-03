/* Test-only same-module forwarding boundary. Never ships as a model provider.
 * Every real context and evaluator belongs to the same selected underlying DLL. */
#include <windows.h>
#include "provider.h"
static HMODULE module;
static FARPROC function(const char*n){if(!module){wchar_t path[32768];DWORD n=GetEnvironmentVariableW(L"SPICE_GP_REFERENCE",path,32768);if(!n||n>=32768)ExitProcess(96);module=LoadLibraryW(path);if(!module)ExitProcess(97);}FARPROC p=GetProcAddress(module,n);if(!p)ExitProcess(98);return p;}
uint32_t gp_abi_version(void){return ((uint32_t(*)(void))function("gp_abi_version"))();}
uint32_t gp_source_lineage(void){return ((uint32_t(*)(void))function("gp_source_lineage"))();}
int gp_source_pin(char*a,uint32_t b){return ((int(*)(char*,uint32_t))function("gp_source_pin"))(a,b);}
int gp_create(int a,gp_context**b){return ((int(*)(int,gp_context**))function("gp_create"))(a,b);}
void gp_destroy(gp_context*a){((void(*)(gp_context*))function("gp_destroy"))(a);}
int gp_parameter_count(int a,uint32_t*b){return ((int(*)(int,uint32_t*))function("gp_parameter_count"))(a,b);}
int gp_parameter_info(int a,uint32_t b,char*c,uint32_t d,int*e,int*f){return ((int(*)(int,uint32_t,char*,uint32_t,int*,int*))function("gp_parameter_info"))(a,b,c,d,e,f);}
int gp_set_real(gp_context*a,int b,const char*c,double d){return ((int(*)(gp_context*,int,const char*,double))function("gp_set_real"))(a,b,c,d);}
int gp_set_integer(gp_context*a,int b,const char*c,int32_t d){return ((int(*)(gp_context*,int,const char*,int32_t))function("gp_set_integer"))(a,b,c,d);}
int gp_prepare(gp_context*a,double b,double c,uint32_t*d){return ((int(*)(gp_context*,double,double,uint32_t*))function("gp_prepare"))(a,b,c,d);}
int gp_node_name(gp_context*a,uint32_t b,char*c,uint32_t d){return ((int(*)(gp_context*,uint32_t,char*,uint32_t))function("gp_node_name"))(a,b,c,d);}
int gp_intrinsic_nodes(gp_context*a,uint32_t*b,uint32_t c){int status=((int(*)(gp_context*,uint32_t*,uint32_t))function("gp_intrinsic_nodes"))(a,b,c);
#ifdef BAD_INTRINSIC
if(!status)b[0]=999;
#endif
return status;}
int gp_profile(gp_context*a,uint32_t b,gp_profile_info*c){int status=((int(*)(gp_context*,uint32_t,gp_profile_info*))function("gp_profile"))(a,b,c);
#ifdef BAD_PROFILE
if(!status)c->charge_available=1;
#endif
return status;}
int gp_evaluate_dc(gp_context*a,const double*b,uint32_t c,double*d,uint32_t e,double*f,uint32_t g){return ((int(*)(gp_context*,const double*,uint32_t,double*,uint32_t,double*,uint32_t))function("gp_evaluate_dc"))(a,b,c,d,e,f,g);}
int gp_last_error(gp_context*a,char*b,uint32_t c){return ((int(*)(gp_context*,char*,uint32_t))function("gp_last_error"))(a,b,c);}
