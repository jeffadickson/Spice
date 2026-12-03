/* Standalone boundary proof; no netlist parser, circuit/Newton or linear solver. */
#include "provider.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
static int checks;
#define CHECK(x) do{++checks;if(!(x)){fprintf(stderr,"FAIL line%d:%s\n",__LINE__,#x);exit(2);}}while(0)
static void set(gp_context*c,const char*n,double v){CHECK(gp_set_real(c,0,n,v)==GP_OK);}
static gp_context* model(int variable,uint32_t*n){gp_context*c=NULL;CHECK(gp_create(1,&c)==0);set(c,"is",1.153e-14);set(c,"bf",159.4);set(c,"br",6.582);set(c,"nf",.9889);set(c,"nr",.9861);set(c,"vaf",190.4);set(c,"var",18.07);set(c,"ikf",.455);set(c,"ikr",.1879);set(c,"ise",2.35e-14);set(c,"ne",1.715);set(c,"isc",1.393e-13);set(c,"nc",1.743);set(c,"rb",20.716);if(variable)set(c,"rbm",1.21);set(c,"rc",1.47182);set(c,"re",.0630957);CHECK(gp_prepare(c,27,1e-12,n)==0);return c;}
static void bias(gp_context*c,uint32_t n,double*v){for(uint32_t i=0;i<n;i++){char name[32];CHECK(gp_node_name(c,i,name,sizeof(name))==0);v[i]=!strcmp(name,"c")?1.8:!strcmp(name,"b")?.75:!strcmp(name,"collCX")?1.7:!strcmp(name,"base")?.65:0.;}}
int main(int argc,char**argv){uint32_t n;gp_context*c=model(1,&n);double v[64],f[64],g[4096],plus[64],minus[64],scratch[4096];bias(c,n,v);CHECK(gp_evaluate_native_for_proof(c,v,n,f,64,g,4096)==0);int col=-1;for(uint32_t i=0;i<n;i++){char name[32];CHECK(gp_node_name(c,i,name,sizeof(name))==0);if(!strcmp(name,"collCX"))col=(int)i;}CHECK(col>=0);double h=1e-5;v[col]+=h;CHECK(gp_evaluate_native_for_proof(c,v,n,plus,64,scratch,4096)==0);v[col]-=2*h;CHECK(gp_evaluate_native_for_proof(c,v,n,minus,64,scratch,4096)==0);double fd=(plus[1]-minus[1])/(2*h),discrepancy=fabs(fd-g[n+col]);printf("{\"scope\":\"variable-RB native-iteration-matrix counterexample\",\"nodes\":%u,\"row\":1,\"column\":%d,\"h\":%.17g,\"native_g\":%.17g,\"finite_difference\":%.17g,\"discrepancy\":%.17g}\n",n,col,h,g[n+col],fd,discrepancy);gp_destroy(c);if(argc==2&&!strcmp(argv[1],"--variable-red")){if(discrepancy>1e-9){fprintf(stderr,"Expected RED: native iteration matrix lacks variable-RB cross derivative\n");return 17;}return 0;}CHECK(discrepancy>1e-9);printf("counterexample checks=%d\n",checks);return 0;}
