/* Only metadata, ownership, topology and DC stamps: equations stay upstream. */
#include "provider.h"
#include "spice.h"
#include "cktdefs.h"
#include "smpdefs.h"
#include "ftedefs.h"
#include "bsim4def.h"
#include "const.h"
#include "sperror.h"
#include <float.h>
#include <stdarg.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef fopen
#define N 64
#define S 512
struct bsim482_context {
    /* First member permits private callback recovery, never public ABI exposure. */
    CKTcircuit circuit;
    SMPmatrix sparse;
    BSIM4model *model;
    BSIM4instance *instance;
    double matrix[N][N][2],rhs[N],bias[N],states[S];
    CKTnode nodes[N];
    char names[N][24],log_path[1024],error[512];
    uint32_t count;
    int phase,fatal,integrations,io_error,log_reserved;
};
/* Caller serializes calls. TLS routes context-free upstream diagnostics. */
#ifdef _MSC_VER
static __declspec(thread) bsim482_context *active;
#else
static _Thread_local bsim482_context *active;
#endif
static TSKtask empty_task;
static struct circ empty_circuit;
struct circ *ft_curckt=&empty_circuit;
static struct IFfrontEnd frontend;
struct IFfrontEnd *SPfrontEnd=&frontend;
double CONSTroot2=1.4142135623730950488;
double CONSTvt0=0.02586419;
extern int BSIM4setup(SMPmatrix*,GENmodel*,CKTcircuit*,int*);
extern int BSIM4temp(GENmodel*,CKTcircuit*);
extern int BSIM4load(GENmodel*,CKTcircuit*);
extern int BSIM4mParam(int,IFvalue*,GENmodel*);
extern int BSIM4param(int,IFvalue*,GENinstance*,IFvalue*);
extern IFparm BSIM4mPTable[],BSIM4pTable[];
extern int BSIM4mPTSize,BSIM4pTSize;
static int fail(bsim482_context *c,int code,const char *message) {
    if(c)snprintf(c->error,sizeof(c->error),"%s",message);return code;
}
static int copy_text(const char *value,char *out,uint32_t capacity) {
    size_t length=strlen(value);if(!out||capacity<=length)return BSIM482_BUFFER;
    memcpy(out,value,length+1);return BSIM482_OK;
}
static void diagnostic(int severity,char *message,IFuid *names) {
    (void)names;if(active){fail(active,BSIM482_MODEL,message);if(severity&ERR_FATAL)active->fatal=1;}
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
    if(!active||strcmp(name,"bsim4.out")||strcmp(mode,"w"))return NULL;
    /* Never create an implicit file in the host working directory. */
    file=fopen(active->log_path,active->log_reserved?"a":"wx");
    if(!file){active->io_error=active->fatal=1;fail(active,BSIM482_IO,"Fresh model diagnostic file unavailable");}
    return file;
}
double *SMPmakeElt(SMPmatrix *matrix,int row,int column) {
    bsim482_context *c=(bsim482_context*)matrix->SPmatrix;
    if(!c||row<0||column<0||row>=N||column>=N)return NULL;
    return c->matrix[row][column];
}
int CKTmkVolt(CKTcircuit *circuit,CKTnode **out,IFuid instance,char *suffix) {
    bsim482_context *c=(bsim482_context*)circuit;(void)instance;
    if(!out||c->count+1>=N||strlen(suffix)>=sizeof(c->names[0]))return E_NOMEM;
    ++c->count;c->nodes[c->count].number=(int)c->count;*out=&c->nodes[c->count];
    strcpy(c->names[c->count],suffix);return OK;
}
int CKTdltNNum(CKTcircuit *c,int node) { (void)c;(void)node;return OK; }
int NIintegrate(CKTcircuit *c,double *g,double *i,double cap,int state) {
    (void)g;(void)i;(void)cap;(void)state;++((bsim482_context*)c)->integrations;return E_BADPARM;
}
uint32_t bsim482_abi_version(void) { return 0x00010001u; }
uint32_t bsim482_source_lineage(void) {
#ifdef SPICE_NGSPICE_BSIM4
    return 0x00470483u;
#else
    return 0x00000482u;
#endif
}
#ifdef SPICE_NGSPICE_BSIM4
/* Upstream setup asks for nodeset metadata. Our fixed-bias DC owner has real
 * terminal identities and zero nodeset hints; it does not invent blank nodes. */
int CKTinst2Node(CKTcircuit *ckt,void *instance,int terminal,CKTnode **node,IFuid *name) {
    bsim482_context *c=(bsim482_context*)ckt;
    if(!c||!instance||!node||!name||terminal<1||terminal>4)return E_NOTERM;
    int number=GENnode((GENinstance*)instance)[terminal-1];
    if(number<1||(uint32_t)number>c->count)return E_NOTFOUND;
    c->nodes[number].number=number;c->nodes[number].name=c->names[number];
    *node=&c->nodes[number];*name=c->names[number];return OK;
}
#endif
int bsim482_create(int polarity,const char *path,bsim482_context **out) {
    bsim482_context *c;size_t length;
    if(!out)return BSIM482_INPUT;*out=NULL;
    if((polarity!=1&&polarity!=-1)||!path)return BSIM482_INPUT;
    length=strlen(path);if(length<3||length>=1024)return BSIM482_INPUT;
#ifdef _WIN32
    if(!((path[0]>='A'&&path[0]<='Z')||(path[0]>='a'&&path[0]<='z'))||path[1]!=':'||(path[2]!='/'&&path[2]!='\\'))return BSIM482_INPUT;
#else
    if(path[0]!='/')return BSIM482_INPUT;
#endif
    c=calloc(1,sizeof(*c));if(!c)return BSIM482_MEMORY;
    c->model=calloc(1,sizeof(*c->model));c->instance=calloc(1,sizeof(*c->instance));
    if(!c->model||!c->instance){bsim482_destroy(c);return BSIM482_MEMORY;}
    strcpy(c->log_path,path);c->count=4;
    strcpy(c->names[1],"d");strcpy(c->names[2],"g");strcpy(c->names[3],"s");strcpy(c->names[4],"b");
    #ifdef SPICE_NGSPICE_BSIM4
    ((GENmodel*)c->model)->GENinstances=(GENinstance*)c->instance;
    ((GENmodel*)c->model)->GENmodName="model";
#else
    c->model->BSIM4instances=c->instance;c->model->BSIM4modName="model";
#endif
    c->model->BSIM4type=polarity;c->model->BSIM4typeGiven=1;
#ifdef SPICE_NGSPICE_BSIM4
    ((GENinstance*)c->instance)->GENmodPtr=(GENmodel*)c->model;
    ((GENinstance*)c->instance)->GENname="m1";
    /* GENnode is upstream's documented initialization view of const terminals. */
    for(int terminal=0;terminal<4;terminal++)GENnode((GENinstance*)c->instance)[terminal]=terminal+1;
#else
    c->instance->BSIM4modPtr=c->model;c->instance->BSIM4name="m1";
    c->instance->BSIM4dNode=1;c->instance->BSIM4gNodeExt=2;c->instance->BSIM4sNode=3;c->instance->BSIM4bNode=4;
#endif
    c->sparse.SPmatrix=(MatrixFrame*)c;c->circuit.CKTrhs=c->rhs;
    c->circuit.CKTrhsOld=c->bias;c->circuit.CKTstate0=c->states;
    empty_circuit.ci_curTask=&empty_task;frontend.IFerror=diagnostic;frontend.IFerrorf=diagnosticf;
    *out=c;return BSIM482_OK;
}
void bsim482_destroy(bsim482_context *c) {
    if(!c)return;
    if(c->model){
        /* Upstream temp allocates linked geometry knots; its destroy omits
         * them. This one-instance owner frees every knot before its model. */
        struct bsim4SizeDependParam *p=c->model->pSizeDependParamKnot;
        while(p){struct bsim4SizeDependParam *next=p->pNext;free(p);p=next;}
    }
    #ifdef SPICE_NGSPICE_BSIM4
    if(c->model)free(c->model->BSIM4version);
#endif
    free(c->instance);free(c->model);free(c);
}
static int kind_of(IFparm *p) {
    int type=p->dataType&IF_VARTYPES;if(!(p->dataType&IF_SET))return 0;
#ifdef SPICE_NGSPICE_BSIM4
    /* Preserve the typed numeric card VERSION while ngspice stores its spelling. */
    if(type==IF_STRING&&!strcmp(p->keyword,"version"))return BSIM482_REAL;
#endif
    return type==IF_REAL?BSIM482_REAL:type==IF_INTEGER?BSIM482_INTEGER:type==IF_FLAG?BSIM482_FLAG:0;
}
static IFparm *table_for(int scope,int *size) {
    if(scope==0){*size=BSIM4mPTSize;return BSIM4mPTable;}
    if(scope==1){*size=BSIM4pTSize;return BSIM4pTable;}*size=0;return NULL;
}
int bsim482_parameter_count(int scope,uint32_t *out) {
    int size;uint32_t count=0;IFparm *table=table_for(scope,&size);if(!table||!out)return BSIM482_INPUT;
    for(int i=0;i<size;i++)if(kind_of(&table[i]))++count;*out=count;return BSIM482_OK;
}
int bsim482_parameter_info(int scope,uint32_t index,char *name,uint32_t capacity,int *kind) {
    int size;uint32_t at=0;IFparm *table=table_for(scope,&size);if(!table||!kind)return BSIM482_INPUT;
    for(int i=0;i<size;i++)if(kind_of(&table[i])&&at++==index){
        int status=copy_text(table[i].keyword,name,capacity);if(!status)*kind=kind_of(&table[i]);return status;
    }
    return BSIM482_INPUT;
}
static int set_parameter(bsim482_context *c,int scope,const char *name,double value,int integer) {
    int size;IFparm *table;IFvalue v={0};
    if(!c||!name||!name[0]||!isfinite(value))return BSIM482_INPUT;
    if(c->phase)return fail(c,BSIM482_STATE,"Parameters are frozen or model failed");
    table=table_for(scope,&size);if(!table)return fail(c,BSIM482_INPUT,"Invalid parameter scope");
    for(int i=0;i<size;i++)if(!strcmp(table[i].keyword,name)&&kind_of(&table[i])){
        int kind=kind_of(&table[i]),status;
        if(integer?(kind!=BSIM482_INTEGER&&kind!=BSIM482_FLAG):kind!=BSIM482_REAL)return fail(c,BSIM482_INPUT,"Wrong scalar type");
        if(scope==0&&!strcmp(name,"version")) {
#ifdef SPICE_NGSPICE_BSIM4
            if(value!=4.8&&value!=4.82&&value!=4.83)return fail(c,BSIM482_UNSUPPORTED,"Unsupported compatibility card VERSION");
#else
            if(value!=4.82)return fail(c,BSIM482_UNSUPPORTED,"Only exact version4.82 is supported");
#endif
        }
        if(scope==1&&(!strcmp(name,"w")||!strcmp(name,"l")||!strcmp(name,"nf")||!strcmp(name,"m"))&&value<=0)return fail(c,BSIM482_INPUT,"Geometry and multiplicity must be positive");
        #ifdef SPICE_NGSPICE_BSIM4
        if(scope==0&&!strcmp(name,"version")) {
            v.sValue=copy(value==4.8?"4.8":value==4.82?"4.82":"4.83");if(!v.sValue)return fail(c,BSIM482_MEMORY,"Version allocation failed");
            free(c->model->BSIM4version);
        }else
#endif
        if(integer)v.iValue=(int)value;else v.rValue=value;
        status=scope==0?BSIM4mParam(table[i].id,&v,(GENmodel*)c->model):BSIM4param(table[i].id,&v,(GENinstance*)c->instance,NULL);
        return status?fail(c,BSIM482_MODEL,"Upstream parameter setter refused input"):BSIM482_OK;
    }
    return fail(c,BSIM482_UNSUPPORTED,"Unknown or non-scalar parameter");
}
int bsim482_set_real(bsim482_context *c,int scope,const char *name,double value) { return set_parameter(c,scope,name,value,0); }
int bsim482_set_integer(bsim482_context *c,int scope,const char *name,int32_t value) { return set_parameter(c,scope,name,(double)value,1); }
int bsim482_prepare(bsim482_context *c,double temperature,double gmin,uint32_t *nodes) {
    int states=0,status;
    if(!c||!nodes||!isfinite(temperature)||temperature<=-273.15||!isfinite(gmin)||gmin<0)return BSIM482_INPUT;
    if(c->phase)return fail(c,BSIM482_STATE,"Model setup is one-shot");
    if(c->model->BSIM4trnqsMod||c->model->BSIM4acnqsMod||c->instance->BSIM4trnqsMod||c->instance->BSIM4acnqsMod)return fail(c,BSIM482_UNSUPPORTED,"NQS is not qualified by DC ABI1");
    c->phase=2;
#ifdef SPICE_NGSPICE_BSIM4
    /* The newer checker emits a file only for warnings. Reserve ownership even
     * for clean models so missing/unwritable/colliding diagnostics still refuse. */
    FILE *fresh=fopen(c->log_path,"wx");
    if(!fresh)return fail(c,BSIM482_IO,"Fresh model diagnostic file unavailable");
    if(fclose(fresh))return fail(c,BSIM482_IO,"Model diagnostic reservation failed");
    c->log_reserved=1;
#endif
    c->circuit.CKTtemp=temperature+273.15;c->circuit.CKTnomTemp=300.15;
    c->circuit.CKTgmin=gmin;c->circuit.CKTreltol=1e-3;c->circuit.CKTabstol=1e-12;c->circuit.CKTvoltTol=1e-6;
    active=c;status=BSIM4setup(&c->sparse,(GENmodel*)c->model,&c->circuit,&states);
    if(!status&&states>0&&states<S)status=BSIM4temp((GENmodel*)c->model,&c->circuit);else status=E_BADPARM;
    active=NULL;if(c->io_error)return BSIM482_IO;
    if(status||c->fatal)return fail(c,BSIM482_MODEL,"Model setup/temperature check failed");
    c->phase=1;*nodes=c->count;return BSIM482_OK;
}
int bsim482_node_name(bsim482_context *c,uint32_t index,char *name,uint32_t capacity) {
    if(!c)return BSIM482_INPUT;if(c->phase!=1)return BSIM482_STATE;
    if(index>=c->count)return BSIM482_INPUT;return copy_text(c->names[index+1],name,capacity);
}
int bsim482_evaluate_dc(bsim482_context *c,const double *bias,uint32_t nodes,double *f,uint32_t f_capacity,double *g,uint32_t g_capacity) {
    BSIM4instance *h;double expected[11],residual[N],type;int locations[11],status;
    if(!c||!bias||!f||!g)return BSIM482_INPUT;
    if(c->phase!=1)return fail(c,BSIM482_STATE,"Model is not ready");
    if(nodes!=c->count||f_capacity<nodes||g_capacity<nodes*nodes)return fail(c,BSIM482_BUFFER,"Complete topology and output capacity required");
    for(uint32_t i=0;i<nodes;i++)if(!isfinite(bias[i]))return fail(c,BSIM482_INPUT,"Nonfinite local-node voltage");
    memset(c->states,0,sizeof(c->states));memset(c->matrix,0,sizeof(c->matrix));memset(c->rhs,0,sizeof(c->rhs));
    c->bias[0]=0;for(uint32_t i=0;i<nodes;i++)c->bias[i+1]=bias[i];
    h=c->instance;type=c->model->BSIM4type;
#define D(a,b) (type*(c->bias[(a)]-c->bias[(b)]))
    { int l[11]={h->BSIM4vds,h->BSIM4vgs,h->BSIM4vbs,h->BSIM4vbd,h->BSIM4vdbs,h->BSIM4vdbd,h->BSIM4vsbs,h->BSIM4vges,h->BSIM4vgms,h->BSIM4vses,h->BSIM4vdes};
      double e[11]={D(h->BSIM4dNodePrime,h->BSIM4sNodePrime),D(h->BSIM4gNodePrime,h->BSIM4sNodePrime),D(h->BSIM4bNodePrime,h->BSIM4sNodePrime),D(h->BSIM4bNodePrime,h->BSIM4dNodePrime),D(h->BSIM4dbNode,h->BSIM4sNodePrime),D(h->BSIM4dbNode,h->BSIM4dNodePrime),D(h->BSIM4sbNode,h->BSIM4sNodePrime),D(h->BSIM4gNodeExt,h->BSIM4sNodePrime),D(h->BSIM4gNodeMid,h->BSIM4sNodePrime),D(h->BSIM4sNode,h->BSIM4sNodePrime),D(h->BSIM4dNode,h->BSIM4sNodePrime)};
      memcpy(locations,l,sizeof(l));memcpy(expected,e,sizeof(e)); }
#undef D
    /* Finite absolute voltages can still overflow their differences. Refuse
     * before the upstream model mutates its cached fields or faults the handle. */
    for(int i=0;i<11;i++)if(!isfinite(expected[i]))return fail(c,BSIM482_INPUT,"Nonfinite terminal-voltage difference");
    for(int i=0;i<11;i++)c->states[locations[i]]=expected[i];
    c->fatal=c->integrations=c->circuit.CKTnoncon=0;c->circuit.CKTbypass=0;c->circuit.CKTmode=MODEDCOP|MODEINITFLOAT;
    active=c;status=BSIM4load((GENmodel*)c->model,&c->circuit);active=NULL;
    if(status||c->fatal||c->integrations){c->phase=2;return fail(c,BSIM482_MODEL,"DC evaluation failed");}
    for(int i=0;i<11;i++)if(fabs(c->states[locations[i]]-expected[i])>8*DBL_EPSILON*fmax(1,fabs(expected[i]))){c->phase=2;return fail(c,BSIM482_MODEL,"Upstream limiting changed supplied fixed bias");}
    for(uint32_t i=1;i<=nodes;i++){
        residual[i]=-c->rhs[i];
        for(uint32_t j=1;j<=nodes;j++){double value=c->matrix[i][j][0];if(!isfinite(value)){c->phase=2;return fail(c,BSIM482_MODEL,"Nonfinite current Jacobian");}residual[i]+=value*c->bias[j];}
        if(!isfinite(residual[i])){c->phase=2;return fail(c,BSIM482_MODEL,"Nonfinite current residual");}
    }
    /* Publish only after the complete local stamp passes finite checks. */
    for(uint32_t i=0;i<nodes;i++){f[i]=residual[i+1];for(uint32_t j=0;j<nodes;j++)g[i*nodes+j]=c->matrix[i+1][j+1][0];}
    return BSIM482_OK;
}
int bsim482_last_error(bsim482_context *c,char *message,uint32_t capacity) { return c?copy_text(c->error,message,capacity):BSIM482_INPUT; }
