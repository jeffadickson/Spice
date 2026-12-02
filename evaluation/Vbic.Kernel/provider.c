/* Only metadata, ownership, topology and DC stamps: equations stay upstream. */
#include "provider.h"
#include "spice.h"
#include "cktdefs.h"
#include "smpdefs.h"
#include "ftedefs.h"
#include "vbicdefs.h"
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
struct vbic_context {
    /* First member permits private callback recovery, never public ABI exposure. */
    CKTcircuit circuit;
    SMPmatrix sparse;
    VBICmodel *model;
    VBICinstance *instance;
    double matrix[N][N][2],rhs[N],bias[N],states[S];
    CKTnode nodes[N];
    char names[N][24],log_path[1024],error[512];
    uint32_t count;
    int phase,fatal,integrations,io_error,log_reserved;
};
/* Caller serializes calls. TLS routes context-free upstream diagnostics. */
#ifdef _MSC_VER
static __declspec(thread) vbic_context *active;
#else
static _Thread_local vbic_context *active;
#endif
static TSKtask empty_task;
static struct circ empty_circuit;
struct circ *ft_curckt=&empty_circuit;
static struct IFfrontEnd frontend;
struct IFfrontEnd *SPfrontEnd=&frontend;
double CONSTroot2=1.4142135623730950488;
double CONSTvt0=0.02586419;
/* Match the pinned model's own physical-constant convention. */
double CONSTKoverQ=CONSTboltz/CHARGE;
extern int VBICsetup(SMPmatrix*,GENmodel*,CKTcircuit*,int*);
extern int VBICtemp(GENmodel*,CKTcircuit*);
extern int VBICload(GENmodel*,CKTcircuit*);
extern int VBICmParam(int,IFvalue*,GENmodel*);
extern int VBICparam(int,IFvalue*,GENinstance*,IFvalue*);
extern IFparm VBICmPTable[],VBICpTable[];
extern int VBICmPTSize,VBICpTSize;
static int fail(vbic_context *c,int code,const char *message) {
    if(c)snprintf(c->error,sizeof(c->error),"%s",message);return code;
}
static int copy_text(const char *value,char *out,uint32_t capacity) {
    size_t length=strlen(value);if(!out||capacity<=length)return VBIC_BUFFER;
    memcpy(out,value,length+1);return VBIC_OK;
}
static void diagnostic(int severity,char *message,IFuid *names) {
    (void)names;if(active){fail(active,VBIC_MODEL,message);if(severity&ERR_FATAL)active->fatal=1;}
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
    if(!active||strcmp(name,"vbic.out")||strcmp(mode,"w"))return NULL;
    /* Never create an implicit file in the host working directory. */
    file=fopen(active->log_path,active->log_reserved?"a":"wx");
    if(!file){active->io_error=active->fatal=1;fail(active,VBIC_IO,"Fresh model diagnostic file unavailable");}
    return file;
}
double *SMPmakeElt(SMPmatrix *matrix,int row,int column) {
    vbic_context *c=(vbic_context*)matrix->SPmatrix;
    if(!c||row<0||column<0||row>=N||column>=N)return NULL;
    return c->matrix[row][column];
}
int CKTmkVolt(CKTcircuit *circuit,CKTnode **out,IFuid instance,char *suffix) {
    vbic_context *c=(vbic_context*)circuit;(void)instance;
    if(!out||c->count+1>=N||strlen(suffix)>=sizeof(c->names[0]))return E_NOMEM;
    ++c->count;c->nodes[c->count].number=(int)c->count;*out=&c->nodes[c->count];
    strcpy(c->names[c->count],suffix);return OK;
}
int CKTdltNNum(CKTcircuit *c,int node) { (void)c;(void)node;return OK; }
int NIintegrate(CKTcircuit *c,double *g,double *i,double cap,int state) {
    (void)g;(void)i;(void)cap;(void)state;++((vbic_context*)c)->integrations;return E_BADPARM;
}
uint32_t vbic_abi_version(void) { return 0x00010000u; }
uint32_t vbic_source_lineage(void) { return 0x00470112u; }
#ifdef SPICE_NGSPICE_VBIC
int CKTinst2Node(CKTcircuit *ckt,void *instance,int terminal,CKTnode **node,IFuid *name) {
    vbic_context *c=(vbic_context*)ckt;
    if(!c||!instance||!node||!name||terminal<1||terminal>4)return E_NOTERM;
    int number=GENnode((GENinstance*)instance)[terminal-1];
    if(number<1||(uint32_t)number>c->count)return E_NOTFOUND;
    c->nodes[number].number=number;c->nodes[number].name=c->names[number];
    *node=&c->nodes[number];*name=c->names[number];return OK;
}
#endif
int vbic_create(int polarity,const char *path,vbic_context **out) {
    vbic_context *c;size_t length;
    if(!out)return VBIC_INPUT;*out=NULL;
    if((polarity!=1&&polarity!=-1)||!path)return VBIC_INPUT;
    length=strlen(path);if(length<3||length>=1024)return VBIC_INPUT;
#ifdef _WIN32
    if(!((path[0]>='A'&&path[0]<='Z')||(path[0]>='a'&&path[0]<='z'))||path[1]!=':'||(path[2]!='/'&&path[2]!='\\'))return VBIC_INPUT;
#else
    if(path[0]!='/')return VBIC_INPUT;
#endif
    c=calloc(1,sizeof(*c));if(!c)return VBIC_MEMORY;
    c->model=calloc(1,sizeof(*c->model));c->instance=calloc(1,sizeof(*c->instance));
    if(!c->model||!c->instance){vbic_destroy(c);return VBIC_MEMORY;}
    strcpy(c->log_path,path);c->count=4;
    strcpy(c->names[1],"c");strcpy(c->names[2],"b");strcpy(c->names[3],"e");strcpy(c->names[4],"s");
    #ifdef SPICE_NGSPICE_VBIC
    ((GENmodel*)c->model)->GENinstances=(GENinstance*)c->instance;
    ((GENmodel*)c->model)->GENmodName="model";
#else
    c->model->VBICinstances=c->instance;c->model->VBICmodName="model";
#endif
    c->model->VBICtype=polarity;
#ifdef SPICE_NGSPICE_VBIC
    ((GENinstance*)c->instance)->GENmodPtr=(GENmodel*)c->model;
    ((GENinstance*)c->instance)->GENname="m1";
    /* GENnode is upstream's documented initialization view of const terminals. */
    for(int terminal=0;terminal<4;terminal++)GENnode((GENinstance*)c->instance)[terminal]=terminal+1;
#else
    c->instance->VBICmodPtr=c->model;c->instance->VBICname="m1";
    c->instance->VBICdNode=1;c->instance->VBICgNodeExt=2;c->instance->VBICsNode=3;c->instance->VBICbNode=4;
#endif
    c->sparse.SPmatrix=(MatrixFrame*)c;c->circuit.CKTrhs=c->rhs;
    c->circuit.CKTrhsOld=c->bias;c->circuit.CKTstate0=c->states;
    empty_circuit.ci_curTask=&empty_task;frontend.IFerror=diagnostic;frontend.IFerrorf=diagnosticf;
    *out=c;return VBIC_OK;
}
void vbic_destroy(vbic_context *c) { if(c){free(c->instance);free(c->model);free(c);} }
static int kind_of(IFparm *p) {
    /* Polarity belongs to the typed creation argument, never a later flag. */
    if(!strcmp(p->keyword,"npn")||!strcmp(p->keyword,"pnp"))return 0;
    int type=p->dataType&IF_VARTYPES;if(!(p->dataType&IF_SET))return 0;

    return type==IF_REAL?VBIC_REAL:type==IF_INTEGER?VBIC_INTEGER:type==IF_FLAG?VBIC_FLAG:0;
}
static IFparm *table_for(int scope,int *size) {
    if(scope==0){*size=VBICmPTSize;return VBICmPTable;}
    if(scope==1){*size=VBICpTSize;return VBICpTable;}*size=0;return NULL;
}
int vbic_parameter_count(int scope,uint32_t *out) {
    int size;uint32_t count=0;IFparm *table=table_for(scope,&size);if(!table||!out)return VBIC_INPUT;
    for(int i=0;i<size;i++)if(kind_of(&table[i]))++count;*out=count;return VBIC_OK;
}
int vbic_parameter_info(int scope,uint32_t index,char *name,uint32_t capacity,int *kind) {
    int size;uint32_t at=0;IFparm *table=table_for(scope,&size);if(!table||!kind)return VBIC_INPUT;
    for(int i=0;i<size;i++)if(kind_of(&table[i])&&at++==index){
        int status=copy_text(table[i].keyword,name,capacity);if(!status)*kind=kind_of(&table[i]);return status;
    }
    return VBIC_INPUT;
}
static int set_parameter(vbic_context *c,int scope,const char *name,double value,int integer) {
    int size;IFparm *table;IFvalue v={0};
    if(!c||!name||!name[0]||!isfinite(value))return VBIC_INPUT;
    if(c->phase)return fail(c,VBIC_STATE,"Parameters are frozen or model failed");
    table=table_for(scope,&size);if(!table)return fail(c,VBIC_INPUT,"Invalid parameter scope");
    for(int i=0;i<size;i++)if(!strcmp(table[i].keyword,name)&&kind_of(&table[i])){
        int kind=kind_of(&table[i]),status;
        if(integer?(kind!=VBIC_INTEGER&&kind!=VBIC_FLAG):kind!=VBIC_REAL)return fail(c,VBIC_INPUT,"Wrong scalar type");
        if(scope==0&&!strcmp(name,"vers")&&value!=1.2)return fail(c,VBIC_UNSUPPORTED,"Only VBIC1.2 is qualified");
        if(scope==1&&(!strcmp(name,"area")||!strcmp(name,"m"))&&value<=0)return fail(c,VBIC_INPUT,"Positive area/multiplicity required");
        if(integer)v.iValue=(int)value;else v.rValue=value;
        status=scope==0?VBICmParam(table[i].id,&v,(GENmodel*)c->model):VBICparam(table[i].id,&v,(GENinstance*)c->instance,NULL);
        return status?fail(c,VBIC_MODEL,"Upstream parameter setter refused input"):VBIC_OK;
    }
    return fail(c,VBIC_UNSUPPORTED,"Unknown or non-scalar parameter");
}
int vbic_set_real(vbic_context *c,int scope,const char *name,double value) { return set_parameter(c,scope,name,value,0); }
int vbic_set_integer(vbic_context *c,int scope,const char *name,int32_t value) { return set_parameter(c,scope,name,(double)value,1); }
int vbic_prepare(vbic_context *c,double temperature,double gmin,uint32_t *nodes) {
    int states=0,status;
    if(!c||!nodes||!isfinite(temperature)||temperature<=-273.15||!isfinite(gmin)||gmin<0)return VBIC_INPUT;
    if(c->phase)return fail(c,VBIC_STATE,"Model setup is one-shot");
    /* Excess-phase coordinates remain explicit DC unknowns. This ABI does not
     * advertise their charge, AC poles or transient integration. */
    c->phase=2;
#ifdef SPICE_NGSPICE_VBIC
    /* The newer checker emits a file only for warnings. Reserve ownership even
     * for clean models so missing/unwritable/colliding diagnostics still refuse. */
    FILE *fresh=fopen(c->log_path,"wx");
    if(!fresh)return fail(c,VBIC_IO,"Fresh model diagnostic file unavailable");
    if(fclose(fresh))return fail(c,VBIC_IO,"Model diagnostic reservation failed");
    c->log_reserved=1;
#endif
    c->circuit.CKTtemp=temperature+273.15;c->circuit.CKTnomTemp=300.15;
    c->circuit.CKTgmin=gmin;c->circuit.CKTreltol=1e-3;c->circuit.CKTabstol=1e-12;c->circuit.CKTvoltTol=1e-6;
    active=c;status=VBICsetup(&c->sparse,(GENmodel*)c->model,&c->circuit,&states);
    if(!status&&states>0&&states<S)status=VBICtemp((GENmodel*)c->model,&c->circuit);else status=E_BADPARM;
    active=NULL;if(c->io_error)return VBIC_IO;
    if(status||c->fatal)return fail(c,VBIC_MODEL,"Model setup/temperature check failed");
    c->phase=1;*nodes=c->count;return VBIC_OK;
}
int vbic_node_name(vbic_context *c,uint32_t index,char *name,uint32_t capacity) {
    if(!c)return VBIC_INPUT;if(c->phase!=1)return VBIC_STATE;
    if(index>=c->count)return VBIC_INPUT;return copy_text(c->names[index+1],name,capacity);
}
int vbic_node_role(vbic_context *c,uint32_t index,int *role) {
    if(!c||!role)return VBIC_INPUT;if(c->phase!=1)return VBIC_STATE;
    if(index>=c->count)return VBIC_INPUT;
    *role=(!strcmp(c->names[index+1],"xf1")||!strcmp(c->names[index+1],"xf2"))?1:0;
    return VBIC_OK;
}
int vbic_evaluate_dc(vbic_context *c,const double *bias,uint32_t nodes,double *f,uint32_t f_capacity,double *g,uint32_t g_capacity) {
    VBICinstance *h;double expected[11],residual[N],type;int locations[11],status;
    if(!c||!bias||!f||!g)return VBIC_INPUT;
    if(c->phase!=1)return fail(c,VBIC_STATE,"Model is not ready");
    if(nodes!=c->count||f_capacity<nodes||g_capacity<nodes*nodes)return fail(c,VBIC_BUFFER,"Complete topology and output capacity required");
    for(uint32_t i=0;i<nodes;i++)if(!isfinite(bias[i]))return fail(c,VBIC_INPUT,"Nonfinite local-node voltage");
    memset(c->states,0,sizeof(c->states));memset(c->matrix,0,sizeof(c->matrix));memset(c->rhs,0,sizeof(c->rhs));
    c->bias[0]=0;for(uint32_t i=0;i<nodes;i++)c->bias[i+1]=bias[i];
    h=c->instance;type=c->model->VBICtype;
#define D(a,b) (type*(c->bias[(a)]-c->bias[(b)]))
    { int l[11]={h->VBICvbei,h->VBICvbex,h->VBICvbci,h->VBICvbcx,h->VBICvbep,h->VBICvrci,h->VBICvrbi,h->VBICvrbp,h->VBICvbcp,h->VBICvxf1,h->VBICvxf2};
      double e[11]={D(h->VBICbaseBINode,h->VBICemitEINode),D(h->VBICbaseBXNode,h->VBICemitEINode),D(h->VBICbaseBINode,h->VBICcollCINode),D(h->VBICbaseBINode,h->VBICcollCXNode),D(h->VBICbaseBXNode,h->VBICbaseBPNode),D(h->VBICcollCXNode,h->VBICcollCINode),D(h->VBICbaseBXNode,h->VBICbaseBINode),D(h->VBICbaseBPNode,h->VBICcollCXNode),D(h->VBICsubsSINode,h->VBICbaseBPNode),c->bias[h->VBICxf1Node],c->bias[h->VBICxf2Node]};
      memcpy(locations,l,sizeof(l));memcpy(expected,e,sizeof(e)); }
#undef D
    /* Finite absolute voltages can still overflow their differences. Refuse
     * before the upstream model mutates its cached fields or faults the handle. */
    for(int i=0;i<11;i++)if(!isfinite(expected[i]))return fail(c,VBIC_INPUT,"Nonfinite terminal-voltage difference");
    for(int i=0;i<11;i++)c->states[locations[i]]=expected[i];
    c->fatal=c->integrations=c->circuit.CKTnoncon=0;c->circuit.CKTbypass=0;c->circuit.CKTmode=MODEDCOP|MODEINITFLOAT;
    active=c;status=VBICload((GENmodel*)c->model,&c->circuit);active=NULL;
    if(status||c->fatal||c->integrations){c->phase=2;return fail(c,VBIC_MODEL,"DC evaluation failed");}
    for(int i=0;i<11;i++)if(fabs(c->states[locations[i]]-expected[i])>8*DBL_EPSILON*fmax(1,fabs(expected[i]))){c->phase=2;return fail(c,VBIC_MODEL,"Upstream limiting changed supplied fixed bias");}
    for(uint32_t i=1;i<=nodes;i++){
        residual[i]=-c->rhs[i];
        for(uint32_t j=1;j<=nodes;j++){double value=c->matrix[i][j][0];if(!isfinite(value)){c->phase=2;return fail(c,VBIC_MODEL,"Nonfinite current Jacobian");}residual[i]+=value*c->bias[j];}
        if(!isfinite(residual[i])){c->phase=2;return fail(c,VBIC_MODEL,"Nonfinite current residual");}
    }
    /* Publish only after the complete local stamp passes finite checks. */
    for(uint32_t i=0;i<nodes;i++){f[i]=residual[i+1];for(uint32_t j=0;j<nodes;j++)g[i*nodes+j]=c->matrix[i+1][j+1][0];}
    return VBIC_OK;
}
int vbic_last_error(vbic_context *c,char *message,uint32_t capacity) { return c?copy_text(c->error,message,capacity):VBIC_INPUT; }
