/* Standalone ABI contract probe. The two-coordinate Newton loop is a test-only
 * fixture for the native series nodes; it is never linked into the product. */
#include "provider.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <windows.h>
/* The direct-C stress intentionally bypasses the Rust DLL-global serial lock.
 * Its assertion counter is atomic so the test does not introduce its own race. */
static volatile LONG checks;
#define CHECK(x) do { InterlockedIncrement(&checks); if(!(x)){fprintf(stderr,"failure line %d: %s\n",__LINE__,#x);exit(1);} } while(0)
static bsim1_context *make_ex(const char *deck,const char *log,int polarity,double temperature,double gmin,double m,double rsh,double nrd,double nrs,int nodes) {
 bsim1_context *c=NULL; uint32_t n; char line[512],key[80]; double value;
 CHECK(bsim1_create(polarity,log,&c)==0);
 CHECK(bsim1_set_real(c,0,"tox",0)==BSIM1_INPUT);
 CHECK(bsim1_set_real(c,0,"rsh",-1)==BSIM1_INPUT);
 CHECK(bsim1_set_real(c,1,"nrs",-1)==BSIM1_INPUT);
 CHECK(bsim1_set_real(c,0,"xpart",1)==BSIM1_INPUT);
 CHECK(bsim1_set_integer(c,0,"temp",27)==BSIM1_INPUT);
 CHECK(bsim1_set_real(c,0,"unknown",1)==BSIM1_UNSUPPORTED);
 FILE *f=fopen(deck,"r");CHECK(f!=NULL);
 while(fgets(line,sizeof(line),f))if(sscanf(line,"+ %79s = %lf",key,&value)==2){
  for(char *s=key;*s;s++)if(*s>='A'&&*s<='Z')*s+=32;
  if(!strcmp(key,"level"))continue;
  CHECK((!strcmp(key,"xpart")?bsim1_set_integer(c,0,key,(int)value):bsim1_set_real(c,0,key,value))==0);
 }
 fclose(f);
 CHECK(bsim1_set_real(c,1,"w",50e-6)==0);CHECK(bsim1_set_real(c,1,"l",10e-6)==0);
 CHECK(bsim1_set_real(c,1,"ad",100e-12)==0);CHECK(bsim1_set_real(c,1,"as",100e-12)==0);
 CHECK(bsim1_set_real(c,1,"pd",40e-6)==0);CHECK(bsim1_set_real(c,1,"ps",40e-6)==0);
 CHECK(bsim1_set_real(c,1,"m",m)==0);CHECK(bsim1_set_real(c,0,"rsh",rsh)==0);
 CHECK(bsim1_set_real(c,1,"nrd",nrd)==0);CHECK(bsim1_set_real(c,1,"nrs",nrs)==0);
 CHECK(bsim1_prepare(c,temperature,gmin,&n)==0);CHECK(n==(uint32_t)nodes); return c;
}
static bsim1_context *make(const char *deck,const char *log,int polarity,double temperature){return make_ex(deck,log,polarity,temperature,1e-12,1,35,1,1,6);}
static void sentinels(double *f,double *g){for(int j=0;j<6;j++)f[j]=123+j;for(int j=0;j<36;j++)g[j]=456+j;}
static void intact(const double *f,const double *g){for(int j=0;j<6;j++)CHECK(f[j]==123+j);for(int j=0;j<36;j++)CHECK(g[j]==456+j);}
struct worker_input {const char *deck,*log;HANDLE start;int index;};
static DWORD WINAPI distinct_handle_worker(void *opaque){
 struct worker_input *input=(struct worker_input*)opaque;
 CHECK(WaitForSingleObject(input->start,INFINITE)==WAIT_OBJECT_0);
 for(int iteration=0;iteration<8;iteration++){
  char path[1200];snprintf(path,sizeof(path),"%s.worker%d.%d",input->log,input->index,iteration);
  int polarity=input->index%2?1:-1;
  bsim1_context *c=make(input->deck,path,polarity,27+input->index);
  double v[6]={.05,3,0,-1,.04,.01},f[6],g[36],again[6],gg[36];
  for(int j=0;j<6;j++)v[j]*=polarity;
  CHECK(bsim1_evaluate_dc(c,v,6,f,6,g,36)==0);
  CHECK(bsim1_evaluate_dc(c,v,6,again,6,gg,36)==0);
  CHECK(f[0]*polarity>0);double sum=0;
  for(int j=0;j<6;j++){CHECK(f[j]==again[j]);sum+=f[j];}CHECK(fabs(sum)<1e-12);
  bsim1_destroy(c);
 }
 return 0;
}
static void concurrent_distinct_handles(const char *deck,const char *log){
 HANDLE start=CreateEventW(NULL,TRUE,FALSE,NULL),threads[4];struct worker_input input[4];CHECK(start!=NULL);
 for(int i=0;i<4;i++){input[i].deck=deck;input[i].log=log;input[i].start=start;input[i].index=i;threads[i]=CreateThread(NULL,0,distinct_handle_worker,&input[i],0,NULL);CHECK(threads[i]!=NULL);}
 CHECK(SetEvent(start));CHECK(WaitForMultipleObjects(4,threads,TRUE,60000)==WAIT_OBJECT_0);
 for(int i=0;i<4;i++){DWORD status=123;CHECK(GetExitCodeThread(threads[i],&status));CHECK(status==0);CHECK(CloseHandle(threads[i]));}CHECK(CloseHandle(start));
}
int main(int argc,char **argv){
 CHECK(argc==4);bsim1_context *c=make(argv[1],argv[2],1,27);double v[6]={.05,3,0,-1,.04,.01},f[6],g[36];uint32_t count;char name[80];int kind;
 CHECK(bsim1_parameter_count(0,&count)==0);CHECK(count>70);
 CHECK(bsim1_set_real(c,0,"tox",.03)==BSIM1_STATE);
 CHECK(bsim1_node_name(c,4,name,sizeof(name))==0);CHECK(!strcmp(name,"drain"));
 CHECK(bsim1_node_name(c,5,name,sizeof(name))==0);CHECK(!strcmp(name,"source"));
 CHECK(bsim1_evaluate_dc(c,v,6,f,6,g,36)==0);
 CHECK(fabs(f[0]-(v[0]-v[4])/35)<1e-14);CHECK(fabs(g[0]-1.0/35)<1e-14);
 for(int col=0;col<6;col++){
  double plus[6],minus[6],gg[36],saved=v[col],sum=0;
  v[col]=saved+1e-6;CHECK(bsim1_evaluate_dc(c,v,6,plus,6,gg,36)==0);
  v[col]=saved-1e-6;CHECK(bsim1_evaluate_dc(c,v,6,minus,6,gg,36)==0);v[col]=saved;
  for(int row=0;row<6;row++){double df=(plus[row]-minus[row])/2e-6;CHECK(fabs(df-g[row*6+col])<1e-7+1e-4*fabs(df));sum+=g[row*6+col];}
  CHECK(fabs(sum)<1e-12);
 }
 double bad[6]={NAN,0,0,0,0,0};sentinels(f,g);CHECK(bsim1_evaluate_dc(c,bad,6,f,6,g,36)==BSIM1_INPUT);intact(f,g);
 CHECK(bsim1_evaluate_dc(c,v,4,f,6,g,36)==BSIM1_BUFFER);intact(f,g);
 FILE *out=fopen(argv[3],"w");CHECK(out);fprintf(out,"gate,body,current\n");
 for(int body=0;body<5;body++)for(int gate=0;gate<6;gate++){
  v[0]=.05;v[1]=gate;v[2]=0;v[3]=-body;v[4]=.05;v[5]=0;
  for(int it=0;it<30;it++){
   CHECK(bsim1_evaluate_dc(c,v,6,f,6,g,36)==0);
   double a=g[28],b=g[29],cc=g[34],d=g[35],det=a*d-b*cc;
   CHECK(isfinite(det)&&fabs(det)>1e-12);
   double dd=(d*f[4]-b*f[5])/det,ds=(-cc*f[4]+a*f[5])/det;
   v[4]-=dd;v[5]-=ds;if(fabs(dd)+fabs(ds)<1e-13)break;
  }
  CHECK(bsim1_evaluate_dc(c,v,6,f,6,g,36)==0);CHECK(fabs(f[4])+fabs(f[5])<1e-11);
  fprintf(out,"%d,%d,%.17g\n",gate,-body,f[0]);
 }
 fclose(out);
 /* Seeded finite-bias property campaign, including reverse drain operation.
  * The native model is memoryless: repeat evaluation must reproduce each stamp. */
 unsigned seed=20261202u;for(int sample=0;sample<64;sample++){
  for(int j=0;j<6;j++){seed=1664525u*seed+1013904223u;v[j]=(double)(seed>>8)/16777216.0;}
  v[0]*=.1;v[1]*=5;v[2]*=.1;v[3]=-v[3]*4;v[4]*=.1;v[5]*=.1;
  CHECK(bsim1_evaluate_dc(c,v,6,f,6,g,36)==0);double ff[6],gg[36];CHECK(bsim1_evaluate_dc(c,v,6,ff,6,gg,36)==0);
  double sum=0;for(int j=0;j<6;j++){CHECK(f[j]==ff[j]);sum+=f[j];}CHECK(fabs(sum)<1e-12);
 }
 char other[1200];snprintf(other,sizeof(other),"%s.pmos",argv[2]);bsim1_context *p=make(argv[1],other,-1,80);
 v[0]=.05;v[1]=3;v[2]=0;v[3]=-1;v[4]=.04;v[5]=.01;
 CHECK(bsim1_evaluate_dc(c,v,6,f,6,g,36)==0);for(int j=0;j<6;j++)v[j]=-v[j];double pf[6],pg[36];
 CHECK(bsim1_evaluate_dc(p,v,6,pf,6,pg,36)==0);
 for(int j=0;j<6;j++)CHECK(fabs(f[j]+pf[j])<1e-13);for(int j=0;j<36;j++)CHECK(fabs(g[j]-pg[j])<1e-13);
 bsim1_destroy(p);
 /* Large physical Gmin with M2 exposes the native Newton-stamp versus dF/dV
  * distinction that a tiny default Gmin and loose tolerance cannot detect. */
 snprintf(other,sizeof(other),"%s.gmin",argv[2]);p=make_ex(argv[1],other,1,27,1e-4,2,35,1,1,6);
 v[0]=.05;v[1]=3;v[2]=0;v[3]=-1;v[4]=.04;v[5]=.01;
 CHECK(bsim1_evaluate_dc(p,v,6,pf,6,pg,36)==0);
 CHECK(fabs(pf[0]-2*(v[0]-v[4])/35)<1e-14);
 for(int col=0;col<6;col++){
  double plus[6],minus[6],gg[36],saved=v[col];v[col]=saved+1e-6;CHECK(bsim1_evaluate_dc(p,v,6,plus,6,gg,36)==0);
  v[col]=saved-1e-6;CHECK(bsim1_evaluate_dc(p,v,6,minus,6,gg,36)==0);v[col]=saved;
  for(int row=0;row<6;row++){double df=(plus[row]-minus[row])/2e-6;CHECK(fabs(df-pg[row*6+col])<1e-9+1e-5*fabs(df));}
 }
 bsim1_destroy(p);
 /* Pinned main.c initializes vt0 from const.h's historical constants. Both
  * junction saturation currents floor at1e-15 A in b1ld.c:143-150. With D=S=0,
  * body=.6V, Gmin=0 and M1, independent diode law predicts nonzero body current.
  * The former rounded .02586419 V convention differs by about0.065% here. */
 snprintf(other,sizeof(other),"%s.thermal",argv[2]);p=make_ex(argv[1],other,1,27,0,1,0,1,1,4);
 { double tv[4]={0,0,0,.6};double vt=1.38064852e-23*(27.0+273.15)/1.6021766208e-19;
   double expected=2e-15*(exp(.6/vt)-1);
   CHECK(bsim1_evaluate_dc(p,tv,4,pf,6,pg,36)==0);
   CHECK(expected>1e-5);CHECK(fabs(pf[3]-expected)<1e-13+1e-8*fabs(expected));
   CHECK(fabs(pg[15]-2e-15*exp(.6/vt)/vt)<1e-12+1e-8*fabs(pg[15]));
   printf("THERMAL body_current=%.17g body_derivative=%.17g vt_expected=%.17g\n",pf[3],pg[15],vt);
 }
 bsim1_destroy(p);
 /* Independent linear series laws qualify M2 and four/five/six-node topology. */
 for(int profile=0;profile<3;profile++){
  snprintf(other,sizeof(other),"%s.topology%d",argv[2],profile);int n=4+profile;
  p=make_ex(argv[1],other,1,27,0,2,profile?35:0,profile?1:0,profile==2?1:0,n);
  double tv[6]={.05,3,0,-1,.04,.01};CHECK(bsim1_evaluate_dc(p,tv,n,pf,6,pg,36)==0);
  if(profile){CHECK(fabs(pf[0]-2*(tv[0]-tv[4])/35)<1e-14);CHECK(bsim1_node_name(p,4,name,sizeof(name))==0);CHECK(!strcmp(name,"drain"));}
  if(profile==2){CHECK(fabs(pf[2]-2*(tv[2]-tv[5])/35)<1e-14);}
  CHECK(fabs(pf[0]+pf[1]+pf[2]+pf[3]+(n>4?pf[4]:0)+(n>5?pf[5]:0))<1e-12);bsim1_destroy(p);
 }
 bad[0]=0;bad[3]=1e200;sentinels(f,g);CHECK(bsim1_evaluate_dc(c,bad,6,f,6,g,36)==BSIM1_MODEL);intact(f,g);
 bsim1_destroy(c);concurrent_distinct_handles(argv[1],argv[2]);printf("PASS %ld assertions\n",checks);return 0;
}
