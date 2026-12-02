#include "cache.c"
static int evaluate(const Sample *h,int n,double t,int lossy,Stamp *s){Parameters p={lossy?10:0,2.5e-7,1e-10,0,1,1,1,1e-3,1e-12,1,0};return spice_ltra_evaluate(&p,h,n,t,s);}
int main(void){Sample h[512]={0};Stamp a,b,rejected;int checks=0;h[0].v[0]=.2;h[0].v[2]=.2;
 for(int loss=0;loss<2;loss++){
  for(int n=1;n<=300;n++){
   if(n>1){h[n-1].t=(n-1)*2.5e-10;h[n-1].v[0]=.2+.1*sin(n*.11);h[n-1].v[2]=.2+.07*sin(n*.11-.5);h[n-1].v[4]=.001*cos(n*.13);h[n-1].v[5]=-.001*cos(n*.13);}
   double t=n*2.5e-10;assert(evaluate(h,n,t,loss,&a)==0);assert(evaluate(h,n,t,loss,&b)==0);assert(memcmp(&a,&b,sizeof(a))==0);checks++;
   assert(evaluate(h,n,t+1e-10,loss,&rejected)==0);assert(evaluate(h,n,t,loss,&b)==0);assert(memcmp(&a,&b,sizeof(a))==0);checks++;
   for(int r=0;r<6;r++){assert(isfinite(a.b[r]));for(int col=0;col<6;col++)assert(isfinite(a.a[r][col]));}checks++;
   assert(a.a[0][4]==1&&a.a[1][4]==-1&&a.a[2][5]==1&&a.a[3][5]==-1);checks++;
  }
 }
 assert(evaluate(h,300,h[299].t+6e-9,1,&a)==-2);checks++;assert(evaluate(h,300,h[299].t,1,&a)==-1);checks++;
  /* Independent matched lossless-line solution: Z0=50 ohm, delay=5 ns.
  * A unit source with 50 ohm source/load resistance launches 0.5 V.
  * The receiving voltage is the launch delayed by exactly 5 ns. */
 memset(h,0,sizeof(h));
 for(int n=1;n<=120;n++){
  double t=n*2.5e-10;assert(evaluate(h,n,t,0,&a)==0);
  double v1=(1.0-50*a.b[4]/a.a[4][4])/(1.0-50*a.a[4][0]/a.a[4][4]);
  double v2=a.b[5]/(a.a[5][2]-a.a[5][5]/50);
  h[n].t=t;h[n].v[0]=v1;h[n].v[2]=v2;h[n].v[4]=(1-v1)/50;h[n].v[5]=-v2/50;
  double expected=.5*fmax(0,fmin(1,(t-5e-9)/2.5e-10));
  assert(fabs(v1-.5)<1e-12);assert(fabs(v2-expected)<1e-12);checks+=2;
 }
  /* Direct ABI validation exercises native guards independently of Rust checks. */
 Parameters p={10,2.5e-7,1e-10,0,1,1,1,1e-3,1e-12,1,0};Limits limits;
 assert(spice_ltra_limits(&p,&limits)==0);assert(limits.maximum_step>0&&limits.maximum_step<=limits.delay);checks+=2;
 Parameters lossy=p;lossy.resistance=1000;Limits strict,loose;assert(spice_ltra_limits(&lossy,&loose)==0);lossy.compact_relative_tolerance=1e-6;assert(spice_ltra_limits(&lossy,&strict)==0);assert(strict.maximum_step<loose.maximum_step&&loose.maximum_step<loose.delay);checks+=3;
 Sample dc={0,{8,3,3,-2,0,0}};assert(spice_ltra_evaluate(&p,&dc,1,limits.maximum_step*.25,&a)==0);
 for(int r=4;r<6;r++){double sum=0;for(int j=0;j<6;j++)sum+=a.a[r][j]*dc.v[j];assert(fabs(sum-a.b[r])<1e-12);checks++;}
 assert(spice_ltra_evaluate(&p,&dc,1,limits.maximum_step*1.01,&a)==-2);checks++;
 p.step_limit=2;assert(spice_ltra_limits(&p,&limits)==-3);p.step_limit=1;
 p.compact_relative_tolerance=NAN;assert(spice_ltra_limits(&p,&limits)==-3);p.compact_relative_tolerance=1e-3;
 dc.v[0]=NAN;assert(spice_ltra_evaluate(&p,&dc,1,1e-12,&a)==-1);checks+=3;
 p.resistance=0;p.breakpoint_absolute_tolerance=0;
 Sample corners[4]={{0,{0}},{1e-9,{.5,0,0,0,.01,0}},{2e-9,{.5,0,0,0,.01,0}},{5e-9,{.5,0,0,0,.01,0}}};
 assert(spice_ltra_evaluate(&p,corners,3,7e-9,&a)==0);assert(fabs(a.breakpoint-5e-9)<1e-23);
 assert(spice_ltra_evaluate(&p,corners,4,7e-9,&a)==0);assert(fabs(a.breakpoint-6e-9)<1e-23);checks+=4;
 printf("PASS %d lifecycle checks; LC/RLC accepted history 1..300, bitwise repeat and rejected-trial stability; matched LC step analytical check; no ngspice oracle/full runtime qualification\n",checks);return 0;
}
