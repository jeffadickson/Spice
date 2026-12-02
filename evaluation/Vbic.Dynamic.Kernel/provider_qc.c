/* Optional model-only QC exports. Shared context/DC implementation and reviewed
 * storage helper are included unchanged; no duplicate facade or native runtime.
 * The caller serializes all calls across this module, including different
 * contexts. TLS diagnostics do not make the shared native frontend reentrant. */
#include "provider_qc.h"
#include "provider.c"
#include "dynamic.c"
typedef struct {uintptr_t begin,end;} qc_byte_range;
/* Half-open WRITTEN spans, not unused capacity tails. Guard arithmetic and
 * alignment before dereferencing. Accessible/live allocations remain a caller
 * precondition; uintptr checks are not a memory-validity oracle. */
static int qc_span(const void *pointer,uint32_t count,size_t width,size_t alignment,qc_byte_range *out){
 if(!pointer||!count||!width||!alignment)return 0;
 uintptr_t begin=(uintptr_t)pointer;
 if(begin%alignment||count>SIZE_MAX/width)return 0;
 size_t bytes=(size_t)count*width;
 if(begin>UINTPTR_MAX-bytes)return 0;
 out->begin=begin;out->end=begin+bytes;return 1;
}
static int qc_overlap(qc_byte_range a,qc_byte_range b){return a.begin<b.end&&b.begin<a.end;}
uint32_t vbic_qc_abi_version(void){return VBIC_QC_ABI_V1;}
uint32_t vbic_qc_capabilities(void){return VBIC_QC_FIXED_BIAS_FGQC_V1;}
int vbic_qc_get_info_v1(vbic_context *c,uint32_t bytes,vbic_qc_info_v1 *info){
 qc_byte_range output,context;
 if(!c||!info)return VBIC_INPUT;
 if(c->phase!=1)return VBIC_STATE;
 if(bytes<sizeof(*info))return VBIC_BUFFER;
 if(!qc_span(info,1,sizeof(*info),__alignof(vbic_qc_info_v1),&output)
    ||!qc_span(c,1,sizeof(*c),1,&context)||qc_overlap(output,context))return VBIC_INPUT;
 if(c->instance->VBICtempNode!=0)return VBIC_UNSUPPORTED;
 vbic_qc_info_v1 value={32,c->count,VBIC_QC_FIXED_BIAS_FGQC_V1,
  VBIC_QC_PUBLIC_NORMALIZED_1AMP,VBIC_QC_PUBLIC_NORMALIZED_1AMP,
  VBIC_QC_REQUIRED_POLICIES,1.};
 memcpy(info,&value,sizeof(value));return VBIC_OK;
}
int vbic_evaluate_fq_v1(vbic_context *c,const double *x,uint32_t n,
 double *f,uint32_t nf,double *g,uint32_t ng,double *q,uint32_t nq,double *cap,uint32_t nc){
 qc_byte_range ranges[5],context;uint32_t square;
 if(!c||!x||!f||!g||!q||!cap)return VBIC_INPUT;
 if(c->phase!=1)return VBIC_STATE;
 if(n!=c->count||n==0||n>UINT32_MAX/n)return VBIC_BUFFER;
 square=n*n;
 if(nf<n||ng<square||nq<n||nc<square)return VBIC_BUFFER;
 const void *pointers[5]={x,f,g,q,cap};uint32_t counts[5]={n,n,square,n,square};
 if(!qc_span(c,1,sizeof(*c),1,&context))return VBIC_INPUT;
 for(int i=0;i<5;i++){
  if(!qc_span(pointers[i],counts[i],sizeof(double),__alignof(double),&ranges[i])
     ||qc_overlap(ranges[i],context))return VBIC_INPUT;
 }
 for(int i=0;i<5;i++)for(int j=i+1;j<5;j++)if(qc_overlap(ranges[i],ranges[j]))return VBIC_INPUT;
 for(uint32_t i=0;i<n;i++)if(!isfinite(x[i]))return VBIC_INPUT;
 if(c->instance->VBICtempNode!=0)return VBIC_UNSUPPORTED;
 /* Reviewed helper computes all4 arrays privately, validates complete finite
  * results and then publishes. Inputs cannot alias outputs at this boundary.
  * Public normalization uses Iref=1A: its scalar Srow/Scoordinate factors are
  * exactly1, so no rounding/rescale is added and old DC scalars stay identical.
  * The versioned metadata, not numerical equality, defines the mixed units. */
 return evaluate_dynamic(c,x,n,f,g,q,cap);
}
