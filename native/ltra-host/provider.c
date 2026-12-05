/* Model-only lifecycle boundary. The pinned LTRA constitutive laws are reused;
 * Build.ps1 declares causal delayed support and zero-chop history corrections.
 * Host owns accepted time/value records; each evaluation rebuilds all native
 * mutable arrays by replay. Trials never publish accepted history. Units SI.
 */
#include "ngspice/ngspice.h"
#include "ngspice/cktdefs.h"
#include "ltradefs.h"
#include <assert.h>
#include "ltra_abi.h"
void *tmalloc(size_t n){void *p=calloc(1,n);if(!p)abort();return p;}
void *trealloc(const void *p,size_t n){void *q=realloc((void*)p,n);if(!q)abort();return q;}
void txfree(const void *p){free((void*)p);}
/* Breakpoints are observations returned to the independent owning controller. */

/* Implemented by cache.c: ordinary stateless circuits use the original minimum-event rule. */
int CKTsetBreak(CKTcircuit *c,double t);


static void wire(LTRAinstance *i,double a[6][6]){
#define P(f,r,c) i->f=&a[r][c]
P(LTRAibr1Ibr1Ptr,4,4);P(LTRAibr1Ibr2Ptr,4,5);P(LTRAibr1Pos1Ptr,4,0);P(LTRAibr1Neg1Ptr,4,1);P(LTRAibr1Pos2Ptr,4,2);P(LTRAibr1Neg2Ptr,4,3);
P(LTRAibr2Ibr1Ptr,5,4);P(LTRAibr2Ibr2Ptr,5,5);P(LTRAibr2Pos1Ptr,5,0);P(LTRAibr2Neg1Ptr,5,1);P(LTRAibr2Pos2Ptr,5,2);P(LTRAibr2Neg2Ptr,5,3);
P(LTRAneg1Ibr1Ptr,1,4);P(LTRAneg2Ibr2Ptr,3,5);P(LTRApos1Ibr1Ptr,0,4);P(LTRApos2Ibr2Ptr,2,5);P(LTRApos1Pos1Ptr,0,0);P(LTRAneg1Neg1Ptr,1,1);P(LTRApos2Pos2Ptr,2,2);P(LTRAneg2Neg2Ptr,3,3);
#undef P
}
/* Replaying accepted samples is deliberately expensive but makes ownership and
 * rejection behavior explicit. No native analysis or circuit solver is linked. */

__declspec(dllexport) int spice_ltra_evaluate(const Parameters *p,const Sample *h,int n,double t,Stamp *s){
 LTRAmodel m={0};LTRAinstance i={.LTRAposNode1=0,.LTRAnegNode1=1,.LTRAposNode2=2,.LTRAnegNode2=3};CKTcircuit c={0};double *times=NULL,old[6]={0},breaks[2]={HUGE_VAL,0};int k,rc=0;
 if(!p||!s||!isfinite(p->resistance)||p->resistance<0||!isfinite(p->inductance)||p->inductance<=0||!isfinite(p->capacitance)||p->capacitance<=0||p->conductance!=0||!isfinite(p->length)||p->length<=0)return -3;
 if(!h||n<1||n>INT_MAX-100||h[0].t!=0||!isfinite(t)||t<=h[n-1].t)return -1;
 for(k=0;k<n;k++){if(!isfinite(h[k].t)||(k&&h[k].t<=h[k-1].t))return -1;for(int j=0;j<6;j++)if(!isfinite(h[k].v[j]))return -1;}
 if(!isfinite(p->breakpoint_relative_tolerance)||p->breakpoint_relative_tolerance<0||!isfinite(p->breakpoint_absolute_tolerance)||p->breakpoint_absolute_tolerance<0||!isfinite(p->compact_relative_tolerance)||p->compact_relative_tolerance<=0||!isfinite(p->compact_absolute_tolerance)||p->compact_absolute_tolerance<0||p->step_limit>1||p->trunc_dont_cut>1)return -3;
 breaks[1]=h[n-1].t;
 m.gen.GENinstances=(GENinstance*)&i;m.LTRAspecialCase=p->resistance>0?LTRA_MOD_RLC:LTRA_MOD_LC;m.LTRAinduct=p->inductance;m.LTRAcapac=p->capacitance;m.LTRAresist=p->resistance;m.LTRAlength=p->length;m.LTRAhowToInterp=LTRA_MOD_QUADINTERP;m.LTRAtruncDontCut=p->trunc_dont_cut;m.LTRAreltol=p->breakpoint_relative_tolerance;m.LTRAabstol=p->breakpoint_absolute_tolerance;m.LTRAstLineReltol=p->compact_relative_tolerance;m.LTRAstLineAbstol=p->compact_absolute_tolerance;m.LTRAstepLimit=p->step_limit?LTRA_MOD_STEPLIMIT:LTRA_MOD_NOSTEPLIMIT;
 i.LTRAbrEq1=4;i.LTRAbrEq2=5;c.CKTtimePoints=times;c.CKTtimeListSize=n;c.CKTsizeIncr=100;c.CKTrhsOld=old;c.CKTrhs=s->b;c.CKTreltol=1e-3;c.CKTabstol=1e-12;c.CKTvoltTol=1e-6;c.CKTminBreak=1e-15;c.CKTtryToCompact=0;
 memset(s,0,sizeof(*s));wire(&i,s->a);s->breakpoint=HUGE_VAL;c.CKTbreaks=breaks;rc=LTRAtemp((GENmodel*)&m,&c);s->delay=m.LTRAtd;
 /* Pinned ltratrun.c caps STEPLIMIT at delay, and RLC default at maxSafeStep. */
 s->maximum_step=p->step_limit?m.LTRAtd:HUGE_VAL;if(p->resistance>0&&!p->trunc_dont_cut)s->maximum_step=fmin(s->maximum_step,m.LTRAmaxSafeStep);
 if(!isfinite(m.LTRAtd)||m.LTRAtd<=0||!isfinite(m.LTRAadmit)||!isfinite(m.LTRAattenuation))return -3;
 if(t-h[n-1].t>s->maximum_step){return -2;}
 for(k=1;k<n;k++)if(h[k].t-h[k-1].t>s->maximum_step)return -2;
 times=calloc((size_t)n,sizeof(double));if(!times)return -4;c.CKTtimePoints=times;
 for(k=0;k<n;k++){
  c.CKTtime=h[k].t;c.CKTtimeIndex=k;times[k]=h[k].t;memcpy(old,h[k].v,sizeof(old));c.CKTmode=k?MODEINITPRED:MODEINITTRAN;
  /* Initial DC sample is accepted before the first positive-time load. */
  if(k){c.CKTtimeIndex=k-1;c.CKTmode=k==1?MODEINITTRAN:MODEINITPRED;memcpy(old,h[0].v,sizeof(old));memset(s->a,0,sizeof(s->a));memset(s->b,0,sizeof(s->b));rc=LTRAload((GENmodel*)&m,&c);if(rc)break;c.CKTtimeIndex=k;c.CKTmode=MODEINITPRED;memcpy(old,h[k].v,sizeof(old));}
  rc=LTRAaccept(&c,(GENmodel*)&m);if(rc)break;
 }
 if(!rc){c.CKTtime=t;c.CKTtimeIndex=n-1;c.CKTmode=n==1?MODEINITTRAN:MODEINITPRED;memset(s->a,0,sizeof(s->a));memset(s->b,0,sizeof(s->b));rc=LTRAload((GENmodel*)&m,&c);}
 s->breakpoint=breaks[0];free(m.LTRAh1dashCoeffs);free(m.LTRAh2Coeffs);free(m.LTRAh3dashCoeffs);free(i.LTRAv1);free(i.LTRAv2);free(i.LTRAi1);free(i.LTRAi2);free(times);return rc;
}

/* Pure preprocessing: the controller obtains caps before choosing a trial. */
__declspec(dllexport) int spice_ltra_limits(const Parameters *p,Limits *out){
 LTRAmodel m={0}; CKTcircuit c={0};
 if(!p||!out||!isfinite(p->resistance)||p->resistance<0||!isfinite(p->inductance)||p->inductance<=0||!isfinite(p->capacitance)||p->capacitance<=0||p->conductance!=0||!isfinite(p->length)||p->length<=0)return -3;
 if(!isfinite(p->breakpoint_relative_tolerance)||p->breakpoint_relative_tolerance<0||!isfinite(p->breakpoint_absolute_tolerance)||p->breakpoint_absolute_tolerance<0||!isfinite(p->compact_relative_tolerance)||p->compact_relative_tolerance<=0||!isfinite(p->compact_absolute_tolerance)||p->compact_absolute_tolerance<0||p->step_limit>1||p->trunc_dont_cut>1)return -3;
 m.LTRAspecialCase=p->resistance>0?LTRA_MOD_RLC:LTRA_MOD_LC;m.LTRAinduct=p->inductance;m.LTRAcapac=p->capacitance;m.LTRAresist=p->resistance;m.LTRAlength=p->length;m.LTRAhowToInterp=LTRA_MOD_QUADINTERP;m.LTRAtruncDontCut=p->trunc_dont_cut;m.LTRAreltol=p->breakpoint_relative_tolerance;m.LTRAabstol=p->breakpoint_absolute_tolerance;m.LTRAstLineReltol=p->compact_relative_tolerance;m.LTRAstLineAbstol=p->compact_absolute_tolerance;m.LTRAstepLimit=p->step_limit?LTRA_MOD_STEPLIMIT:LTRA_MOD_NOSTEPLIMIT;
 int rc=LTRAtemp((GENmodel*)&m,&c);if(rc)return rc;
 out->delay=m.LTRAtd;out->maximum_step=p->step_limit?m.LTRAtd:HUGE_VAL;
 if(p->resistance>0&&!p->trunc_dont_cut)out->maximum_step=fmin(out->maximum_step,m.LTRAmaxSafeStep);
 return !isfinite(out->delay)||out->delay<=0||isnan(out->maximum_step)||out->maximum_step<=0?-3:0;
}
__declspec(dllexport) unsigned spice_ltra_abi_version(void){return SPICE_LTRA_ABI_VERSION;}
