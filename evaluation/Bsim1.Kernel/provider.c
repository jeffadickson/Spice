/* Only metadata, ownership, topology and DC stamps: equations stay upstream. */
#include "provider.h"
#include "ngspice/ngspice.h"
#include "ngspice/cktdefs.h"
#include "ngspice/smpdefs.h"
#include "ngspice/ftedefs.h"
#include "bsim1def.h"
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
struct bsim1_context {
    /* First member permits private callback recovery, never public ABI exposure. */
    CKTcircuit circuit;
    SMPmatrix sparse;
    B1model *model;
    B1instance *instance;
    double matrix[N][N][2],rhs[N],bias[N],states[S];
    CKTnode nodes[N];
    char names[N][24],log_path[1024],error[512];
    uint32_t count;
    int phase,fatal,integrations,io_error,log_reserved;
};
/* Each handle has one owner at a time; TLS routes context-free diagnostics. */
#ifdef _MSC_VER
static __declspec(thread) bsim1_context *active;
#else
static _Thread_local bsim1_context *active;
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
 * newer physical-constant substitution. B1load uses vt0 in diode laws/limiters. */
double CONSTroot2=CONSTsqrt2;
double CONSTvt0=CONSTboltz*REFTEMP/CHARGE;
extern int B1setup(SMPmatrix*,GENmodel*,CKTcircuit*,int*);
extern int B1temp(GENmodel*,CKTcircuit*);
extern int B1load(GENmodel*,CKTcircuit*);
extern int B1mParam(int,IFvalue*,GENmodel*);
extern int B1param(int,IFvalue*,GENinstance*,IFvalue*);
extern IFparm B1mPTable[],B1pTable[];
extern int B1mPTSize,B1pTSize;
static int fail(bsim1_context *c,int code,const char *message) {
    if(c)snprintf(c->error,sizeof(c->error),"%s",message);return code;
}
static int copy_text(const char *value,char *out,uint32_t capacity) {
    size_t length=strlen(value);if(!out||capacity<=length)return BSIM1_BUFFER;
    memcpy(out,value,length+1);return BSIM1_OK;
}
static void diagnostic(int severity,char *message,IFuid *names) {
    (void)names;if(active){fail(active,BSIM1_MODEL,message);if(severity&ERR_FATAL)active->fatal=1;}
}
/* Current ngspice uses the formatted callback on fatal geometry paths. Binding
 * only the legacy IFerror callback would turn a model refusal into a crash. */
static void diagnosticf(int severity,const char *format,...) {
    char text[512];va_list arguments;va_start(arguments,format);
    vsnprintf(text,sizeof(text),format,arguments);va_end(arguments);
    diagnostic(severity,text,NULL);
}
FILE *newfopen(const char *name,const char *mode) {
    FILE *file;
    if(!active||strcmp(name,"bsim1.out")||strcmp(mode,"w"))return NULL;
    /* Never create an implicit file in the host working directory. */
    file=fopen(active->log_path,active->log_reserved?"a":"wx");
    if(!file){active->io_error=active->fatal=1;fail(active,BSIM1_IO,"Fresh model diagnostic file unavailable");}
    return file;
}
double *SMPmakeElt(SMPmatrix *matrix,int row,int column) {
    bsim1_context *c=(bsim1_context*)matrix->SPmatrix;
    if(!c||row<0||column<0||row>=N||column>=N)return NULL;
    return c->matrix[row][column];
}
int CKTmkVolt(CKTcircuit *circuit,CKTnode **out,IFuid instance,char *suffix) {
    bsim1_context *c=(bsim1_context*)circuit;(void)instance;
    if(!out||c->count+1>=N||strlen(suffix)>=sizeof(c->names[0]))return E_NOMEM;
    ++c->count;c->nodes[c->count].number=(int)c->count;*out=&c->nodes[c->count];
    strcpy(c->names[c->count],suffix);return OK;
}
int CKTdltNNum(CKTcircuit *c,int node) { (void)c;(void)node;return OK; }
int NIintegrate(CKTcircuit *c,double *g,double *i,double cap,int state) {
    (void)g;(void)i;(void)cap;(void)state;++((bsim1_context*)c)->integrations;return E_BADPARM;
}
uint32_t bsim1_abi_version(void) { return 0x00010001u; }
uint32_t bsim1_source_lineage(void) { return 0x00470100u; }
/* Upstream setup asks for nodeset metadata. Our fixed-bias DC owner has real
 * terminal identities and zero nodeset hints; it does not invent blank nodes. */
int CKTinst2Node(CKTcircuit *ckt,void *instance,int terminal,CKTnode **node,IFuid *name) {
    bsim1_context *c=(bsim1_context*)ckt;
    if(!c||!instance||!node||!name||terminal<1||terminal>4)return E_NOTERM;
    int number=GENnode((GENinstance*)instance)[terminal-1];
    if(number<1||(uint32_t)number>c->count)return E_NOTFOUND;
    c->nodes[number].number=number;c->nodes[number].name=c->names[number];
    *node=&c->nodes[number];*name=c->names[number];return OK;
}
int bsim1_create(int polarity,const char *path,bsim1_context **out) {
    bsim1_context *c;size_t length;
    if(!out)return BSIM1_INPUT;*out=NULL;
    if((polarity!=1&&polarity!=-1)||!path)return BSIM1_INPUT;
    length=strlen(path);if(length<3||length>=1024)return BSIM1_INPUT;
#ifdef _WIN32
    if(!((path[0]>='A'&&path[0]<='Z')||(path[0]>='a'&&path[0]<='z'))||path[1]!=':'||(path[2]!='/'&&path[2]!='\\'))return BSIM1_INPUT;
#else
    if(path[0]!='/')return BSIM1_INPUT;
#endif
    c=calloc(1,sizeof(*c));if(!c)return BSIM1_MEMORY;
    c->model=calloc(1,sizeof(*c->model));c->instance=calloc(1,sizeof(*c->instance));
    if(!c->model||!c->instance){bsim1_destroy(c);return BSIM1_MEMORY;}
    strcpy(c->log_path,path);c->count=4;
    strcpy(c->names[1],"d");strcpy(c->names[2],"g");strcpy(c->names[3],"s");strcpy(c->names[4],"b");
    ((GENmodel*)c->model)->GENinstances=(GENinstance*)c->instance;
    ((GENmodel*)c->model)->GENmodName="model";
    c->model->B1type=polarity;c->model->B1typeGiven=1;
    ((GENinstance*)c->instance)->GENmodPtr=(GENmodel*)c->model;
    ((GENinstance*)c->instance)->GENname="m1";
    /* GENnode is upstream's documented initialization view of const terminals. */
    for(int terminal=0;terminal<4;terminal++)GENnode((GENinstance*)c->instance)[terminal]=terminal+1;
    c->sparse.SPmatrix=(MatrixFrame*)c;c->circuit.CKTrhs=c->rhs;
    c->circuit.CKTrhsOld=c->bias;c->circuit.CKTstate0=c->states;

    *out=c;return BSIM1_OK;
}
void bsim1_destroy(bsim1_context *c) {
    if(!c)return;


    free(c->instance);free(c->model);free(c);
}
static int kind_of(IFparm *p) {
    int type=p->dataType&IF_VARTYPES;if(!(p->dataType&IF_SET))return 0;

    return type==IF_REAL?BSIM1_REAL:type==IF_INTEGER?BSIM1_INTEGER:type==IF_FLAG?BSIM1_FLAG:0;
}
static IFparm *table_for(int scope,int *size) {
    if(scope==0){*size=B1mPTSize;return B1mPTable;}
    if(scope==1){*size=B1pTSize;return B1pTable;}*size=0;return NULL;
}
int bsim1_parameter_count(int scope,uint32_t *out) {
    int size;uint32_t count=0;IFparm *table=table_for(scope,&size);if(!table||!out)return BSIM1_INPUT;
    for(int i=0;i<size;i++)if(kind_of(&table[i]))++count;*out=count;return BSIM1_OK;
}
int bsim1_parameter_info(int scope,uint32_t index,char *name,uint32_t capacity,int *kind) {
    int size;uint32_t at=0;IFparm *table=table_for(scope,&size);if(!table||!kind)return BSIM1_INPUT;
    for(int i=0;i<size;i++)if(kind_of(&table[i])&&at++==index){
        int status=copy_text(table[i].keyword,name,capacity);if(!status)*kind=kind_of(&table[i]);return status;
    }
    return BSIM1_INPUT;
}
static int set_parameter(bsim1_context *c,int scope,const char *name,double value,int integer) {
    int size;IFparm *table;IFvalue v={0};
    if(!c||!name||!name[0]||!isfinite(value))return BSIM1_INPUT;
    if(c->phase)return fail(c,BSIM1_STATE,"Parameters are frozen or model failed");
    table=table_for(scope,&size);if(!table)return fail(c,BSIM1_INPUT,"Invalid parameter scope");
    for(int i=0;i<size;i++)if(!strcmp(table[i].keyword,name)&&kind_of(&table[i])){
        int kind=kind_of(&table[i]),status;
        if(integer?(kind!=BSIM1_INTEGER&&kind!=BSIM1_FLAG):kind!=BSIM1_REAL)return fail(c,BSIM1_INPUT,"Wrong scalar type");

        if(scope==1&&(!strcmp(name,"w")||!strcmp(name,"l")||!strcmp(name,"m"))&&value<=0)return fail(c,BSIM1_INPUT,"Geometry and multiplicity must be positive");
        /* Native oxide and delta geometry are micrometres, unlike instance W/L.
         * Refuse singular geometry/resistance rather than emitting NaN stamps. */
        if(scope==0&&!strcmp(name,"tox")&&value<=0)return fail(c,BSIM1_INPUT,"TOX must be positive micrometres");
        if(scope==0&&!strcmp(name,"rsh")&&value<0)return fail(c,BSIM1_INPUT,"RSH must be nonnegative");
        if(scope==0&&!strcmp(name,"temp")&&value<=-273.15)return fail(c,BSIM1_INPUT,"Model TEMP must exceed absolute zero");
        if(scope==1&&(!strcmp(name,"ad")||!strcmp(name,"as")||!strcmp(name,"pd")||!strcmp(name,"ps")||!strcmp(name,"nrd")||!strcmp(name,"nrs"))&&value<0)return fail(c,BSIM1_INPUT,"Area/perimeter/square count must be nonnegative");
        if(integer)v.iValue=(int)value;else v.rValue=value;
        status=scope==0?B1mParam(table[i].id,&v,(GENmodel*)c->model):B1param(table[i].id,&v,(GENinstance*)c->instance,NULL);
        return status?fail(c,BSIM1_MODEL,"Upstream parameter setter refused input"):BSIM1_OK;
    }
    return fail(c,BSIM1_UNSUPPORTED,"Unknown or non-scalar parameter");
}
int bsim1_set_real(bsim1_context *c,int scope,const char *name,double value) { return set_parameter(c,scope,name,value,0); }
int bsim1_set_integer(bsim1_context *c,int scope,const char *name,int32_t value) { return set_parameter(c,scope,name,(double)value,1); }
int bsim1_prepare(bsim1_context *c,double temperature,double gmin,uint32_t *nodes) {
    int states=0,status;
    if(!c||!nodes||!isfinite(temperature)||temperature<=-273.15||!isfinite(gmin)||gmin<0)return BSIM1_INPUT;
    if(c->phase)return fail(c,BSIM1_STATE,"Model setup is one-shot");
    c->phase=2;
    /* Reserve a unique host diagnostic path, even
     * for clean models so missing/unwritable/colliding paths refuse. */
    FILE *fresh=fopen(c->log_path,"wx");
    if(!fresh)return fail(c,BSIM1_IO,"Fresh model diagnostic file unavailable");
    if(fclose(fresh))return fail(c,BSIM1_IO,"Model diagnostic reservation failed");
    c->log_reserved=1;
    c->circuit.CKTtemp=temperature+273.15;c->circuit.CKTnomTemp=300.15;
    c->circuit.CKTgmin=gmin;c->circuit.CKTreltol=1e-3;c->circuit.CKTabstol=1e-12;c->circuit.CKTvoltTol=1e-6;
    active=c;status=B1setup(&c->sparse,(GENmodel*)c->model,&c->circuit,&states);
    if(!status&&states>0&&states<S)status=B1temp((GENmodel*)c->model,&c->circuit);else status=E_BADPARM;
    active=NULL;if(c->io_error)return BSIM1_IO;
    if(status||c->fatal)return fail(c,BSIM1_MODEL,"Model setup/temperature check failed");
    c->phase=1;*nodes=c->count;return BSIM1_OK;
}
int bsim1_node_name(bsim1_context *c,uint32_t index,char *name,uint32_t capacity) {
    if(!c)return BSIM1_INPUT;if(c->phase!=1)return BSIM1_STATE;
    if(index>=c->count)return BSIM1_INPUT;return copy_text(c->names[index+1],name,capacity);
}
int bsim1_evaluate_dc(bsim1_context *c,const double *bias,uint32_t nodes,double *f,uint32_t f_capacity,double *g,uint32_t g_capacity) {
    B1instance *h;double expected[4],residual[N],type;int locations[4],status;
    if(!c||!bias||!f||!g)return BSIM1_INPUT;
    if(c->phase!=1)return fail(c,BSIM1_STATE,"Model is not ready");
    if(nodes!=c->count||f_capacity<nodes||g_capacity<nodes*nodes)return fail(c,BSIM1_BUFFER,"Complete topology and output capacity required");
    for(uint32_t i=0;i<nodes;i++)if(!isfinite(bias[i]))return fail(c,BSIM1_INPUT,"Nonfinite local-node voltage");
    memset(c->states,0,sizeof(c->states));memset(c->matrix,0,sizeof(c->matrix));memset(c->rhs,0,sizeof(c->rhs));
    c->bias[0]=0;for(uint32_t i=0;i<nodes;i++)c->bias[i+1]=bias[i];
    h=c->instance;type=c->model->B1type;
#define D(a,b) (type*(c->bias[(a)]-c->bias[(b)]))
    { int l[4]={h->B1vds,h->B1vgs,h->B1vbs,h->B1vbd};
      double e[4]={D(h->B1dNodePrime,h->B1sNodePrime),D(h->B1gNode,h->B1sNodePrime),D(h->B1bNode,h->B1sNodePrime),D(h->B1bNode,h->B1dNodePrime)};
      memcpy(locations,l,sizeof(l));memcpy(expected,e,sizeof(e)); }
#undef D
    /* Finite absolute voltages can still overflow their differences. Refuse
     * before the upstream model mutates its cached fields or faults the handle. */
    for(int i=0;i<4;i++)if(!isfinite(expected[i]))return fail(c,BSIM1_INPUT,"Nonfinite terminal-voltage difference");
    for(int i=0;i<4;i++)c->states[locations[i]]=expected[i];
    c->fatal=c->integrations=c->circuit.CKTnoncon=0;c->circuit.CKTbypass=0;c->circuit.CKTmode=MODEDCOP|MODEINITFLOAT;
    active=c;status=B1load((GENmodel*)c->model,&c->circuit);active=NULL;
    if(status||c->fatal||c->integrations){c->phase=2;return fail(c,BSIM1_MODEL,"DC evaluation failed");}
    for(int i=0;i<4;i++)if(fabs(c->states[locations[i]]-expected[i])>8*DBL_EPSILON*fmax(1,fabs(expected[i]))){c->phase=2;return fail(c,BSIM1_MODEL,"Upstream limiting changed supplied fixed bias");}
    for(uint32_t i=1;i<=nodes;i++){
        residual[i]=-c->rhs[i];
        for(uint32_t j=1;j<=nodes;j++){double value=c->matrix[i][j][0];if(!isfinite(value)){c->phase=2;return fail(c,BSIM1_MODEL,"Nonfinite current Jacobian");}residual[i]+=value*c->bias[j];}
        if(!isfinite(residual[i])){c->phase=2;return fail(c,BSIM1_MODEL,"Nonfinite current residual");}
    }
    /* Preserve native F=Y*V-rhs above. In pinned b1ld.c:669-670 the RHS
     * subtracts (gb?-Gmin)*vb? although cb? already includes Gmin*vb?. Thus
     * F contains TWO M*Gmin junction terms while native Y contains ONE.
     * Publish the actual dF/dV, not that historical Newton approximation:
     * add the missing linear body-to-prime conductance only AFTER F recovery. */
    {
        double extra=h->B1m*c->circuit.CKTgmin;
        int body=h->B1bNode,prime[2]={h->B1dNodePrime,h->B1sNodePrime};
        for(int junction=0;junction<2;junction++){
            int node=prime[junction];
            c->matrix[body][body][0]+=extra;c->matrix[node][node][0]+=extra;
            c->matrix[body][node][0]-=extra;c->matrix[node][body][0]-=extra;
        }
    }
    for(uint32_t i=1;i<=nodes;i++)for(uint32_t j=1;j<=nodes;j++)if(!isfinite(c->matrix[i][j][0])){c->phase=2;return fail(c,BSIM1_MODEL,"Nonfinite true current Jacobian");}
    /* Publish only after the complete local stamp passes finite checks. */
    for(uint32_t i=0;i<nodes;i++){f[i]=residual[i+1];for(uint32_t j=0;j<nodes;j++)g[i*nodes+j]=c->matrix[i+1][j+1][0];}
    return BSIM1_OK;
}
int bsim1_last_error(bsim1_context *c,char *message,uint32_t capacity) { return c?copy_text(c->error,message,capacity):BSIM1_INPUT; }