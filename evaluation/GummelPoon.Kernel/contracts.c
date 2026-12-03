/* Actual hook-free DLL qualification. No model equation or circuit solver. */
#include "provider.h"
#include <windows.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int checks,fd_checks,faults;static double worst_ratio,worst_positive;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"FAIL line%d:%s\n",__LINE__,#x);exit(2);}}while(0)
static uint32_t(*version)(void);static uint32_t(*lineage)(void);
static int(*create)(int,gp_context**);static void(*destroy)(gp_context*);
static int(*count)(int,uint32_t*);static int(*descriptor)(int,uint32_t,char*,uint32_t,int*,int*);
static int(*setreal)(gp_context*,int,const char*,double);static int(*setint)(gp_context*,int,const char*,int32_t);
static int(*prepare)(gp_context*,double,double,uint32_t*);static int(*name)(gp_context*,uint32_t,char*,uint32_t);
static int(*intrinsic)(gp_context*,uint32_t*,uint32_t);
static int(*profile)(gp_context*,uint32_t,gp_profile_info*);
static int(*evaluate)(gp_context*,const double*,uint32_t,double*,uint32_t,double*,uint32_t);
static void load(HMODULE m){
#define LOAD(v,n) do{*(FARPROC*)&v=GetProcAddress(m,n);CHECK(v!=NULL);}while(0)
 LOAD(version,"gp_abi_version");LOAD(lineage,"gp_source_lineage");LOAD(create,"gp_create");LOAD(destroy,"gp_destroy");LOAD(count,"gp_parameter_count");LOAD(descriptor,"gp_parameter_info");LOAD(setreal,"gp_set_real");LOAD(setint,"gp_set_integer");LOAD(prepare,"gp_prepare");LOAD(name,"gp_node_name");LOAD(profile,"gp_profile");LOAD(intrinsic,"gp_intrinsic_nodes");LOAD(evaluate,"gp_evaluate_dc");
#undef LOAD
 CHECK(GetProcAddress(m,"gp_evaluate_native_for_proof")==NULL);CHECK(version()==0x10001u);CHECK(lineage()==0x00470110u);
}
static void set(gp_context*c,int scope,const char*n,double v){CHECK(setreal(c,scope,n,v)==0);}
static gp_context* make(int polarity,int mode,double m,double area,double temp,double gmin,uint32_t*n){
 gp_context*c=NULL;CHECK(create(polarity,&c)==0);set(c,0,"is",2.96e-14);set(c,0,"bf",233.8);set(c,0,"br",1.);set(c,0,"vaf",2.);set(c,0,"var",100.);set(c,0,"ikf",.340);set(c,0,"ikr",1e99);set(c,0,"ise",2.30e-14);set(c,0,"ne",1.78);set(c,0,"isc",1e-15);set(c,0,"nc",2.);set(c,0,"nk",mode==3?.667:.9);set(c,0,"xtb",1.5);
 if(mode){set(c,0,"rb",mode==3?0:1.3);if(mode==2)set(c,0,"rbm",.1);set(c,0,"rc",mode==3?.2:1.3);set(c,0,"re",mode==3?.001:.1);if(mode==3){set(c,0,"rbm",0);set(c,0,"irb",.002132);}}
 /* Nonzero DC-inactive scalar data stays native; no Q/AC claim follows. */
 set(c,0,"cje",2e-11);set(c,0,"cjc",5e-12);set(c,0,"tf",2.69e-11);set(c,0,"xtf",3.218);set(c,0,"vtf",.3664);set(c,0,"itf",.02922);set(c,0,"ptf",100.8);set(c,0,"kf",1e-15);set(c,0,"af",1.1);
 set(c,1,"area",area);set(c,1,"m",m);CHECK(prepare(c,temp,gmin,n)==0);return c;
}
static void bias(gp_context*c,uint32_t n,int polarity,int high,double*v){for(uint32_t i=0;i<n;i++){char key[32];CHECK(name(c,i,key,sizeof(key))==0);double x=!strcmp(key,"c")?1.5:!strcmp(key,"b")?(high?1.:.75):!strcmp(key,"s")?-.125:!strcmp(key,"collCX")?1.375:!strcmp(key,"base")?(high?.875:.6875):!strcmp(key,"emitter")?.03125:0.;v[i]=polarity*x;}}
static void conservation(uint32_t n,const double*f,const double*g){double sum=0,scale=0;for(uint32_t i=0;i<n;i++){CHECK(isfinite(f[i]));sum+=f[i];scale+=fabs(f[i]);}CHECK(fabs(sum)<=1e-12+1e-12*scale);for(uint32_t j=0;j<n;j++){sum=scale=0;for(uint32_t i=0;i<n;i++){CHECK(isfinite(g[i*n+j]));sum+=g[i*n+j];scale+=fabs(g[i*n+j]);}CHECK(fabs(sum)<=1e-12+1e-12*scale);}}
static int finite_difference(gp_context*c,uint32_t n,double*v,const double*g){
 double best[4096],f1[64],f2[64],scratch[4096];for(uint32_t i=0;i<n*n;i++)best[i]=DBL_MAX;
 const double hs[]={1e-4,1e-5,1e-6,1e-7};
 for(uint32_t column=0;column<n;column++){double original=v[column];for(int k=0;k<4;k++){double h=hs[k];v[column]=original+h;CHECK(evaluate(c,v,n,f1,64,scratch,4096)==0);v[column]=original-h;CHECK(evaluate(c,v,n,f2,64,scratch,4096)==0);v[column]=original;
 for(uint32_t row=0;row<n;row++){double fd=(f1[row]-f2[row])/(2*h);/* Binary64 subtraction allowance, not a bound for native/libm evaluation. */double noise=16*DBL_EPSILON*(fabs(f1[row])+fabs(f2[row]))/(2*h);double bound=1e-10+1e-5*fmax(fabs(fd),fabs(g[row*n+column]))+noise;double ratio=fabs(fd-g[row*n+column])/bound;CHECK(isfinite(ratio));if(ratio<best[row*n+column])best[row*n+column]=ratio;}}}
 int passed=1;for(uint32_t i=0;i<n*n;i++){++fd_checks;if(best[i]>worst_ratio)worst_ratio=best[i];if(best[i]>1){fprintf(stderr,"FD row%u col%u ratio%.17g G%.17g\n",i/n,i%n,best[i],g[i]);passed=0;}}return passed;
}
/* Query actual post-temperature instance state: TEMP wins over DTEMP. */
static void temperature_profiles(void){
 const double temps[]={27,27,27,125,50}; const double deltas[]={0,40,-20,0,40};
 const double expected[]={300.15,340.15,280.15,398.15,323.15};
 for(int polarity=-1;polarity<=1;polarity+=2)for(int i=0;i<5;i++){
  gp_context*c=NULL;uint32_t n;gp_profile_info info;
  CHECK(create(polarity,&c)==GP_OK);set(c,0,"tnom",25);
  if(i>=3)set(c,1,"temp",temps[i]);if(deltas[i]!=0)set(c,1,"dtemp",deltas[i]);
  CHECK(prepare(c,27,1e-12,&n)==GP_OK);CHECK(profile(c,sizeof(info),&info)==GP_OK);
  CHECK(fabs(info.temperature_kelvin-expected[i])<1e-12);
  CHECK(fabs(info.nominal_kelvin-298.15)<1e-12);destroy(c);
 }
}
static void cases(void){
 for(int polarity=-1;polarity<=1;polarity+=2)for(int model_index=0;model_index<3;model_index++)for(int high=0;high<2;high++)for(int warm=0;warm<2;warm++){
 int mode=model_index==2?3:model_index;uint32_t n;double v[64],f[64],g[4096],saved[64],again[4096];gp_context*c=make(polarity,mode,2.,1.7,warm?70.:27.,warm?1e-6:1e-12,&n);gp_profile_info info;CHECK(profile(c,sizeof(info),&info)==0);CHECK(info.nodes==n&&info.states==34&&info.true_jacobian==1&&info.charge_available==0);CHECK(info.temperature_kelvin==(warm?70.:27.)+273.15);CHECK(info.nominal_kelvin==300.15);CHECK(info.effective_rb_ohms==info.effective_rbm_ohms);uint32_t ids[4]={999,999,999,999};CHECK(intrinsic(c,ids,3)==GP_BUFFER&&ids[0]==999);CHECK(intrinsic(c,ids,4)==0);CHECK(ids[3]==(polarity==1?ids[0]:ids[1]));for(int i=0;i<4;i++)CHECK(ids[i]<n);CHECK(mode==0?(ids[0]==0&&ids[1]==1&&ids[2]==2):1);CHECK(mode==3?ids[1]==1:1);FILE*nodes=fopen("nodes.csv","a");CHECK(nodes!=NULL);for(uint32_t i=0;i<n;i++){char key[32];CHECK(name(c,i,key,sizeof(key))==0);fprintf(nodes,"%d,%d,%d,%d,%u,%s,V,A\n",polarity,mode,high,warm,i,key);}CHECK(fclose(nodes)==0);bias(c,n,polarity,high,v);CHECK(evaluate(c,v,n,f,64,g,4096)==0);conservation(n,f,g);CHECK(finite_difference(c,n,v,g));if(worst_ratio>worst_positive)worst_positive=worst_ratio;memcpy(saved,f,n*sizeof(double));
 CHECK(evaluate(c,v,n,f,64,again,4096)==0);CHECK(memcmp(saved,f,n*sizeof(double))==0&&memcmp(g,again,n*n*sizeof(double))==0);
 /* Interleaved unrelated trial cannot mutate this later evaluation. */v[0]+=.0625;CHECK(evaluate(c,v,n,f,64,again,4096)==0);v[0]-=.0625;CHECK(evaluate(c,v,n,f,64,again,4096)==0);CHECK(memcmp(saved,f,n*sizeof(double))==0&&memcmp(g,again,n*n*sizeof(double))==0);
 if(mode==1&&polarity==1&&!high&&!warm){int cp=-1,bp=-1;for(uint32_t i=0;i<n;i++){char key[32];CHECK(name(c,i,key,sizeof(key))==0);if(!strcmp(key,"collCX"))cp=(int)i;if(!strcmp(key,"base"))bp=(int)i;}CHECK(cp>=0&&bp>=0);uint32_t at=(uint32_t)cp*n+(uint32_t)bp;CHECK(fabs(g[at])>1e-5);/* Deliberate missing and wrong-sign/scale nonzero coefficients must fail. */double original=g[at];g[at]=0;CHECK(!finite_difference(c,n,v,g));++faults;g[at]=-original;CHECK(!finite_difference(c,n,v,g));++faults;g[at]=original/2;CHECK(!finite_difference(c,n,v,g));++faults;g[at]=original;worst_ratio=worst_positive;}
 destroy(c);
 }
}
static void negative(void){uint32_t n;gp_context*c=make(1,1,1,1,27,0,&n);double v[64],f[64],g[4096];bias(c,n,1,0,v);for(int i=0;i<64;i++)f[i]=123;for(int i=0;i<4096;i++)g[i]=456;
 CHECK(evaluate(c,v,n,f,n-1,g,4096)==GP_BUFFER);CHECK(f[0]==123&&g[0]==456);CHECK(evaluate(c,v,n,f,64,f,4096)==GP_INPUT);CHECK(f[0]==123);CHECK(evaluate(c,v,n,v,64,g,4096)==GP_INPUT);v[0]=NAN;CHECK(evaluate(c,v,n,f,64,g,4096)==GP_INPUT);CHECK(f[0]==123&&g[0]==456);for(uint32_t i=0;i<n;i++){char key[32];CHECK(name(c,i,key,sizeof(key))==0);if(!strcmp(key,"base"))v[i]=DBL_MAX;if(!strcmp(key,"emitter"))v[i]=-DBL_MAX;}CHECK(evaluate(c,v,n,f,64,g,4096)==GP_INPUT);CHECK(f[0]==123&&g[0]==456);bias(c,n,1,0,v);CHECK(evaluate(c,v,n,f,64,g,4096)==0);destroy(c);
 c=make(1,2,1,1,27,0,&n);gp_profile_info info;CHECK(profile(c,sizeof(info),&info)==0&&!info.true_jacobian);bias(c,n,1,0,v);f[0]=123;g[0]=456;CHECK(evaluate(c,v,n,f,64,g,4096)==GP_UNSUPPORTED);CHECK(f[0]==123&&g[0]==456);destroy(c);
 CHECK(create(0,&c)==GP_INPUT);CHECK(create(1,NULL)==GP_INPUT);CHECK(create(1,&c)==0);CHECK(setreal(c,0,"unknown",1)==GP_UNSUPPORTED);CHECK(setreal(c,0,"bf",NAN)==GP_INPUT);CHECK(setreal(c,1,"area",0)==GP_INPUT);CHECK(setreal(c,0,"nk",.7)==0);CHECK(setreal(c,0,"nkf",.8)==GP_INPUT);CHECK(prepare(c,-273.15,0,&n)==GP_INPUT);CHECK(prepare(c,27,-1,&n)==GP_INPUT);CHECK(prepare(c,27,0,&n)==0);CHECK(prepare(c,27,0,&n)==GP_STATE);CHECK(setreal(c,0,"bf",2)==GP_STATE);destroy(c);
 CHECK(create(1,&c)==0);CHECK(setreal(c,0,"rco",0)==0);CHECK(prepare(c,27,0,&n)==GP_UNSUPPORTED);destroy(c);
}
static void catalog(void){FILE*output=fopen("catalog.csv","wx");CHECK(output!=NULL);fprintf(output,"scope,index,name,kind,native_id\n");int nk=-1,nkf=-2;for(int scope=0;scope<2;scope++){uint32_t n;CHECK(count(scope,&n)==0&&n>0);for(uint32_t i=0;i<n;i++){char text[64];int kind=-1,id=-1;CHECK(descriptor(scope,i,text,sizeof(text),&kind,&id)==0);CHECK(kind>=1&&kind<=3&&id>=0);fprintf(output,"%d,%u,%s,%d,%d\n",scope,i,text,kind,id);if(!strcmp(text,"nk"))nk=id;if(!strcmp(text,"nkf"))nkf=id;}char short_buffer[1]={123};int kind=-1,id=-1;CHECK(descriptor(scope,0,short_buffer,1,&kind,&id)==GP_BUFFER);CHECK(short_buffer[0]==123&&kind==-1&&id==-1);}CHECK(nk==nkf&&nk>=0);CHECK(fclose(output)==0);}
static void ownership_and_m(void){
 uint32_t n1,n2;double v1[64],v2[64],f1[64],f2[64],g1[4096],g2[4096];
 gp_context*c1=make(1,1,1,1,27,1e-12,&n1),*c2=make(1,1,2,1,27,1e-12,&n2);CHECK(n1==n2);bias(c1,n1,1,1,v1);bias(c2,n2,1,1,v2);CHECK(evaluate(c1,v1,n1,f1,64,g1,4096)==0);CHECK(evaluate(c2,v2,n2,f2,64,g2,4096)==0);for(uint32_t i=0;i<n1;i++)CHECK(f2[i]==2*f1[i]);for(uint32_t i=0;i<n1*n1;i++)CHECK(g2[i]==2*g1[i]);destroy(c2);
 c2=make(-1,0,3,.7,70,0,&n2);bias(c2,n2,-1,0,v2);for(int repeat=0;repeat<64;repeat++){CHECK(evaluate(c2,v2,n2,f2,64,g2,4096)==0);double f[64],g[4096];CHECK(evaluate(c1,v1,n1,f,64,g,4096)==0);CHECK(memcmp(f1,f,n1*sizeof(double))==0&&memcmp(g1,g,n1*n1*sizeof(double))==0);}destroy(c2);destroy(c1);
}
struct worker_args{gp_context*c;uint32_t n;double v[64],f[64],g[4096];int failed;};
static DWORD WINAPI worker(void*p){struct worker_args*a=(struct worker_args*)p;for(int repeat=0;repeat<100;repeat++){double f[64],g[4096];if(evaluate(a->c,a->v,a->n,f,64,g,4096)||memcmp(f,a->f,a->n*sizeof(double))||memcmp(g,a->g,a->n*a->n*sizeof(double))){a->failed=1;break;}}return 0;}
static void parallel_contexts(void){struct worker_args a={0},b={0};a.c=make(1,1,1,1,27,0,&a.n);b.c=make(-1,3,2,.7,70,1e-12,&b.n);bias(a.c,a.n,1,0,a.v);bias(b.c,b.n,-1,1,b.v);CHECK(evaluate(a.c,a.v,a.n,a.f,64,a.g,4096)==0);CHECK(evaluate(b.c,b.v,b.n,b.f,64,b.g,4096)==0);HANDLE threads[2]={CreateThread(NULL,0,worker,&a,0,NULL),CreateThread(NULL,0,worker,&b,0,NULL)};CHECK(threads[0]&&threads[1]);CHECK(WaitForMultipleObjects(2,threads,TRUE,10000)==WAIT_OBJECT_0);CHECK(!a.failed&&!b.failed);CloseHandle(threads[0]);CloseHandle(threads[1]);destroy(a.c);destroy(b.c);}
static void model_failure_atomicity(void){uint32_t n;gp_context*c=make(1,0,1,1,27,0,&n);double v[64]={1,1000,0,0},f[64],g[4096];for(int i=0;i<64;i++)f[i]=123;for(int i=0;i<4096;i++)g[i]=456;CHECK(evaluate(c,v,n,f,64,g,4096)==GP_MODEL);CHECK(f[0]==123&&f[n-1]==123&&g[0]==456&&g[n*n-1]==456);v[1]=.7;CHECK(evaluate(c,v,n,f,64,g,4096)==GP_STATE);destroy(c);c=make(1,0,1,1,27,0,&n);CHECK(evaluate(c,v,n,f,64,g,4096)==0);destroy(c);}
int main(int argc,char**argv){CHECK(argc==2);HMODULE module=LoadLibraryA(argv[1]);CHECK(module!=NULL);load(module);catalog();temperature_profiles();negative();cases();ownership_and_m();parallel_contexts();model_failure_atomicity();FreeLibrary(module);printf("{\"checks\":%d,\"fd_comparisons\":%d,\"deliberate_faults_caught\":%d,\"worst_positive_ratio\":%.17g}\n",checks,fd_checks,faults,worst_positive);return 0;}
