#include <windows.h>
#include <stdio.h>
#include <math.h>
#include <assert.h>
#include "cache.c"
/* All public operations below are loaded from the built DLL, so differential
 * calls exercise its real export table and lifetime boundary. White-box capacity
 * checks intentionally use the matching frozen C definitions above. */
static void *(*loaded_create)(const Parameters*);
static int (*loaded_evaluate)(void*,const Sample*,int,double,Stamp*);
static void (*loaded_free)(void*);
static int (*loaded_allocation)(void*,Allocation*);
#define spice_ltra_context_create loaded_create
#define spice_ltra_context_evaluate loaded_evaluate
#define spice_ltra_context_free loaded_free
#define spice_ltra_context_allocation loaded_allocation
typedef int (*Reference)(const Parameters*,const Sample*,int,double,Stamp*);
static Reference reference;
static int checks,allocation_checks;
/* Independent allocation identity inspects the owned buffer capacities, including
 * both slots and events. It catches omitted buffers even at small logical n. */
static uint64_t expected_state_bytes(const State *s){if(!s)return 0;uint64_t b=sizeof(State);
 const double *coeff[]={s->m.LTRAh1dashCoeffs,s->m.LTRAh2Coeffs,s->m.LTRAh3dashCoeffs};
 const double *history[]={s->i.LTRAv1,s->i.LTRAv2,s->i.LTRAi1,s->i.LTRAi2};
 for(int k=0;k<3;k++)if(coeff[k])b+=8ull*s->m.LTRAmodelListSize;
 for(int k=0;k<4;k++)if(history[k])b+=8ull*s->i.LTRAinstListSize;
 if(s->times)b+=8ull*s->capacity;if(s->samples)b+=56ull*s->capacity;if(s->events)b+=8ull*s->ecap;return b;
}
static void allocation_check(Context *c){Allocation a;assert(!spice_ltra_context_allocation(c,&a));
 assert(a.retained_bytes==sizeof(Context)+expected_state_bytes(c->slot[0])+expected_state_bytes(c->slot[1])+expected_state_bytes(c->candidate));
 assert(a.retained_samples==(uint64_t)(c->slot[0]?c->slot[0]->n:0)+(uint64_t)(c->slot[1]?c->slot[1]->n:0));
 assert(a.peak_bytes>=a.retained_bytes);allocation_checks++;
}
static void compare(Context *c,const Sample *h,int n,double t){Stamp a,b;Allocation before,after;assert(!spice_ltra_context_allocation(c,&before));
 uint64_t candidate_before=expected_state_bytes(c->candidate);
 int exact_before=0;for(int k=0;k<2;k++)if(c->slot[k]&&c->slot[k]->n==n&&!memcmp(c->slot[k]->samples,h,n*sizeof(Sample)))exact_before=1;
 int x=reference(&c->p,h,n,t,&a),y=spice_ltra_context_evaluate(c,h,n,t,&b);
 if(x!=y||(x==0&&memcmp(&a,&b,sizeof(a)))){fprintf(stderr,"DIFFER n=%d t=%.17g rc=%d/%d R=%g controls=%g/%g\n",n,t,x,y,c->p.resistance,c->p.breakpoint_relative_tolerance,c->p.breakpoint_absolute_tolerance);for(int k=0;k<45;k++)if(((double*)&a)[k]!=((double*)&b)[k])fprintf(stderr," field%d %.17g %.17g\n",k,((double*)&a)[k],((double*)&b)[k]);exit(2);}checks++;allocation_check(c);
 assert(!spice_ltra_context_allocation(c,&after));
 if(!y){const State *selected=NULL;for(int k=0;k<2;k++)if(c->slot[k]&&c->slot[k]->n==n&&!memcmp(c->slot[k]->samples,h,n*sizeof(Sample)))selected=c->slot[k];assert(selected);
  uint64_t owned=expected_state_bytes(selected),expected=before.peak_bytes;
  if(!exact_before&&before.retained_bytes-candidate_before+owned>expected)expected=before.retained_bytes-candidate_before+owned;
  if(after.retained_bytes>expected)expected=after.retained_bytes;
  assert(after.peak_bytes==expected);
 }else assert(!memcmp(&before,&after,sizeof(before)));
}
static double seconds(void){LARGE_INTEGER q,f;QueryPerformanceCounter(&q);QueryPerformanceFrequency(&f);return (double)q.QuadPart/f.QuadPart;}
static void samples(Sample *h,int n,double dt){memset(h,0,n*sizeof(*h));for(int k=0;k<n;k++){h[k].t=k*dt;h[k].v[0]=.2+.1*sin(k*.11);h[k].v[2]=.2+.07*sin(k*.11-.5);h[k].v[4]=.001*cos(k*.13);h[k].v[5]=-.001*cos(k*.13);}}
int main(void){HMODULE dll=LoadLibraryA("./spice_ltra_history.dll");assert(dll);
 loaded_create=(void*(*)(const Parameters*))GetProcAddress(dll,"spice_ltra_context_create");
 loaded_evaluate=(int(*)(void*,const Sample*,int,double,Stamp*))GetProcAddress(dll,"spice_ltra_context_evaluate");
 loaded_free=(void(*)(void*))GetProcAddress(dll,"spice_ltra_context_free");
 loaded_allocation=(int(*)(void*,Allocation*))GetProcAddress(dll,"spice_ltra_context_allocation");
 assert(loaded_create&&loaded_evaluate&&loaded_free&&loaded_allocation);
 assert(((unsigned(*)(void))GetProcAddress(dll,"spice_ltra_abi_version"))()==0x00030000u);
 reference=(Reference)GetProcAddress(dll,"spice_ltra_evaluate");assert(reference);
 Sample h[1000],fine[1001];
 /* A successfully evaluated endpoint may become accepted only when the caller
  * explicitly supplies that exact complete prefix and time on a later call. */
 { Parameters p={10,2.5e-7,1e-10,0,1,1,0,1e-3,1e-12,1,0};
   Context *c=spice_ltra_context_create(&p);double dt=fmin(c->limits.maximum_step*.125,2.5e-10);
   samples(h,3,dt);compare(c,h,1,dt);State *loaded=c->candidate;assert(loaded);
   compare(c,h,2,2*dt);assert(c->slot[0]==loaded||c->slot[1]==loaded);
   spice_ltra_context_free(c);
 }
 /* Wrong-time candidate must not become an accepted owner. Poison a cached
  * local constant so an illegal promotion has observable constitutive effects;
  * allocation-address reuse cannot mask this negative ownership witness. */
 { Parameters p={10,2.5e-7,1e-10,0,1,1,0,1e-3,1e-12,1,0};
   Context *c=spice_ltra_context_create(&p);double dt=fmin(c->limits.maximum_step*.125,2.5e-10);
   samples(h,3,dt);compare(c,h,1,1.5*dt);assert(c->candidate);
   c->candidate->m.LTRAadmit*=2;
   compare(c,h,2,2*dt);spice_ltra_context_free(c);
 }
 for(int loss=0;loss<2;loss++)for(int control=0;control<4;control++){
 Parameters p={loss?10:0,2.5e-7,1e-10,0,1,control&1?.1:1,control&1?0:1,1e-3,control&2?1e-14:1e-12,control&2?0:1,control&2?1:0};Context *c=spice_ltra_context_create(&p);assert(c);double dt=fmin(c->limits.maximum_step*.125,2.5e-10);samples(h,801,dt);
 for(int n=1;n<=400;n++){
 compare(c,h,n,n*dt);compare(c,h,n,(n-.5)*dt);compare(c,h,n,n*dt); // repeated/rejected candidates
 memcpy(fine,h,n*sizeof(Sample));fine[n]=h[n];fine[n].t=(n-.5)*dt;compare(c,fine,n+1,n*dt); // temporary accepted midpoint branch
 compare(c,h,n,n*dt); // parent restoration
 if(n>2&&n%17==0){compare(c,h,n/2,(n/2+.25)*dt);compare(c,h,n,n*dt);}
 if(n%29==0){fine[n-1].v[3]=.001;compare(c,fine,n,n*dt);compare(c,h,n,n*dt);}
 }
 // malformed and negative inputs preserve the cache
 compare(c,h,400,h[399].t);compare(c,h,400,NAN);double saved=h[33].v[0];h[33].v[0]=NAN;compare(c,h,400,400*dt);h[33].v[0]=saved;compare(c,h,400,400*dt);
 spice_ltra_context_free(c);
 }
 assert(spice_ltra_context_allocation(NULL,NULL)==-1);spice_ltra_context_free(NULL);
 printf("PASS bitwise differential checks=%d; all 45 doubles (36A+6RHS+event+delay+maxstep) and status\n",checks);
 // Independent physical matched-line state sequence, then compare every stamp.
 for(int loss=0;loss<2;loss++){Parameters p={loss?10:0,2.5e-7,1e-10,0,1,1,0,1e-3,1e-12,1,0};Context *c=spice_ltra_context_create(&p);memset(h,0,sizeof(h));double dt=fmin(c->limits.maximum_step*.125,2.5e-10);
 for(int n=1;n<=400;n++){Stamp a;double t=n*dt;compare(c,h,n,t);assert(!spice_ltra_context_evaluate(c,h,n,t,&a));double v1=(1.-50*a.b[4]/a.a[4][4])/(1.-50*a.a[4][0]/a.a[4][4]);double v2=a.b[5]/(a.a[5][2]-a.a[5][5]/50);assert(isfinite(v1)&&isfinite(v2));h[n].t=t;h[n].v[0]=v1;h[n].v[2]=v2;h[n].v[4]=(1-v1)/50;h[n].v[5]=-v2/50;}
 spice_ltra_context_free(c);}
 printf("PASS matched LC/RLC physical sequence 800 points; total comparisons=%d\n",checks);
 for(int loss=0;loss<2;loss++)for(int count=100;count<=400;count*=2)for(int path=0;path<2;path++){
 Parameters p={loss?10:0,2.5e-7,1e-10,0,1,1,0,1e-3,1e-12,1,0};Limits lim;spice_ltra_limits(&p,&lim);double dt=fmin(lim.maximum_step*.125,2.5e-10);samples(h,count+1,dt);double elapsed[2];
 for(int method=0;method<2;method++){Context *c=method?spice_ltra_context_create(&p):NULL;Stamp out;double start=seconds();for(int n=1;n<=count;n++){
 #define EVAL(H,N,T) do {int r=method?spice_ltra_context_evaluate(c,H,N,T,&out):reference(&p,H,N,T,&out);assert(!r);}while(0)
 EVAL(h,n,n*dt);
 if(path){EVAL(h,n,(n-.5)*dt);memcpy(fine,h,n*sizeof(Sample));fine[n]=h[n];fine[n].t=(n-.5)*dt;EVAL(fine,n+1,n*dt);}
 }
 elapsed[method]=seconds()-start;spice_ltra_context_free(c);}
 printf("BENCH %s points=%d path=%s stateless_s=%.9f cache_s=%.9f ratio=%.3f\n",loss?"RLC":"LC",count,path?"coarse-half-fine":"fixed",elapsed[0],elapsed[1],elapsed[0]/elapsed[1]);fflush(stdout);
 }
 printf("PASS capacity/retained/sample/peak accounting checks=%d; exact construction-before-eviction and candidate peaks; malformed calls preserve counters\n",allocation_checks);FreeLibrary(dll);return 0;}
