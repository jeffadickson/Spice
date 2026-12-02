#include <windows.h>
#include "provider_qc.h"
#include "provider.c"
#include "dynamic.c"
static int checks=0,failures=0;
#define CHECK(e,msg) do {++checks;if(!(e)){++failures;printf("FAIL %s line=%d\n",msg,__LINE__);}}while(0)
/* Test both real exported modules, not only this reference translation unit.
 * Calls are sequential: the documented DLL-global caller lock is respected. */
typedef int (*create_fn)(int,const char*,void**);
typedef int (*set_fn)(void*,int,const char*,double);
typedef int (*prepare_fn)(void*,double,double,uint32_t*);
typedef void (*destroy_fn)(void*);
typedef int (*dc_fn)(void*,const double*,uint32_t,double*,uint32_t,double*,uint32_t);
typedef int (*qc_fn)(void*,const double*,uint32_t,double*,uint32_t,double*,uint32_t,double*,uint32_t,double*,uint32_t);
typedef int (*info_fn)(void*,uint32_t,vbic_qc_info_v1*);
typedef uint32_t (*version_fn)(void);
typedef struct {HMODULE module;create_fn create;set_fn set;prepare_fn prepare;destroy_fn destroy;dc_fn dc;qc_fn qc;info_fn info;} exports;
static exports legacy_api,qc_api;
static struct {vbic_context *local;void *qc,*legacy;} mirrors[64];
static int index_of(vbic_context *c){for(int k=0;k<64;k++)if(mirrors[k].local==c)return k;return -1;}
static exports load_api(const char *path,int dynamic){
 exports a={0};a.module=LoadLibraryExA(path,NULL,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
 CHECK(a.module!=NULL,"load actual trusted test DLL");if(!a.module)exit(3);
 #define BIND(field,type,name) a.field=(type)GetProcAddress(a.module,name);CHECK(a.field!=NULL,name)
 BIND(create,create_fn,"vbic_create");BIND(set,set_fn,"vbic_set_real");BIND(prepare,prepare_fn,"vbic_prepare");BIND(destroy,destroy_fn,"vbic_destroy");BIND(dc,dc_fn,"vbic_evaluate_dc");
 version_fn version=(version_fn)GetProcAddress(a.module,"vbic_abi_version");CHECK(version&&version()==0x00010000,"legacy ABI1 preserved");
 version_fn optional=(version_fn)GetProcAddress(a.module,"vbic_qc_abi_version");
 if(dynamic){CHECK(optional&&optional()==0x00010000,"QC v1");version_fn caps=(version_fn)GetProcAddress(a.module,"vbic_qc_capabilities");CHECK(caps&&caps()==1,"QC capability");BIND(qc,qc_fn,"vbic_evaluate_fq_v1");BIND(info,info_fn,"vbic_qc_get_info_v1");}
 else{CHECK(optional==NULL,"legacy module optional QC absent");}
 #undef BIND
 return a;
}
static int mirror_create(int polarity,const char *path,vbic_context **out){
 int rc=vbic_create(polarity,path,out);if(rc)return rc;int k;for(k=0;k<64;k++)if(!mirrors[k].local)break;CHECK(k<64,"bounded mirror slots");if(k==64)exit(3);mirrors[k].local=*out;
 char log[1200];snprintf(log,sizeof(log),"%s.qc",path);CHECK(qc_api.create(polarity,log,&mirrors[k].qc)==0,"exported QC create");snprintf(log,sizeof(log),"%s.legacy",path);CHECK(legacy_api.create(polarity,log,&mirrors[k].legacy)==0,"actual legacy DLL create");return rc;
}
static int mirror_set(vbic_context *c,int scope,const char *name,double value){int k=index_of(c);int rc=vbic_set_real(c,scope,name,value);CHECK(qc_api.set(mirrors[k].qc,scope,name,value)==rc,"QC parameter status");CHECK(legacy_api.set(mirrors[k].legacy,scope,name,value)==rc,"legacy parameter status");return rc;}
static int mirror_prepare(vbic_context *c,double temperature,double gmin,uint32_t *count){
 int k=index_of(c);int rc=vbic_prepare(c,temperature,gmin,count);uint32_t qn=0,dn=0;CHECK(qc_api.prepare(mirrors[k].qc,temperature,gmin,&qn)==rc&&qn==*count,"QC topology prepare");CHECK(legacy_api.prepare(mirrors[k].legacy,temperature,gmin,&dn)==rc&&dn==*count,"legacy topology prepare");
 vbic_qc_info_v1 info={0};CHECK(qc_api.info(mirrors[k].qc,sizeof(info),&info)==0,"actual info export");CHECK(info.struct_bytes==32&&info.node_count==*count&&info.capability_bits==1&&info.coordinate_convention==1&&info.row_convention==1&&info.policy_flags==3&&info.reference_current_a==1.,"exact public-normalized metadata");return rc;
}
static void mirror_destroy(vbic_context *c){if(!c)return;int k=index_of(c);if(k>=0){qc_api.destroy(mirrors[k].qc);legacy_api.destroy(mirrors[k].legacy);memset(&mirrors[k],0,sizeof(mirrors[k]));}vbic_destroy(c);}
static int exported_evaluate(vbic_context *c,const double *x,uint32_t n,double *f,double *g,double *q,double *cap){
 /* The old direct-context thermal corruption witness is not exposed by ABI1.
  * Keep that reference-only guard test separate from actual exported trials. */
 if(c&&c->instance->VBICtempNode!=0)return evaluate_dynamic(c,x,n,f,g,q,cap);
 int k=index_of(c);if(k<0)return VBIC_INPUT;
 double ef[N],eg[N*N],eq[N],ec[N*N],df[N],dg[N*N],af[N],ag[N*N],aq[N],ac[N*N];
 for(uint32_t i=0;i<n;i++){af[i]=aq[i]=9876.25;}for(uint32_t i=0;i<n*n;i++){ag[i]=ac[i]=9876.25;}
 int expected=evaluate_dynamic(c,x,n,ef,eg,eq,ec);
 int actual=qc_api.qc(mirrors[k].qc,x,n,af,n,ag,n*n,aq,n,ac,n*n);
 if(actual==0){memcpy(f,af,n*sizeof(double));memcpy(g,ag,n*n*sizeof(double));memcpy(q,aq,n*sizeof(double));memcpy(cap,ac,n*n*sizeof(double));}
 else{for(uint32_t i=0;i<n;i++){CHECK(af[i]==9876.25&&aq[i]==9876.25,"export failure vector atomicity");}for(uint32_t i=0;i<n*n;i++){CHECK(ag[i]==9876.25&&ac[i]==9876.25,"export failure matrix atomicity");}}
 CHECK(actual==expected,"exported/reference trial status");
 if(actual==0&&expected==0){
  CHECK(memcmp(f,ef,n*sizeof(double))==0,"exported F exact");CHECK(memcmp(g,eg,n*n*sizeof(double))==0,"exported G exact");CHECK(memcmp(q,eq,n*sizeof(double))==0,"exported normalized Q exact numeric Iref1");CHECK(memcmp(cap,ec,n*n*sizeof(double))==0,"exported normalized C exact numeric Iref1");
  CHECK(legacy_api.dc(mirrors[k].legacy,x,n,df,n,dg,n*n)==0,"actual legacy DLL DC trial");CHECK(memcmp(f,df,n*sizeof(double))==0,"real DLL legacy F unchanged");CHECK(memcmp(g,dg,n*n*sizeof(double))==0,"real DLL legacy G unchanged");
 }
 return actual;
}
/* Direct exported-boundary contracts. Guard fuzz uses only live allocated
 * extents; an independent occupancy map detects interval overlap. */
static void boundary_call(void *ctx,const double *x,uint32_t n,double **out,uint32_t *caps,int expected,double *pool,size_t total,const double *valid_x){
 double *before=malloc(total*sizeof(double));memcpy(before,pool,total*sizeof(double));
 int rc=qc_api.qc(ctx,x,n,out[0],caps[0],out[1],caps[1],out[2],caps[2],out[3],caps[3]);CHECK(rc==expected,"exported boundary status");
 if(expected!=0)CHECK(memcmp(before,pool,total*sizeof(double))==0,"entire caller pool unchanged on failure");
 free(before);
 if(ctx&&valid_x){double f[N],g[N*N],q[N],cap[N*N];CHECK(qc_api.qc(ctx,valid_x,13,f,13,g,169,q,13,cap,169)==0,"pre-native error does not poison");}
}
static void exported_boundaries(vbic_context *local,const double *x,uint32_t n,const char *logs){
 CHECK(n==13,"full13 boundary fixture");void *ctx=mirrors[index_of(local)].qc;
 size_t total=6*N*N;double *pool=malloc(total*sizeof(double));for(size_t i=0;i<total;i++)pool[i]=7654.25;
 double *base[4]={pool,pool+N*N,pool+2*N*N,pool+3*N*N};uint32_t sizes[4]={n,n*n,n,n*n},caps[4]={n,n*n,n,n*n};double *out[4];
 for(int target=0;target<4;target++){memcpy(out,base,sizeof(out));uint32_t shortCaps[4];memcpy(shortCaps,caps,sizeof(caps));shortCaps[target]--;boundary_call(ctx,x,n,out,shortCaps,VBIC_BUFFER,pool,total,x);out[target]=NULL;boundary_call(ctx,x,n,out,caps,VBIC_INPUT,pool,total,x);}
 memcpy(out,base,sizeof(out));boundary_call(NULL,x,n,out,caps,VBIC_INPUT,pool,total,NULL);boundary_call(ctx,NULL,n,out,caps,VBIC_INPUT,pool,total,x);
 boundary_call(ctx,x,0,out,caps,VBIC_BUFFER,pool,total,x);boundary_call(ctx,x,n-1,out,caps,VBIC_BUFFER,pool,total,x);boundary_call(ctx,x,UINT32_MAX,out,caps,VBIC_BUFFER,pool,total,x);
 for(int a=0;a<4;a++)for(int b=a+1;b<4;b++)for(int partial=0;partial<2;partial++){memcpy(out,base,sizeof(out));out[b]=out[a]+partial;boundary_call(ctx,x,n,out,caps,VBIC_INPUT,pool,total,x);}
 for(int a=0;a<4;a++){memcpy(out,base,sizeof(out));out[a]=(double*)x;boundary_call(ctx,x,n,out,caps,VBIC_INPUT,pool,total,x);out[a]=(double*)((unsigned char*)base[a]+1);boundary_call(ctx,x,n,out,caps,VBIC_INPUT,pool,total,x);out[a]=(double*)(UINTPTR_MAX-7u);boundary_call(ctx,x,n,out,caps,VBIC_INPUT,pool,total,x);out[a]=(double*)ctx;boundary_call(ctx,x,n,out,caps,VBIC_INPUT,pool,total,x);}
 memcpy(out,base,sizeof(out));double invalid[N];memcpy(invalid,x,n*sizeof(double));invalid[0]=NAN;boundary_call(ctx,invalid,n,out,caps,VBIC_INPUT,pool,total,x);invalid[0]=INFINITY;boundary_call(ctx,invalid,n,out,caps,VBIC_INPUT,pool,total,x);
 boundary_call(ctx,(double*)(UINTPTR_MAX-7u),n,out,caps,VBIC_INPUT,pool,total,x);
 /* Adjacent written extents are legal even when spare capacity tails overlap. */
 double *adjacent[4]={pool,pool+n,pool+n+n*n,pool+2*n+n*n};uint32_t spare[4]={n+5,n*n+5,n+5,n*n+5};boundary_call(ctx,x,n,adjacent,spare,VBIC_OK,pool,total,x);
 vbic_qc_info_v1 info;memset(&info,0xa5,sizeof(info));vbic_qc_info_v1 saved=info;
 CHECK(qc_api.info(ctx,31,&info)==VBIC_BUFFER&&memcmp(&info,&saved,sizeof(info))==0,"short metadata atomicity");
 CHECK(qc_api.info(ctx,32,NULL)==VBIC_INPUT,"null info");CHECK(qc_api.info(NULL,32,&info)==VBIC_INPUT&&memcmp(&info,&saved,sizeof(info))==0,"null context info atomicity");
 CHECK(qc_api.info(ctx,32,(vbic_qc_info_v1*)((unsigned char*)&info+1))==VBIC_INPUT,"unaligned metadata");CHECK(qc_api.info(ctx,32,(vbic_qc_info_v1*)(UINTPTR_MAX-7u))==VBIC_INPUT,"metadata address overflow");CHECK(qc_api.info(ctx,32,(vbic_qc_info_v1*)ctx)==VBIC_INPUT,"metadata cannot overwrite context");
 char path[1200];snprintf(path,sizeof(path),"%s/unprepared.log",logs);void *unprepared=NULL;CHECK(qc_api.create(1,path,&unprepared)==0,"unprepared create");CHECK(qc_api.info(unprepared,32,&info)==VBIC_STATE&&memcmp(&info,&saved,sizeof(info))==0,"unprepared info atomicity");boundary_call(unprepared,x,n,base,caps,VBIC_STATE,pool,total,NULL);qc_api.destroy(unprepared);
 /* Deterministic standard-library rand allocation fuzz; every byte remains
  * inside one live pool. Occupancy is an independent element-wise oracle. */
 unsigned char *occupied=malloc(total);for(int trial=0;trial<128;trial++){
  memset(occupied,0,total);for(size_t i=0;i<total;i++)pool[i]=7654.25;int overlap=0;
  for(int a=0;a<4;a++){size_t start=(size_t)(rand()%(int)(total-N*N));out[a]=pool+start;for(uint32_t j=0;j<sizes[a];j++){if(occupied[start+j])overlap=1;occupied[start+j]=1;}}
  boundary_call(ctx,x,n,out,caps,overlap?VBIC_INPUT:VBIC_OK,pool,total,x);
  if(!overlap)for(size_t i=0;i<total;i++)if(!occupied[i])CHECK(pool[i]==7654.25,"fuzz untouched capacity tails");
 }
 free(occupied);free(pool);printf("EXPORT_BOUNDARY full_n=13 allocated_span_cases=128 status=passed\n");
}
#define vbic_create mirror_create
#define vbic_set_real mirror_set
#define vbic_prepare mirror_prepare
#define vbic_destroy mirror_destroy
#define evaluate_dynamic exported_evaluate
static vbic_context *prepare(const char *dir,int polarity,int td,double m,int serial) {
 char path[1024];vbic_context *c=NULL;snprintf(path,sizeof(path),"%s/model-%d.log",dir,serial);
 CHECK(vbic_create(polarity,path,&c)==0,"create");if(!c)return NULL;
 const char *names[]={"rcx","rci","rbx","rbi","re","rs","rbp","cje","cjc","cjep","cjcp","cbeo","cbco","tf","tr","qco","gamm","isp","td","rth"};
 const double vals[]={1,2,3,4,1,2,5,1e-12,2e-12,3e-12,4e-12,5e-13,7e-13,1e-11,1e-10,1e-12,2e-11,1e-16,td?2e-11:0,300};
 for(int k=0;k<20;k++)CHECK(vbic_set_real(c,0,names[k],vals[k])==0,"set model");
 CHECK(vbic_set_real(c,0,"vef",100)==0,"vef");CHECK(vbic_set_real(c,0,"ver",50)==0,"ver");CHECK(vbic_set_real(c,0,"qtf",.2)==0,"qtf");CHECK(vbic_set_real(c,0,"wsp",.4)==0,"wsp");CHECK(vbic_set_real(c,1,"m",m)==0,"set m");uint32_t n=0;CHECK(vbic_prepare(c,27,0,&n)==0,"prepare");return c;
}
static void bias(vbic_context *c,double *x,int polarity,int reverse) {
 for(uint32_t k=0;k<c->count;k++){
  const char *s=c->names[k+1];double v=0;
  if(!strcmp(s,"c")||!strcmp(s,"collector")||!strcmp(s,"collCI"))v=reverse?.12:1.1;
  else if(!strcmp(s,"b")||!strcmp(s,"base")||!strcmp(s,"baseBI"))v=reverse?.65:.72;
  else if(!strcmp(s,"baseBP"))v=.1;
  else if(!strcmp(s,"substrate")||!strcmp(s,"s"))v=-.2;
  else if(!strcmp(s,"xf1")||!strcmp(s,"xf2"))v=3e-5;
  x[k]=(!strcmp(s,"xf1")||!strcmp(s,"xf2"))?v:polarity*v;
 }
}
/* Supported concurrency pattern: TWO independently prepared contexts, ONE
 * external mutex covering all actual calls into their shared QC module. */
typedef struct {CRITICAL_SECTION *gate;void *ctx;uint32_t n;double x[N],f[N],g[N*N],q[N],cap[N*N];} serialized_input;
static DWORD WINAPI serialized_worker(void *argument){
 serialized_input *input=argument;double f[N],g[N*N],q[N],cap[N*N];
 for(int step=0;step<32;step++){
  EnterCriticalSection(input->gate);
  int rc=qc_api.qc(input->ctx,input->x,input->n,f,input->n,g,input->n*input->n,q,input->n,cap,input->n*input->n);
  CHECK(rc==0,"externally serialized concurrent model call");
  if(!rc){CHECK(memcmp(f,input->f,input->n*sizeof(double))==0,"serialized F stable");CHECK(memcmp(g,input->g,input->n*input->n*sizeof(double))==0,"serialized G stable");CHECK(memcmp(q,input->q,input->n*sizeof(double))==0,"serialized Q stable");CHECK(memcmp(cap,input->cap,input->n*input->n*sizeof(double))==0,"serialized C stable");}
  LeaveCriticalSection(input->gate);
 }
 return 0;
}
static void serialized_trials(vbic_context *first,vbic_context *second,const double *x,uint32_t n){
 CRITICAL_SECTION gate;InitializeCriticalSection(&gate);serialized_input data[2];memset(data,0,sizeof(data));
 vbic_context *contexts[2]={first,second};HANDLE threads[2]={0};
 for(int i=0;i<2;i++){data[i].gate=&gate;data[i].ctx=mirrors[index_of(contexts[i])].qc;data[i].n=n;memcpy(data[i].x,x,n*sizeof(double));CHECK(qc_api.qc(data[i].ctx,x,n,data[i].f,n,data[i].g,n*n,data[i].q,n,data[i].cap,n*n)==0,"serial baseline");threads[i]=CreateThread(NULL,0,serialized_worker,&data[i],CREATE_SUSPENDED,NULL);CHECK(threads[i]!=NULL,"create serialized test worker");}
 if(threads[0]&&threads[1]){ResumeThread(threads[0]);ResumeThread(threads[1]);DWORD done=WaitForMultipleObjects(2,threads,TRUE,30000);CHECK(done==WAIT_OBJECT_0,"serialized workers completed");if(done!=WAIT_OBJECT_0)exit(4);}
 for(int i=0;i<2;i++)if(threads[i])CloseHandle(threads[i]);DeleteCriticalSection(&gate);
 printf("SERIALIZATION contexts=2 external_mutex=1 calls=64 lockfree_claim=none\n");
}
int main(int argc,char **argv) {
 if(argc!=4)return 2;legacy_api=load_api(argv[1],0);qc_api=load_api(argv[2],1);argv[1]=argv[3];srand(20261202u);printf("RANDOM seed=20261202 generator=MSVCRT_rand directions_per_case=32 all_vectors_retained\n");int serial=0;double max_fd=0,max_fg=0;
 for(int pol=-1;pol<=1;pol+=2)for(int td=0;td<2;td++)for(int reverse=0;reverse<2;reverse++){
  vbic_context *c=prepare(argv[1],pol,td,1,++serial);if(!c)continue;uint32_t n=c->count;
  double x[N],f[N],g[N*N],q[N],cap[N*N],df[N],dg[N*N];bias(c,x,pol,reverse);
  CHECK(vbic_evaluate_dc(c,x,n,df,n,dg,n*n)==0,"baseline dc");
  int status=evaluate_dynamic(c,x,n,f,g,q,cap);CHECK(status==0,"dynamic available");
  if(status==0){
   if(pol==1&&td==1&&reverse==0)exported_boundaries(c,x,n,argv[1]);
   for(uint32_t k=0;k<n;k++){CHECK(f[k]==df[k],"F unchanged");max_fg=fmax(max_fg,fabs(f[k]-df[k]));}
   for(uint32_t k=0;k<n*n;k++)CHECK(g[k]==dg[k],"G unchanged");
   for(uint32_t j=0;j<n;j++){
    double plus[N],minus[N],fp[N],gp[N*N],qp[N],cp[N*N],fm[N],gm[N*N],qm[N],cm[N*N];memcpy(plus,x,n*sizeof(double));memcpy(minus,x,n*sizeof(double));
    double h=2e-6;plus[j]+=h;minus[j]-=h;
    CHECK(evaluate_dynamic(c,plus,n,fp,gp,qp,cp)==0,"plus trial");CHECK(evaluate_dynamic(c,minus,n,fm,gm,qm,cm)==0,"minus trial");
    for(uint32_t i=0;i<n;i++){double d=(qp[i]-qm[i])/(2*h),err=fabs(d-cap[i*n+j]),bound=2e-19+2e-6*fmax(fabs(d),fabs(cap[i*n+j]));max_fd=fmax(max_fd,err);if(err>bound)printf("FD pol=%d td=%d reverse=%d row=%s col=%s d=%.17g C=%.17g err=%.3g bound=%.3g\n",pol,td,reverse,c->names[i+1],c->names[j+1],d,cap[i*n+j],err,bound);CHECK(err<=bound,"Q finite difference");}
   }
   /* Standard-library seeded random directions challenge coupled derivatives,
    * complementing independent coordinate differences. Retain every vector. */
   for(int draw=0;draw<32;draw++){
    double plus[N],minus[N],direction[N],fp[N],gp[N*N],qp[N],cp[N*N],fm[N],gm[N*N],qm[N],cm[N*N];double h=2e-6;
    printf("DIRECTION pol=%d td=%d reverse=%d draw=%d",pol,td,reverse,draw);
    for(uint32_t j=0;j<n;j++){direction[j]=(rand()%2001-1000)/1000.;plus[j]=x[j]+h*direction[j];minus[j]=x[j]-h*direction[j];printf(" %.17g",direction[j]);}printf("\n");
    CHECK(evaluate_dynamic(c,plus,n,fp,gp,qp,cp)==0,"random plus");CHECK(evaluate_dynamic(c,minus,n,fm,gm,qm,cm)==0,"random minus");
    for(uint32_t i=0;i<n;i++){double expected=0;for(uint32_t j=0;j<n;j++)expected+=cap[i*n+j]*direction[j];double actual=(qp[i]-qm[i])/(2*h),err=fabs(actual-expected);max_fd=fmax(max_fd,err);CHECK(err<=3e-19+3e-6*fmax(fabs(actual),fabs(expected)),"seeded coupled Q derivative");}
   }
   CHECK(evaluate_dynamic(c,x,n,f,g,q,cap)==0,"restore fixed bias");
   /* Electrical charge conservation excludes current-normalized TD rows.
    * Translation of ALL electrical coordinates is the model's gauge symmetry;
    * normalized TD and ambient temperature coordinates stay fixed. */
   double total_q=0,total_scale=0;int roles[N];
   for(uint32_t i=0;i<n;i++){vbic_node_role(c,i,&roles[i]);if(!roles[i]){total_q+=q[i];total_scale+=fabs(q[i]);}}
   CHECK(fabs(total_q)<=1e-26+2e-14*total_scale,"electrical Q conservation excludes TD");
   for(uint32_t j=0;j<n;j++){double sum=0,scale=0;for(uint32_t i=0;i<n;i++)if(!roles[i]){sum+=cap[i*n+j];scale+=fabs(cap[i*n+j]);}CHECK(fabs(sum)<=1e-26+2e-14*scale,"electrical dQ conservation");}
   double translated[N],gf[N],gg[N*N],gq[N],gc[N*N];
   for(uint32_t j=0;j<n;j++)translated[j]=x[j]+(roles[j]?0:.375);
   CHECK(evaluate_dynamic(c,translated,n,gf,gg,gq,gc)==0,"electrical gauge trial");
   for(uint32_t i=0;i<n;i++){CHECK(fabs(gq[i]-q[i])<=1e-26+2e-13*fabs(q[i]),"gauge Q invariance");double sum=0,scale=0;for(uint32_t j=0;j<n;j++){CHECK(fabs(gc[i*n+j]-cap[i*n+j])<=1e-26+2e-13*fabs(cap[i*n+j]),"gauge C invariance");if(!roles[j]){sum+=cap[i*n+j];scale+=fabs(cap[i*n+j]);}}CHECK(fabs(sum)<=1e-26+2e-14*scale,"electrical gauge derivative");}
   CHECK(evaluate_dynamic(c,x,n,f,g,q,cap)==0,"restore after gauge");
   VBICinstance *ih=c->instance;
   CHECK(c->states[ih->VBICqbcp]!=0.,"nonzero substrate charge witness");
   double overlap_be=pol*c->states[ih->VBICqbeo],overlap_bc=pol*c->states[ih->VBICqbco];
   CHECK(overlap_be!=0.&&fabs(overlap_be-5e-13*(x[ih->VBICbaseNode-1]-x[ih->VBICemitNode-1]))<1e-26,"independent BE overlap law");
   CHECK(overlap_bc!=0.&&fabs(overlap_bc-7e-13*(x[ih->VBICbaseNode-1]-x[ih->VBICcollNode-1]))<1e-26,"independent BC overlap law");
   if(td){int a=ih->VBICxf1Node-1,b=ih->VBICxf2Node-1;CHECK(q[a]==2e-11*x[a],"independent TD1 charge");CHECK(q[b]==2e-11*x[b]/3,"independent TD2 charge");CHECK(cap[a*n+a]==2e-11,"independent TD1 derivative");CHECK(cap[b*n+b]==2e-11/3,"independent TD2 derivative");}
   printf("DERIVATIVES pol=%d td=%d reverse=%d Qbe_Vbci=%.17g Qbep_Vbci=%.17g\n",pol,td,reverse,c->states[c->instance->VBICcqbeci],c->states[c->instance->VBICcqbepci]);
   CHECK(c->states[c->instance->VBICcqbeci]!=0.,"nonzero intrinsic cross witness");
   CHECK(c->states[c->instance->VBICcqbepci]!=0.,"nonzero parasitic cross witness");
   for(uint32_t k=0;k<n;k++){int role=0;vbic_node_role(c,k,&role);printf("REFERENCE_COORD pol=%d td=%d reverse=%d index=%u name=%s role=%s x_unit=%s F_unit=A Q_unit=%s thermal=ambient_only\n",pol,td,reverse,k,c->names[k+1],role?"normalized_excess_phase":"electrical_potential",role?"A":"V",role?"A*s":"C");}
   /* PZ is a separate upstream stamp implementation, exercised without its
    * analysis/root runtime. Check both real and imaginary complex-s entries. */
   for(int sample=0;sample<3;sample++){
    SPcomplex z;z.real=sample==0?0:sample==1?2.5:-3.0;z.imag=sample==0?1:sample==1?7.0:0.25;
    memset(c->matrix,0,sizeof(c->matrix));active=c;int rc=VBICpzLoad((GENmodel*)c->model,&c->circuit,&z);active=NULL;CHECK(rc==0,"PZ stamp");
    for(uint32_t i=0;i<n;i++)for(uint32_t j=0;j<n;j++){
     double real=c->matrix[i+1][j+1][0],imag=c->matrix[i+1][j+1][1],er=g[i*n+j]+z.real*cap[i*n+j],ei=z.imag*cap[i*n+j];
     CHECK(fabs(real-er)<=1e-14+2e-13*fabs(er),"PZ real matches G+sC");CHECK(fabs(imag-ei)<=1e-27+2e-13*fabs(ei),"PZ imaginary matches G+sC");
    }
   }
   vbic_context *twice=prepare(argv[1],pol,td,2,++serial);double f2[N],g2[N*N],q2[N],c2[N*N];CHECK(twice&&twice->count==n,"M2 topology");
   if(twice){CHECK(evaluate_dynamic(twice,x,n,f2,g2,q2,c2)==0,"M2 dynamic");double fd[N],gd[N*N];CHECK(vbic_evaluate_dc(twice,x,n,fd,n,gd,n*n)==0,"M2 dc");
    for(uint32_t i=0;i<n;i++){int role=0;vbic_node_role(c,i,&role);CHECK(f2[i]==fd[i],"M2 F dc");double scale=role?1:2;CHECK(fabs(q2[i]-scale*q[i])<1e-26+1e-13*fabs(q2[i]),"Q multiplicity normalization");
     for(uint32_t j=0;j<n;j++){CHECK(g2[i*n+j]==gd[i*n+j],"M2 G dc");CHECK(fabs(c2[i*n+j]-scale*cap[i*n+j])<1e-26+1e-13*fabs(c2[i*n+j]),"C multiplicity normalization");}}
    if(pol==1&&td==1&&reverse==0)serialized_trials(c,twice,x,n);
    for(uint32_t j=0;j<n;j++){
     double plus[N],minus[N],fp[N],gp[N*N],qp[N],cp[N*N],fm[N],gm[N*N],qm[N],cm[N*N];memcpy(plus,x,n*sizeof(double));memcpy(minus,x,n*sizeof(double));double h=2e-6;plus[j]+=h;minus[j]-=h;
     CHECK(evaluate_dynamic(twice,plus,n,fp,gp,qp,cp)==0,"M2 plus trial");CHECK(evaluate_dynamic(twice,minus,n,fm,gm,qm,cm)==0,"M2 minus trial");
     for(uint32_t i=0;i<n;i++){double d=(qp[i]-qm[i])/(2*h),err=fabs(d-c2[i*n+j]);max_fd=fmax(max_fd,err);CHECK(err<=2e-19+2e-6*fmax(fabs(d),fabs(c2[i*n+j])),"M2 Q finite difference");}
    }
    vbic_destroy(twice);
   }
   /* An active thermal coordinate is explicitly outside this proof contract. */
   int saved_thermal=c->instance->VBICtempNode;GENnode((GENinstance*)c->instance)[4]=1;
   CHECK(evaluate_dynamic(c,x,n,f,g,q,cap)==VBIC_UNSUPPORTED,"active thermal coordinate refused");GENnode((GENinstance*)c->instance)[4]=saved_thermal;
   /* Every malformed input preserves output canaries and usable model state. */
   double sentinel[N*N];for(int k=0;k<N*N;k++)sentinel[k]=12345.25;
   CHECK(evaluate_checked(c,x,n,sentinel,n-1,sentinel,n*n,sentinel,n,sentinel,n*n)==VBIC_BUFFER,"F capacity");
   CHECK(evaluate_checked(c,x,n,sentinel,n,sentinel,n*n-1,sentinel,n,sentinel,n*n)==VBIC_BUFFER,"G capacity");
   CHECK(evaluate_checked(c,x,n,sentinel,n,sentinel,n*n,sentinel,n-1,sentinel,n*n)==VBIC_BUFFER,"Q capacity");
   CHECK(evaluate_checked(c,x,n,sentinel,n,sentinel,n*n,sentinel,n,sentinel,n*n-1)==VBIC_BUFFER,"C capacity");
   CHECK(evaluate_checked(c,x,n-1,sentinel,n,sentinel,n*n,sentinel,n,sentinel,n*n)==VBIC_BUFFER,"node count");
   CHECK(evaluate_checked(NULL,x,n,f,n,g,n*n,q,n,cap,n*n)==VBIC_INPUT,"null handle");
   CHECK(evaluate_checked(c,NULL,n,f,n,g,n*n,q,n,cap,n*n)==VBIC_INPUT,"null bias");
   double bad[N];memcpy(bad,x,n*sizeof(double));bad[0]=NAN;CHECK(evaluate_dynamic(c,bad,n,sentinel,sentinel,sentinel,sentinel)==VBIC_INPUT,"NaN bias");
   bad[0]=INFINITY;CHECK(evaluate_dynamic(c,bad,n,sentinel,sentinel,sentinel,sentinel)==VBIC_INPUT,"infinite bias");
   for(int k=0;k<N*N;k++)CHECK(sentinel[k]==12345.25,"malformed outputs unchanged");
   CHECK(evaluate_dynamic(c,x,n,f,g,q,cap)==0,"valid after malformed");
   /* Deliberate finite-model overflow is an actual native evaluation failure,
    * not a test shim. Recreate ownership after failure and prove a valid trial. */
   for(uint32_t k=0;k<n;k++)bad[k]=x[k];for(uint32_t k=0;k<n;k++)if(strstr(c->names[k+1],"base")||!strcmp(c->names[k+1],"b"))bad[k]=pol*100.;
   int failed=evaluate_dynamic(c,bad,n,sentinel,sentinel,sentinel,sentinel);CHECK(failed!=0,"native overflow refused");CHECK(c->phase==2,"failed handle poisoned");
   for(int k=0;k<N*N;k++)CHECK(sentinel[k]==12345.25,"native failure outputs unchanged");
   CHECK(evaluate_dynamic(c,x,n,f,g,q,cap)==VBIC_STATE,"failed handle cannot reuse");
   vbic_context *recovered=prepare(argv[1],pol,td,1,++serial);CHECK(recovered&&evaluate_dynamic(recovered,x,n,f,g,q,cap)==0,"recreated handle recovery");vbic_destroy(recovered);
   printf("CASE pol=%d td=%d reverse=%d nodes=%u native_failure=%d\n",pol,td,reverse,n,failed);
  }
  vbic_destroy(c);
 }
 printf("SUMMARY checks=%d failures=%d max_abs_Q_jacobian_error=%.17g max_abs_F_difference=%.17g\n",checks,failures,max_fd,max_fg);return failures?1:0;
}
