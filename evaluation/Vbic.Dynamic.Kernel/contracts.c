#include "provider.c"
#include "dynamic.c"
static int checks=0,failures=0;
#define CHECK(e,msg) do {++checks;if(!(e)){++failures;printf("FAIL %s line=%d\n",msg,__LINE__);}}while(0)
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
int main(int argc,char **argv) {
 if(argc!=2)return 2;srand(20261202u);printf("RANDOM seed=20261202 generator=MSVCRT_rand directions_per_case=32 all_vectors_retained\n");int serial=0;double max_fd=0,max_fg=0;
 for(int pol=-1;pol<=1;pol+=2)for(int td=0;td<2;td++)for(int reverse=0;reverse<2;reverse++){
  vbic_context *c=prepare(argv[1],pol,td,1,++serial);if(!c)continue;uint32_t n=c->count;
  double x[N],f[N],g[N*N],q[N],cap[N*N],df[N],dg[N*N];bias(c,x,pol,reverse);
  CHECK(vbic_evaluate_dc(c,x,n,df,n,dg,n*n)==0,"baseline dc");
  int status=evaluate_dynamic(c,x,n,f,g,q,cap);CHECK(status==0,"dynamic available");
  if(status==0){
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
   for(uint32_t k=0;k<n;k++){int role=0;vbic_node_role(c,k,&role);printf("COORD pol=%d td=%d reverse=%d index=%u name=%s role=%s x_unit=%s F_unit=A Q_unit=%s thermal=ambient_only\n",pol,td,reverse,k,c->names[k+1],role?"normalized_excess_phase":"electrical_potential",role?"A":"V",role?"A*s":"C");}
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
