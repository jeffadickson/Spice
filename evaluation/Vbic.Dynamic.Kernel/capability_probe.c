#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "provider_qc.h"
typedef int (*create_fn)(int,const char*,vbic_context**);
typedef int (*prepare_fn)(vbic_context*,double,double,uint32_t*);
typedef void (*destroy_fn)(vbic_context*);
typedef int (*dc_fn)(vbic_context*,const double*,uint32_t,double*,uint32_t,double*,uint32_t);
typedef uint32_t (*version_fn)(void);
typedef int (*info_fn)(vbic_context*,uint32_t,vbic_qc_info_v1*);
int main(int argc,char **argv){
 if(argc!=4)return 2;HMODULE module=LoadLibraryExA(argv[1],NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);if(!module){printf("LOAD_ERROR %lu\n",GetLastError());return 3;}
 create_fn create=(create_fn)GetProcAddress(module,"vbic_create");prepare_fn prepare=(prepare_fn)GetProcAddress(module,"vbic_prepare");destroy_fn destroy=(destroy_fn)GetProcAddress(module,"vbic_destroy");dc_fn dc=(dc_fn)GetProcAddress(module,"vbic_evaluate_dc");version_fn legacy=(version_fn)GetProcAddress(module,"vbic_abi_version");
 if(!create||!prepare||!destroy||!dc||!legacy||legacy()!=0x00010000)return 4;
 vbic_context *ctx=NULL;uint32_t n=0;if(create(1,argv[3],&ctx)||prepare(ctx,27,0,&n)||n==0||n>63)return 5;
 double *x=calloc(n,sizeof(double)),*f=malloc(n*sizeof(double)),*g=malloc(n*n*sizeof(double)),*after_f=malloc(n*sizeof(double)),*after_g=malloc(n*n*sizeof(double));
 if(dc(ctx,x,n,f,n,g,n*n))return 6;
 version_fn v=(version_fn)GetProcAddress(module,"vbic_qc_abi_version"),caps=(version_fn)GetProcAddress(module,"vbic_qc_capabilities");info_fn info=(info_fn)GetProcAddress(module,"vbic_qc_get_info_v1");FARPROC eval=GetProcAddress(module,"vbic_evaluate_fq_v1");const char *status;
 if(!v&&!caps&&!info&&!eval)status="absent";
 else if(!v||!caps||!info||!eval)status="partial";
 else if(v()!=0x00010000)status="wrong_version";
 else {vbic_qc_info_v1 value={0};int rc=info(ctx,sizeof(value),&value);status=rc?"info_error":caps()!=1||value.struct_bytes!=32||value.node_count!=n||value.capability_bits!=1||value.coordinate_convention!=1||value.row_convention!=1||value.policy_flags!=3||value.reference_current_a!=1.?"invalid_info":"available";}
 int kept=dc(ctx,x,n,after_f,n,after_g,n*n)==0&&memcmp(f,after_f,n*sizeof(double))==0&&memcmp(g,after_g,n*n*sizeof(double))==0;
 printf("CAPABILITY status=%s expected=%s legacy_dc_preserved=%d full_nodes=%u\n",status,argv[2],kept,n);
 destroy(ctx);free(x);free(f);free(g);free(after_f);free(after_g);FreeLibrary(module);return strcmp(status,argv[2])||!kept?1:0;
}
