#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <float.h>
#include "ltra_abi.h"
void *spice_ltra_context_create(const Parameters*);
void spice_ltra_context_free(void*);
int spice_ltra_context_evaluate(void*,const Sample*,int,double,Stamp*);
int spice_ltra_limits(const Parameters*,Limits*);
/* Independent analytic kernel, using the convergent I1(x)/x series rather
 * than ngspice's Bessel implementation or piecewise kernel coefficients. */
static double kernel(double s,double delay,double beta){
 double x2=beta*beta*(s-delay)*(s+delay),term=.5,sum=.5;
 for(int k=1;k<100;k++){term*=x2/(4.0*k*(k+1));sum+=term;if(fabs(term)<DBL_EPSILON*fabs(sum))break;}
 return beta*beta*delay*exp(-beta*s)*sum;
}
static double integrand(double s,double time,double delay,double beta,double slope){return kernel(s,delay,beta)*slope*(time-s);}
static double reference(double time,double delay,double beta,double slope,int n){
 double h=(time-delay)/n;
 double sum=integrand(delay,time,delay,beta,slope)+integrand(time,time,delay,beta,slope);
 for(int k=1;k<n;k++)sum+=(k%2?4.:2.)*integrand(delay+k*h,time,delay,beta,slope);
 return -(exp(-beta*delay)*slope*(time-delay)+sum*h/3.);
}
/* A constitutive-operator test with explicitly authored zero voltages and a
 * linear entering-current history. It is not a full circuit simulation. */
/* The self-end response to a voltage ramp is known in closed form. Inserting
 * collinear ULP-spaced samples may make one rounded coefficient exactly zero;
 * zero chopping tolerance must not discard nonzero older history after it. */
static double ramp_reference(double time,double beta,double admit,double slope){
 double z=beta*time,z2=z*z/4.,term0=1.,term1=z/2.,sum0=1.,sum1=term1;
 for(int k=1;k<100;k++){
  term0*=z2/(k*k);term1*=z2/(k*(k+1));sum0+=term0;sum1+=term1;
  if(fabs(term0)+fabs(term1)<DBL_EPSILON*(fabs(sum0)+fabs(sum1)))break;
 }
 return admit*slope*time*exp(-z)*(sum0+sum1);
}
static int collinear_ramp(const Parameters *p,const Limits *limits){
 double dt=fmin(limits->delay/16.,limits->maximum_step/2.),time=64*dt,slope=1e6;
 double expected=ramp_reference(time,p->resistance/(2*p->inductance),sqrt(p->capacitance/p->inductance),slope);
 int failed=0;double remote_baseline=0;
 for(int clustered=0;clustered<=1;clustered++){
  Sample h[80]={0};int n=0;
  for(int k=0;k<64;k++){
   h[n].t=k*dt;h[n].v[0]=slope*h[n].t;n++;
   if(clustered&&k==32){double t=k*dt;for(int j=0;j<8;j++){t=nextafter(t,HUGE_VAL);h[n].t=t;h[n].v[0]=slope*t;n++;}}
  }
  void *ctx=spice_ltra_context_create(p);if(!ctx)return 1;Stamp s;
  if(spice_ltra_context_evaluate(ctx,h,n,time,&s))return 1;
  double b1=s.b[4]-s.a[4][0]*slope*time,b2=s.b[5]-s.a[5][0]*slope*time;
  double det=s.a[4][4]*s.a[5][5]-s.a[4][5]*s.a[5][4];
  double actual=(b1*s.a[5][5]-s.a[4][5]*b2)/det;
  printf("collinear_cluster=%d records=%d current1_A=%.17g analytic_A=%.17g absolute_error_A=%.17g\n",clustered,n,actual,expected,fabs(actual-expected));
  double remote=(s.a[4][4]*b2-s.a[5][4]*b1)/det;
  printf("remote_voltage_cluster=%d current2_A=%.17g\n",clustered,remote);
  if(!isfinite(actual)||fabs(actual-expected)>1e-12)failed=1;
  if(!clustered)remote_baseline=remote;
  else if(fabs(remote-remote_baseline)>1e-12)failed=1;
  spice_ltra_context_free(ctx);
 }
 return failed;
}
/* Independent current forcing exercises the delayed H2 tail, separately from
 * the voltage forcing's local H1 and remote H3 contributions. */
static int current_ramp(const Parameters *p,const Limits *limits){
 double dt=fmin(limits->delay/64.,limits->maximum_step/4.),time=256*dt,slope=1e6,base=0.;
 double expected=reference(time,limits->delay,p->resistance/(2*p->inductance),slope,16384);
 int failed=0;
 for(int clustered=0;clustered<=2;clustered++){
  Sample h[280]={0};int n=0;
  for(int k=0;k<256;k++){
   h[n].t=k*dt;h[n].v[4]=slope*h[n].t;n++;
   if(clustered&&k==(clustered==1?128:32)){double t=k*dt;for(int j=0;j<8;j++){t=nextafter(t,HUGE_VAL);h[n].t=t;h[n].v[4]=slope*t;n++;}}
  }
  void *ctx=spice_ltra_context_create(p);if(!ctx)return 1;Stamp s;
  if(spice_ltra_context_evaluate(ctx,h,n,time,&s))return 1;
  double det=s.a[4][4]*s.a[5][5]-s.a[4][5]*s.a[5][4];
  double actual=(s.a[4][4]*s.b[5]-s.a[5][4]*s.b[4])/det;
  printf("current_forcing_cluster=%d current2_A=%.17g independent_A=%.17g absolute_error_A=%.17g\n",clustered,actual,expected,fabs(actual-expected));
  if(!isfinite(actual)||fabs(actual-expected)>1e-8)failed=1;
  if(!clustered)base=actual;else if(fabs(actual-base)>1e-12)failed=1;
  spice_ltra_context_free(ctx);
 }
 return failed;
}
int main(void){
 Parameters p={12.45,8.972e-9,.468e-12,0,16,1,1,.001,1e-14,1,0};Limits limits;
 if(spice_ltra_limits(&p,&limits))return 90;
 double beta=p.resistance/(2*p.inductance),slope=1e6;int failed=0;
 for(int subdivisions=32;subdivisions<=256;subdivisions*=2){
  double dt=limits.delay/subdivisions,knot=(subdivisions/4)*dt,event=knot+limits.delay;
  if(2*dt>limits.maximum_step)return 91;
  Sample *h=calloc(2*subdivisions,sizeof(*h));int n=0;
  for(int k=0;k<2*subdivisions;k++){
   double time=k*dt;if(time>=event)break;
   if(k==subdivisions/4+1)continue; /* nonuniform interval at the knot */
   h[n].t=time;h[n].v[4]=slope*time;n++;
  }
  void *ctx=spice_ltra_context_create(&p);if(!ctx)return 92;
  double lo=HUGE_VAL,hi=-HUGE_VAL,center=0;
  for(int offset=-4;offset<=4;offset++){
   double time=event;for(int k=0;k<abs(offset);k++)time=nextafter(time,offset<0?-HUGE_VAL:HUGE_VAL);
   Stamp s;int rc=spice_ltra_context_evaluate(ctx,h,n,time,&s);if(rc)return 93;
   double det=s.a[4][4]*s.a[5][5]-s.a[4][5]*s.a[5][4];
   double i2=(s.a[4][4]*s.b[5]-s.a[5][4]*s.b[4])/det;
   if(!isfinite(i2))return 94;if(i2<lo)lo=i2;if(i2>hi)hi=i2;if(offset==0)center=i2;
  }
  double a=reference(event,limits.delay,beta,slope,8192),b=reference(event,limits.delay,beta,slope,16384);
  printf("subdivisions=%d records=%d continuity_A=%.17g center_A=%.17g reference_A=%.17g absolute_error_A=%.17g quadrature_refinement_A=%.17g\n",subdivisions,n,hi-lo,center,b,fabs(center-b),fabs(a-b));
  if(hi-lo>1e-9||fabs(a-b)>1e-14||(subdivisions==256&&fabs(center-b)>1e-10))failed=1;
  spice_ltra_context_free(ctx);free(h);
 }
 failed|=collinear_ramp(&p,&limits);
 failed|=current_ramp(&p,&limits);
 return failed?3:0;
}