/* Experimental GP model-only owner, derived from our BSIM1 facade. Upstream
 * equations are unchanged. No parser, circuit/Newton or foreign solver is linked. */
#include "provider.h"
#include "ngspice/ngspice.h"
#include "ngspice/cktdefs.h"
#include "ngspice/smpdefs.h"
#include "ngspice/ftedefs.h"
#include "bjtdefs.h"
#include "ngspice/const.h"
#include "ngspice/sperror.h"
#include <float.h>
#include <stdarg.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef fopen
#define N 64
#define S 512
struct gp_context {
    /* First member permits private callback recovery, never public ABI exposure. */
    CKTcircuit circuit;
    SMPmatrix sparse;
    BJTmodel *model;
    BJTinstance *instance;
    double matrix[N][N][2],rhs[N],bias[N],states[S];
    CKTnode nodes[N];
    char names[N][24],error[512];
    uint32_t count;
    int phase,fatal,integrations,constant_base;
    unsigned char seen[2][2048];
};
/* Each handle has one owner at a time; TLS routes context-free diagnostics. */
#ifdef _MSC_VER
static __declspec(thread) gp_context *active;
#else
static _Thread_local gp_context *active;
#endif
static void diagnostic(int severity,char *message,IFuid *names);
static void diagnosticf(int severity,const char *format,...);
/* Immutable after loader initialization: independent C context creation must
 * never write shared frontend/task metadata, even when values are identical. */
static TSKtask empty_task;
static struct circ empty_circuit={.ci_curTask=&empty_task};
struct circ *ft_curckt=&empty_circuit;
static struct IFfrontEnd frontend={.IFerror=diagnostic,.IFerrorf=diagnosticf};
struct IFfrontEnd *SPfrontEnd=&frontend;
/* Exact pinned ngspice main.c/sharedspice.c initialization, not a rounded or
 * newer physical-constant substitution. BJTload uses vt0 in diode laws/limiters. */
double CONSTroot2=CONSTsqrt2;
double CONSTKoverQ=CONSTboltz/CHARGE;
double CONSTe=CONSTnap;
double CONSTvt0=CONSTboltz*REFTEMP/CHARGE;
extern int BJTsetup(SMPmatrix*,GENmodel*,CKTcircuit*,int*);
extern int BJTtemp(GENmodel*,CKTcircuit*);
extern int BJTload(GENmodel*,CKTcircuit*);
extern int BJTmParam(int,IFvalue*,GENmodel*);
extern int BJTparam(int,IFvalue*,GENinstance*,IFvalue*);
extern IFparm BJTmPTable[],BJTpTable[];
extern int BJTmPTSize,BJTpTSize;
static int fail(gp_context *c,int code,const char *message) {
    if(c)snprintf(c->error,sizeof(c->error),"%s",message);return code;
}
static int copy_text(const char *value,char *out,uint32_t capacity) {
    size_t length=strlen(value);if(!out||capacity<=length)return GP_BUFFER;
    memcpy(out,value,length+1);return GP_OK;
}
static void diagnostic(int severity,char *message,IFuid *names) {
    (void)names;if(active){fail(active,GP_MODEL,message);if(severity&ERR_FATAL)active->fatal=1;}
}
/* Current ngspice uses the formatted callback on fatal geometry paths. Binding
 * only the legacy IFerror callback would turn a model refusal into a crash. */
static void diagnosticf(int severity,const char *format,...) {
    char text[512];va_list arguments;va_start(arguments,format);
    vsnprintf(text,sizeof(text),format,arguments);va_end(arguments);
    diagnostic(severity,text,NULL);
}
double *SMPmakeElt(SMPmatrix *matrix,int row,int column) {
    gp_context *c=(gp_context*)matrix->SPmatrix;
    if(!c||row<0||column<0||row>=N||column>=N)return NULL;
    return c->matrix[row][column];
}
int CKTmkVolt(CKTcircuit *circuit,CKTnode **out,IFuid instance,char *suffix) {
    gp_context *c=(gp_context*)circuit;(void)instance;
    if(!out||c->count+1>=N||strlen(suffix)>=sizeof(c->names[0]))return E_NOMEM;
    ++c->count;c->nodes[c->count].number=(int)c->count;*out=&c->nodes[c->count];
    strcpy(c->names[c->count],suffix);return OK;
}
int CKTdltNNum(CKTcircuit *c,int node) { (void)c;(void)node;return OK; }
int NIintegrate(CKTcircuit *c,double *g,double *i,double cap,int state) {
    (void)g;(void)i;(void)cap;(void)state;++((gp_context*)c)->integrations;return E_BADPARM;
}
uint32_t gp_abi_version(void) { return 0x00010001u; }
uint32_t gp_source_lineage(void) { return 0x00470110u; }
/* Upstream setup asks for nodeset metadata. Our fixed-bias DC owner has real
 * terminal identities and zero nodeset hints; it does not invent blank nodes. */
int CKTinst2Node(CKTcircuit *ckt,void *instance,int terminal,CKTnode **node,IFuid *name) {
    gp_context *c=(gp_context*)ckt;
    if(!c||!instance||!node||!name||terminal<1||terminal>4)return E_NOTERM;
    int number=GENnode((GENinstance*)instance)[terminal-1];
    if(number<1||(uint32_t)number>c->count)return E_NOTFOUND;
    c->nodes[number].number=number;c->nodes[number].name=c->names[number];
    *node=&c->nodes[number];*name=c->names[number];return OK;
}
int gp_create(int polarity,gp_context **out) {
    gp_context *c;
    if(!out)return GP_INPUT;*out=NULL;
    if(polarity!=1&&polarity!=-1)return GP_INPUT;
    c=calloc(1,sizeof(*c));if(!c)return GP_MEMORY;
    c->model=calloc(1,sizeof(*c->model));c->instance=calloc(1,sizeof(*c->instance));
    if(!c->model||!c->instance){gp_destroy(c);return GP_MEMORY;}
    c->count=4;
    strcpy(c->names[1],"c");strcpy(c->names[2],"b");strcpy(c->names[3],"e");strcpy(c->names[4],"s");
    ((GENmodel*)c->model)->GENinstances=(GENinstance*)c->instance;
    ((GENmodel*)c->model)->GENmodName="model";
    c->model->BJTtype=polarity;
    ((GENinstance*)c->instance)->GENmodPtr=(GENmodel*)c->model;
    ((GENinstance*)c->instance)->GENname="q1";
    /* GENnode is upstream's documented initialization view of const terminals. */
    for(int terminal=0;terminal<4;terminal++)GENnode((GENinstance*)c->instance)[terminal]=terminal+1;
    c->sparse.SPmatrix=(MatrixFrame*)c;c->circuit.CKTrhs=c->rhs;
    c->circuit.CKTrhsOld=c->bias;c->circuit.CKTstate0=c->states;

    *out=c;return GP_OK;
}
void gp_destroy(gp_context *c) {
    if(!c)return;


    free(c->instance);free(c->model);free(c);
}
static int kind_of(IFparm *p) {
    int type=p->dataType&IF_VARTYPES;if(!(p->dataType&IF_SET)||!strcmp(p->keyword,"npn")||!strcmp(p->keyword,"pnp"))return 0;

    return type==IF_REAL?GP_REAL:type==IF_INTEGER?GP_INTEGER:type==IF_FLAG?GP_FLAG:0;
}
static IFparm *table_for(int scope,int *size) {
    if(scope==0){*size=BJTmPTSize;return BJTmPTable;}
    if(scope==1){*size=BJTpTSize;return BJTpTable;}*size=0;return NULL;
}
int gp_parameter_count(int scope,uint32_t *out) {
    int size;uint32_t count=0;IFparm *table=table_for(scope,&size);if(!table||!out)return GP_INPUT;
    for(int i=0;i<size;i++)if(kind_of(&table[i]))++count;*out=count;return GP_OK;
}
int gp_parameter_info(int scope,uint32_t index,char *name,uint32_t capacity,int *kind,int *parameter_id) {
    int size;uint32_t at=0;IFparm *table=table_for(scope,&size);if(!table||!kind||!parameter_id)return GP_INPUT;
    for(int i=0;i<size;i++)if(kind_of(&table[i])&&at++==index){
        int status=copy_text(table[i].keyword,name,capacity);if(!status){*kind=kind_of(&table[i]);if(parameter_id)*parameter_id=table[i].id;}return status;
    }
    return GP_INPUT;
}
static int set_parameter(gp_context *c,int scope,const char *name,double value,int integer) {
    int size;IFparm *table;IFvalue v={0};
    if(!c||!name||!name[0]||!isfinite(value))return GP_INPUT;
    if(c->phase)return fail(c,GP_STATE,"Parameters are frozen or model failed");
    table=table_for(scope,&size);if(!table)return fail(c,GP_INPUT,"Invalid parameter scope");
    for(int i=0;i<size;i++)if(!strcmp(table[i].keyword,name)&&kind_of(&table[i])){
        int kind=kind_of(&table[i]),status;
        if(integer?(kind!=GP_INTEGER&&kind!=GP_FLAG):kind!=GP_REAL)return fail(c,GP_INPUT,"Wrong scalar type");

        if(table[i].id<0||table[i].id>=2048||c->seen[scope][table[i].id])return fail(c,GP_INPUT,"Duplicate/aliased parameter");
        if(integer&&kind==GP_FLAG&&value!=0&&value!=1)return fail(c,GP_INPUT,"Flag must be0 or1");
        if(scope==1&&(!strcmp(name,"area")||!strcmp(name,"areab")||!strcmp(name,"areac")||!strcmp(name,"m"))&&value<=0)return fail(c,GP_INPUT,"Area and multiplicity must be positive");
        if((!strcmp(name,"temp")||!strcmp(name,"tnom")||!strcmp(name,"tref"))&&value<=-273.15)return fail(c,GP_INPUT,"Celsius temperature below absolute zero");
        if(scope==0&&(!strcmp(name,"rb")||!strcmp(name,"rbm")||!strcmp(name,"rc")||!strcmp(name,"re"))&&value<0)return fail(c,GP_INPUT,"Resistance must be nonnegative");
        if(scope==0&&(!strcmp(name,"is")||!strcmp(name,"bf")||!strcmp(name,"br")||!strcmp(name,"nf")||!strcmp(name,"nr")||!strcmp(name,"ne")||!strcmp(name,"nc"))&&value<=0)return fail(c,GP_INPUT,"Positive device parameter required");
        if(integer)v.iValue=(int)value;else v.rValue=value;
        status=scope==0?BJTmParam(table[i].id,&v,(GENmodel*)c->model):BJTparam(table[i].id,&v,(GENinstance*)c->instance,NULL);
        if(!status)c->seen[scope][table[i].id]=1;
        return status?fail(c,GP_MODEL,"Upstream parameter setter refused input"):GP_OK;
    }
    return fail(c,GP_UNSUPPORTED,"Unknown or non-scalar parameter");
}
int gp_set_real(gp_context *c,int scope,const char *name,double value) { return set_parameter(c,scope,name,value,0); }
int gp_set_integer(gp_context *c,int scope,const char *name,int32_t value) { return set_parameter(c,scope,name,(double)value,1); }
int gp_prepare(gp_context *c,double temperature,double gmin,uint32_t *nodes) {
    int states=0,status;
    if(!c||!nodes||!isfinite(temperature)||temperature<=-273.15||!isfinite(gmin)||gmin<0)return GP_INPUT;
    if(c->phase)return fail(c,GP_STATE,"Model setup is one-shot");
    c->phase=2;
    if(c->model->BJTintCollResistGiven)return fail(c,GP_UNSUPPORTED,"RCO presence/quasi-saturation topology outside DC profile");
    c->circuit.CKTtemp=temperature+273.15;c->circuit.CKTnomTemp=300.15;
    c->circuit.CKTgmin=gmin;c->circuit.CKTreltol=1e-3;c->circuit.CKTabstol=1e-12;c->circuit.CKTvoltTol=1e-6;
    active=c;status=BJTsetup(&c->sparse,(GENmodel*)c->model,&c->circuit,&states);
    if(!status&&states>0&&states<S)status=BJTtemp((GENmodel*)c->model,&c->circuit);else status=E_BADPARM;
    active=NULL;
    if(status||c->fatal)return fail(c,GP_MODEL,"Model setup/temperature check failed");
    BJTinstance*h=c->instance;
    if(!isfinite(h->BJTtbaseResist)||h->BJTtbaseResist<0||!isfinite(h->BJTtminBaseResist)||h->BJTtminBaseResist<0||!isfinite(h->BJTtcollectorConduct)||!isfinite(h->BJTtemitterConduct)||!isfinite(h->BJTtemp)||h->BJTtemp<=0||!isfinite(c->model->BJTtnom)||c->model->BJTtnom<=0||!isfinite(h->BJTtBetaF)||h->BJTtBetaF<=0||!isfinite(h->BJTtBetaR)||h->BJTtBetaR<=0||!isfinite(h->BJTBEtSatCur)||h->BJTBEtSatCur<=0||!isfinite(h->BJTBCtSatCur)||h->BJTBCtSatCur<=0)return fail(c,GP_MODEL,"Nonfinite or underflowed DC preprocessing");
    c->constant_base=c->instance->BJTtbaseResist==c->instance->BJTtminBaseResist;
    c->phase=1;*nodes=c->count;return GP_OK;
}
int gp_intrinsic_nodes(gp_context*c,uint32_t*out,uint32_t capacity){if(!c||!out)return GP_INPUT;if(c->phase!=1)return GP_STATE;if(capacity<4)return GP_BUFFER;int ids[4]={c->instance->BJTcolPrimeNode,c->instance->BJTbasePrimeNode,c->instance->BJTemitPrimeNode,c->instance->BJTsubstConNode};for(int i=0;i<4;i++)if(ids[i]<1||(uint32_t)ids[i]>c->count)return fail(c,GP_MODEL,"Invalid native intrinsic-node alias");for(int i=0;i<4;i++)out[i]=(uint32_t)ids[i]-1;return GP_OK;}
int gp_node_name(gp_context *c,uint32_t index,char *name,uint32_t capacity) {
    if(!c)return GP_INPUT;if(c->phase!=1)return GP_STATE;
    if(index>=c->count)return GP_INPUT;return copy_text(c->names[index+1],name,capacity);
}
/* Reject overlap/uintptr wrap before touching either scratch or public buffers.
 * Required spans are bounded by the checked topology, not unchecked capacity. */
static int overlap(const void*a,size_t na,const void*b,size_t nb){uintptr_t x=(uintptr_t)a,y=(uintptr_t)b;if(x>UINTPTR_MAX-na||y>UINTPTR_MAX-nb)return 1;return x<y+nb&&y<x+na;}
static int evaluate_native(gp_context *c,const double *bias,uint32_t nodes,double *f,uint32_t f_capacity,double *g,uint32_t g_capacity) {
    BJTinstance *h;double expected[5],residual[N],type;int locations[5],status;
    if(!c||!bias||!f||!g)return GP_INPUT;
    if(c->phase!=1)return fail(c,GP_STATE,"Model is not ready");
    if(nodes!=c->count||f_capacity<nodes||g_capacity<nodes*nodes)return fail(c,GP_BUFFER,"Complete topology and output capacity required");
    if(overlap(bias,nodes*sizeof(double),f,nodes*sizeof(double))||overlap(bias,nodes*sizeof(double),g,nodes*nodes*sizeof(double))||overlap(f,nodes*sizeof(double),g,nodes*nodes*sizeof(double)))return fail(c,GP_INPUT,"Overlapping/overflowed buffer spans");
    for(uint32_t i=0;i<nodes;i++)if(!isfinite(bias[i]))return fail(c,GP_INPUT,"Nonfinite local-node voltage");
    memset(c->states,0,sizeof(c->states));memset(c->matrix,0,sizeof(c->matrix));memset(c->rhs,0,sizeof(c->rhs));
    c->bias[0]=0;for(uint32_t i=0;i<nodes;i++)c->bias[i+1]=bias[i];
    h=c->instance;type=c->model->BJTtype;
#define D(a,b) (type*(c->bias[(a)]-c->bias[(b)]))
    { int l[5]={h->BJTvbe,h->BJTvbc,h->BJTvbcx,h->BJTvsub,h->BJTvbx};
      double e[5]={D(h->BJTbasePrimeNode,h->BJTemitPrimeNode),D(h->BJTbasePrimeNode,h->BJTcolPrimeNode),D(h->BJTbasePrimeNode,h->BJTcollCXNode),c->model->BJTsubs*D(h->BJTsubstNode,h->BJTsubstConNode),D(h->BJTbaseNode,h->BJTcolPrimeNode)};
      memcpy(locations,l,sizeof(l));memcpy(expected,e,sizeof(e)); }
#undef D
    /* Finite absolute voltages can still overflow their differences. Refuse
     * before the upstream model mutates its cached fields or faults the handle. */
    for(int i=0;i<5;i++)if(!isfinite(expected[i]))return fail(c,GP_INPUT,"Nonfinite terminal-voltage difference");
    for(int i=0;i<5;i++)c->states[locations[i]]=expected[i];
    c->fatal=c->integrations=c->circuit.CKTnoncon=0;c->circuit.CKTbypass=0;c->circuit.CKTmode=MODEDCOP|MODEINITFLOAT;
    active=c;status=BJTload((GENmodel*)c->model,&c->circuit);active=NULL;
    if(status||c->fatal||c->integrations){c->phase=2;return fail(c,GP_MODEL,"DC evaluation failed");}
    for(int i=0;i<5;i++)if(fabs(c->states[locations[i]]-expected[i])>8*DBL_EPSILON*fmax(1,fabs(expected[i]))){c->phase=2;return fail(c,GP_MODEL,"Upstream limiting changed supplied fixed bias");}
    for(uint32_t i=1;i<=nodes;i++){
        residual[i]=-c->rhs[i];
        for(uint32_t j=1;j<=nodes;j++){double value=c->matrix[i][j][0];if(!isfinite(value)){c->phase=2;return fail(c,GP_MODEL,"Nonfinite current Jacobian");}residual[i]+=value*c->bias[j];}
        if(!isfinite(residual[i])){c->phase=2;return fail(c,GP_MODEL,"Nonfinite current residual");}
    }
    /* Publish only after the complete local stamp passes finite checks. */
    for(uint32_t i=0;i<nodes;i++){f[i]=residual[i+1];for(uint32_t j=0;j<nodes;j++)g[i*nodes+j]=c->matrix[i+1][j+1][0];}
    return GP_OK;
}
/* Native iteration matrix is intentionally available only in the private proof
 * executable, to retain the variable-RB counterexample. Never label it true G. */
#ifdef GP_PROOF
int gp_evaluate_native_for_proof(gp_context*c,const double*v,uint32_t n,double*f,uint32_t fc,double*g,uint32_t gc){return evaluate_native(c,v,n,f,fc,g,gc);}
#endif
int gp_evaluate_dc(gp_context*c,const double*v,uint32_t n,double*f,uint32_t fc,double*g,uint32_t gc){if(!c)return GP_INPUT;if(c->phase!=1)return GP_STATE;if(!c->constant_base)return fail(c,GP_UNSUPPORTED,"Variable base resistance native iteration matrix is not qualified true G");return evaluate_native(c,v,n,f,fc,g,gc);}
int gp_profile(gp_context*c,uint32_t size,gp_profile_info*out){if(!c||!out||size!=sizeof(*out))return GP_INPUT;if(c->phase!=1)return GP_STATE;gp_profile_info info={c->count,BJTnumStates,c->constant_base,0,c->instance->BJTtbaseResist,c->instance->BJTtminBaseResist,c->instance->BJTtemp,c->model->BJTtnom,c->circuit.CKTgmin};memcpy(out,&info,sizeof(info));return GP_OK;}
int gp_source_pin(char*out,uint32_t capacity){return copy_text("e8285746c73a8229cf922487c8ccfcf6bea61bce",out,capacity);}
int gp_last_error(gp_context *c,char *message,uint32_t capacity) { return c?copy_text(c->error,message,capacity):GP_INPUT; }
