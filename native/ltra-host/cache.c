/* Explicit context prototype: caller owns acceptance and serializes each handle.
 * Two accepted-prefix slots retain a parent while its midpoint branch is explored.
 * Every trial loads a deep clone, so rejected candidates cannot publish model state.
 */
#include "provider.c"
typedef struct State {
 CKTcircuit c; LTRAmodel m; LTRAinstance i; Stamp stamp;
 double old[6],breaks[2],*events; int nevents,ecap,n,capacity;
 double *times; Sample *samples;
} State;
typedef struct { Parameters p; Limits limits; State *slot[2],*candidate; uint64_t peak_bytes; } Context;
int CKTsetBreak(CKTcircuit *c,double t){
 if(c->CKTbreakSize==-713){State *s=(State*)c;
  if(s->nevents==s->ecap){if(s->ecap>INT_MAX/2)abort();s->ecap=s->ecap?2*s->ecap:32;s->events=trealloc(s->events,(size_t)s->ecap*sizeof(double));}
  s->events[s->nevents++]=t;
 }
 if(t>c->CKTbreaks[1]&&t<c->CKTbreaks[0])c->CKTbreaks[0]=t;return 0;
}
static void repoint(State *s){
 s->m.gen.GENinstances=(GENinstance*)&s->i;s->m.gen.GENnextModel=NULL;
 s->i.gen.GENmodPtr=(GENmodel*)&s->m;s->i.gen.GENnextInstance=NULL;
 s->c.CKTtimePoints=s->times;s->c.CKTrhsOld=s->old;s->c.CKTrhs=s->stamp.b;s->c.CKTbreaks=s->breaks;
 wire(&s->i,s->stamp.a);
}
static void destroy(State *s){if(!s)return;
 free(s->m.LTRAh1dashCoeffs);free(s->m.LTRAh2Coeffs);free(s->m.LTRAh3dashCoeffs);
 free(s->i.LTRAv1);free(s->i.LTRAv2);free(s->i.LTRAi1);free(s->i.LTRAi2);
 free(s->events);free(s->times);free(s->samples);free(s);
}
/* Requested owned storage: capacities, not logical sample count. Allocator
 * metadata/realloc internals are outside this public accounting scope. */
static uint64_t state_bytes(const State *s){if(!s)return 0;
 uint64_t bytes=sizeof(*s);
 bytes+=(uint64_t)s->m.LTRAmodelListSize*sizeof(double)*((s->m.LTRAh1dashCoeffs!=NULL)+(s->m.LTRAh2Coeffs!=NULL)+(s->m.LTRAh3dashCoeffs!=NULL));
 bytes+=(uint64_t)s->i.LTRAinstListSize*sizeof(double)*((s->i.LTRAv1!=NULL)+(s->i.LTRAv2!=NULL)+(s->i.LTRAi1!=NULL)+(s->i.LTRAi2!=NULL));
 if(s->times)bytes+=(uint64_t)s->capacity*sizeof(double);
 if(s->samples)bytes+=(uint64_t)s->capacity*sizeof(Sample);
 if(s->events)bytes+=(uint64_t)s->ecap*sizeof(double);
 return bytes;
}
static uint64_t retained_bytes(const Context *q){return sizeof(*q)+state_bytes(q->slot[0])+state_bytes(q->slot[1])+state_bytes(q->candidate);}
/* Extra is an owned temporary not yet stored in either prefix slot. At most
 * three full States are live: two retained plus construction OR candidate. */
static void observe_peak(Context *q,const State *extra){uint64_t b=retained_bytes(q)+state_bytes(extra);if(b>q->peak_bytes)q->peak_bytes=b;}
static double *dup_d(const double *p,int n){if(!p)return NULL;double *q=tmalloc(n*sizeof(double));memcpy(q,p,n*sizeof(double));return q;}
static State *clone(const State *a){State *s=tmalloc(sizeof(*s));memcpy(s,a,sizeof(*s));
 s->m.LTRAh1dashCoeffs=dup_d(a->m.LTRAh1dashCoeffs,a->m.LTRAmodelListSize);
 s->m.LTRAh2Coeffs=dup_d(a->m.LTRAh2Coeffs,a->m.LTRAmodelListSize);
 s->m.LTRAh3dashCoeffs=dup_d(a->m.LTRAh3dashCoeffs,a->m.LTRAmodelListSize);
 s->i.LTRAv1=dup_d(a->i.LTRAv1,a->i.LTRAinstListSize);s->i.LTRAv2=dup_d(a->i.LTRAv2,a->i.LTRAinstListSize);
 s->i.LTRAi1=dup_d(a->i.LTRAi1,a->i.LTRAinstListSize);s->i.LTRAi2=dup_d(a->i.LTRAi2,a->i.LTRAinstListSize);
 s->times=dup_d(a->times,a->capacity);s->events=dup_d(a->events,a->ecap);
 s->samples=tmalloc(a->capacity*sizeof(Sample));memcpy(s->samples,a->samples,a->n*sizeof(Sample));repoint(s);return s;
}
static State *initial(const Parameters *p){State *s=tmalloc(sizeof(*s));
 LTRAinstance i={.LTRAposNode1=0,.LTRAnegNode1=1,.LTRAposNode2=2,.LTRAnegNode2=3};memcpy(&s->i,&i,sizeof(i));
 LTRAmodel *m=&s->m;CKTcircuit *c=&s->c;
 m->LTRAspecialCase=p->resistance>0?LTRA_MOD_RLC:LTRA_MOD_LC;m->LTRAinduct=p->inductance;m->LTRAcapac=p->capacitance;m->LTRAresist=p->resistance;m->LTRAlength=p->length;m->LTRAhowToInterp=LTRA_MOD_QUADINTERP;m->LTRAtruncDontCut=p->trunc_dont_cut;m->LTRAreltol=p->breakpoint_relative_tolerance;m->LTRAabstol=p->breakpoint_absolute_tolerance;m->LTRAstLineReltol=p->compact_relative_tolerance;m->LTRAstLineAbstol=p->compact_absolute_tolerance;m->LTRAstepLimit=p->step_limit?LTRA_MOD_STEPLIMIT:LTRA_MOD_NOSTEPLIMIT;
 s->i.LTRAbrEq1=4;s->i.LTRAbrEq2=5;c->CKTsizeIncr=100;c->CKTreltol=1e-3;c->CKTabstol=1e-12;c->CKTvoltTol=1e-6;c->CKTminBreak=1e-15;c->CKTbreakSize=-713;s->breaks[0]=HUGE_VAL;
 repoint(s);LTRAtemp((GENmodel*)m,c);return s;
}
/* Prefix identity compares all seven binary64 fields. No approximate matching. */
static int matches(State *s,const Sample *h,int n){return s&&s->n<=n&&!memcmp(s->samples,h,s->n*sizeof(Sample));}
static int append(State *s,const Sample *h,int n,int loaded_first){
 if(n>s->capacity){s->capacity=n+100;s->times=trealloc(s->times,s->capacity*sizeof(double));s->samples=trealloc(s->samples,s->capacity*sizeof(Sample));repoint(s);}
 s->c.CKTtimeListSize=n;
 for(int k=s->n;k<n;k++){
  s->c.CKTtime=h[k].t;s->times[k]=h[k].t;s->c.CKTtimeIndex=k;s->c.CKTmode=k?MODEINITPRED:MODEINITTRAN;memcpy(s->old,h[k].v,sizeof(s->old));
  if(k){if(!loaded_first){s->c.CKTtimeIndex=k-1;s->c.CKTmode=k==1?MODEINITTRAN:MODEINITPRED;memcpy(s->old,h[0].v,sizeof(s->old));memset(&s->stamp,0,sizeof(s->stamp));int rc=LTRAload((GENmodel*)&s->m,&s->c);if(rc)return rc;}s->c.CKTtimeIndex=k;s->c.CKTmode=MODEINITPRED;memcpy(s->old,h[k].v,sizeof(s->old));}
  int rc=LTRAaccept(&s->c,(GENmodel*)&s->m);if(rc)return rc;s->samples[k]=h[k];s->n=k+1;
  loaded_first=0;
 }
 return 0;
}
__declspec(dllexport) void *spice_ltra_context_create(const Parameters *p){Limits l;if(spice_ltra_limits(p,&l))return NULL;Context *q=tmalloc(sizeof(*q));q->p=*p;q->limits=l;State *s=initial(p);if(!isfinite(s->m.LTRAadmit)||!isfinite(s->m.LTRAattenuation)){destroy(s);free(q);return NULL;}observe_peak(q,s);destroy(s);return q;}
__declspec(dllexport) void spice_ltra_context_free(void *handle){Context *q=handle;if(!q)return;destroy(q->slot[0]);destroy(q->slot[1]);destroy(q->candidate);free(q);}
__declspec(dllexport) int spice_ltra_context_evaluate(void *handle,const Sample *h,int n,double t,Stamp *out){
 Context *q=handle;if(!q||!out||!h||n<1||n>INT_MAX-100||h[0].t!=0||!isfinite(t)||t<=h[n-1].t)return -1;
 for(int k=0;k<n;k++){if(!isfinite(h[k].t)||(k&&h[k].t<=h[k-1].t))return -1;for(int j=0;j<6;j++)if(!isfinite(h[k].v[j]))return -1;}
 if(t-h[n-1].t>q->limits.maximum_step)return -2;for(int k=1;k<n;k++)if(h[k].t-h[k-1].t>q->limits.maximum_step)return -2;
 int best=-1;for(int k=0;k<2;k++)if(matches(q->slot[k],h,n)&&(best<0||q->slot[k]->n>q->slot[best]->n))best=k;
 /* A successful unaccepted load is never solver history. Promote it only
  * after the caller supplies precisely its next time and complete parent.
  * LTRAload reads CKTrhsOld only in MODEINITTRAN; both first loads use h[0].
  * Later loads depend on accepted history, not the not-yet-solved endpoint.
  * Remove any unrelated candidate before allocating construction scratch,
  * retaining the existing maximum of three simultaneous full States. */
 State *loaded=q->candidate;q->candidate=NULL;
 int reuse=loaded&&best>=0&&q->slot[best]->n<n&&loaded->n==n-1&&matches(loaded,h,n)&&!memcmp(&loaded->c.CKTtime,&h[n-1].t,sizeof(double));
 if(!reuse){destroy(loaded);loaded=NULL;}
 State *s;int dest;
 if(best>=0&&q->slot[best]->n==n){s=q->slot[best];}
 else {
  s=reuse?loaded:best<0?initial(&q->p):clone(q->slot[best]);dest=best<0?0:1-best;
  int rc=append(s,h,n,reuse);observe_peak(q,s);if(rc){destroy(s);return rc;}destroy(q->slot[dest]);q->slot[dest]=s;
 }
 State *trial=clone(s);memset(&trial->stamp,0,sizeof(trial->stamp));trial->c.CKTtime=t;trial->c.CKTtimeIndex=n-1;trial->c.CKTmode=n==1?MODEINITTRAN:MODEINITPRED;
 /* Reference always supplies the DC vector to replay loads; its final candidate
  * supplies the latest accepted vector. Preserve that exact convention. */
 memcpy(trial->old,h[n-1].v,sizeof(trial->old));int rc=LTRAload((GENmodel*)&trial->m,&trial->c);
 trial->stamp.delay=q->limits.delay;trial->stamp.maximum_step=q->limits.maximum_step;trial->stamp.breakpoint=HUGE_VAL;
 for(int k=0;k<trial->nevents;k++)if(trial->events[k]>h[n-1].t&&trial->events[k]<trial->stamp.breakpoint)trial->stamp.breakpoint=trial->events[k];
 *out=trial->stamp;observe_peak(q,trial);if(rc)destroy(trial);else q->candidate=trial;return rc;
}


/* No caller ownership transfer; query is side-effect free and must be serialized
 * with evaluation/free on the same handle. Bytes include the unaccepted candidate;
 * retained_samples keeps the ABI3 meaning: records in the two accepted slots. */
__declspec(dllexport) int spice_ltra_context_allocation(void *handle,Allocation *out){
 Context *q=handle;if(!q||!out)return -1;
 out->retained_bytes=retained_bytes(q);out->peak_bytes=q->peak_bytes;
 out->retained_samples=(uint64_t)(q->slot[0]?q->slot[0]->n:0)+(uint64_t)(q->slot[1]?q->slot[1]->n:0);return 0;
}
