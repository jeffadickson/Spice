/* Evaluation-only fixed-bias host: no matrix solver, analysis, or integration loop. */
#include "spice.h"
#include "cktdefs.h"
#include "smpdefs.h"
#include "ftedefs.h"
#include "bsim4def.h"
#include "const.h"
#include "sperror.h"
#include <math.h>
#include <stdio.h>
#undef fopen
#define N 64
static double matrix[N][N][2], rhs[N], old[N], states[512];
static CKTnode nodes[N];
static int count=4, model_fatal=0, integrations=0;
static struct circ circuit;
struct circ *ft_curckt=&circuit;
static struct IFfrontEnd frontend;
struct IFfrontEnd *SPfrontEnd=&frontend;
double CONSTroot2=1.4142135623730950488;
double CONSTvt0=0.02586419;
FILE *newfopen(const char *n,const char *m) { return fopen(n,m); }
static void diagnostic(int severity,char *message,IFuid *names) {
  (void)names; fprintf(stderr,"model diagnostic %d: %s\n",severity,message);
  if(severity & ERR_FATAL) model_fatal=1;
}
double *SMPmakeElt(SMPmatrix *m,int row,int col) {
  (void)m; if(row<0||row>=N||col<0||col>=N) return NULL;
  return matrix[row][col];
}
int CKTmkVolt(CKTcircuit *c,CKTnode **out,IFuid instance,char *suffix) {
  (void)c; (void)instance; if(count+1>=N) return E_NOMEM;
  ++count; nodes[count].number=count; *out=&nodes[count];
  printf("node %d %s\n",count,suffix); return OK;
}
int CKTdltNNum(CKTcircuit *c,int node) { (void)c;(void)node;return OK; }
int NIintegrate(CKTcircuit *c,double *g,double *i,double cap,int state) {
  (void)c;(void)g;(void)i;(void)cap;(void)state; ++integrations;return E_BADPARM;
}
extern int BSIM4setup(SMPmatrix*,GENmodel*,CKTcircuit*,int*);
extern int BSIM4temp(GENmodel*,CKTcircuit*);
extern int BSIM4load(GENmodel*,CKTcircuit*);
extern int BSIM4acLoad(GENmodel*,CKTcircuit*);
extern IFparm BSIM4mPTable[],BSIM4pTable[];
extern int BSIM4mPTSize,BSIM4pTSize;
extern int BSIM4mParam(int,IFvalue*,GENmodel*);
extern int BSIM4param(int,IFvalue*,GENinstance*,IFvalue*);
/* This transport is typed model data, not a SPICE parser. Only upstream input metadata is admitted. */
static int parameters(const char *path,BSIM4model *m,BSIM4instance *h) {
  FILE *f=fopen(path,"r");char line[1024],scope[16],name[128],value[256],extra[2];int lines=0;
  if(!f)return 20;
  while(fgets(line,sizeof(line),f)) {
    IFparm *table;int size,found=0;IFvalue v={0};char *end;double number;
    if(++lines>2048||!strchr(line,'\n')&&!feof(f)){fclose(f);return 21;}
    if(sscanf(line,"%15s %127s %255s %1s",scope,name,value,extra)!=3){fclose(f);return 22;}
    if(strcmp(scope,"model")==0){table=BSIM4mPTable;size=BSIM4mPTSize;}
    else if(strcmp(scope,"instance")==0){table=BSIM4pTable;size=BSIM4pTSize;}
    else {fclose(f);return 23;}
    for(int i=0;i<size;i++)if(!strcmp(table[i].keyword,name)&&(table[i].dataType&IF_SET)) {
      int type=table[i].dataType&IF_VARTYPES,status;
      if(type==IF_STRING) {
        if(strcmp(name,"version")||strcmp(value,"4.8.2")&&strcmp(value,"4.82")){fclose(f);return 24;}
        v.sValue="4.8.2";
      } else {
        number=strtod(value,&end);if(*end||!isfinite(number)){fclose(f);return 25;}
        if(type==IF_REAL){if(!strcmp(name,"version")&&number!=4.82){fclose(f);return 24;}v.rValue=number;}
        else if(type==IF_INTEGER||type==IF_FLAG) {
          if(number!=floor(number)||number<-2147483647||number>2147483647){fclose(f);return 26;}
          v.iValue=(int)number;
        } else {fclose(f);return 27;}
      }
      status=table==BSIM4mPTable?BSIM4mParam(table[i].id,&v,(GENmodel*)m):BSIM4param(table[i].id,&v,(GENinstance*)h,NULL);
      if(status){fclose(f);return 28;}found=1;break;
    }
    if(!found){fclose(f);return 29;}
  }
  fclose(f);return 0;
}
int main(int argc,char **argv) {
  BSIM4model *m=calloc(1,sizeof(*m)); BSIM4instance *h=calloc(1,sizeof(*h));
  CKTcircuit c={0}; SMPmatrix sparse={0}; TSKtask task={0}; int nstate=0,status; double vd=1,vg=1,vb=0,dcf[N]={0}; FILE *output;
  if(!m||!h) return 10;
  circuit.ci_curTask=&task; frontend.IFerror=diagnostic;
  m->BSIM4instances=h;m->BSIM4modName="model";h->BSIM4modPtr=m;h->BSIM4name="m1";
  h->BSIM4dNode=1;h->BSIM4gNodeExt=2;h->BSIM4sNode=3;h->BSIM4bNode=4;
  h->BSIM4l=1e-6;h->BSIM4lGiven=1;h->BSIM4w=10e-6;h->BSIM4wGiven=1;
  if(argc!=6)return 30;
  /* Evaluation jobs are immutable; a rerun must select a fresh result path. */
  { FILE *existing=fopen(argv[5],"r");if(existing){fclose(existing);return 34;} }
  { char *end;vd=strtod(argv[2],&end);if(end==argv[2]||*end||!isfinite(vd))return 31;
    vg=strtod(argv[3],&end);if(end==argv[3]||*end||!isfinite(vg))return 31;
    vb=strtod(argv[4],&end);if(end==argv[4]||*end||!isfinite(vb))return 31; }
  status=parameters(argv[1],m,h);if(status)return status;
  /* This first extraction excludes stateful NQS profiles instead of pretending to integrate them. */
  if(m->BSIM4trnqsMod||m->BSIM4acnqsMod||h->BSIM4trnqsMod||h->BSIM4acnqsMod)return 32;
  c.CKTtemp=c.CKTnomTemp=300.15;c.CKTgmin=1e-12;c.CKTreltol=1e-3;
  c.CKTabstol=1e-12;c.CKTvoltTol=1e-6;c.CKTrhs=rhs;c.CKTrhsOld=old;c.CKTstate0=states;
  status=BSIM4setup(&sparse,(GENmodel*)m,&c,&nstate);if(status||nstate>=512) return 11;
  status=BSIM4temp((GENmodel*)m,&c);if(status||model_fatal) return 12;
  /* Seed the full local topology at fixed bias. Internal nodes remain separate matrix unknowns. */
  old[1]=vd;old[2]=vg;old[3]=0;old[4]=vb;
  old[h->BSIM4dNodePrime]=vd;old[h->BSIM4gNodePrime]=vg;old[h->BSIM4gNodeMid]=vg;
  old[h->BSIM4sNodePrime]=0;old[h->BSIM4bNodePrime]=vb;old[h->BSIM4dbNode]=vb;old[h->BSIM4sbNode]=vb;old[0]=0;
  /* Berkeley's history voltages use model polarity, including reverse drain/body junctions. */
  states[h->BSIM4vds]=m->BSIM4type*vd;states[h->BSIM4vgs]=m->BSIM4type*vg;states[h->BSIM4vbs]=m->BSIM4type*vb;
  states[h->BSIM4vbd]=m->BSIM4type*(vb-vd);states[h->BSIM4vdbd]=m->BSIM4type*(vb-vd);
  states[h->BSIM4vges]=m->BSIM4type*vg;states[h->BSIM4vgms]=m->BSIM4type*vg;states[h->BSIM4vdbs]=m->BSIM4type*vb;
  states[h->BSIM4vsbs]=m->BSIM4type*vb;states[h->BSIM4vses]=0;states[h->BSIM4vdes]=m->BSIM4type*vd;  c.CKTmode=MODEDCOP|MODEINITFLOAT;
  status=BSIM4load((GENmodel*)m,&c);if(status||model_fatal||integrations)return 13;
  for(int i=1;i<=count;i++){dcf[i]=-rhs[i];for(int j=1;j<=count;j++)dcf[i]+=matrix[i][j][0]*old[j];}
  memset(matrix,0,sizeof(matrix));memset(rhs,0,sizeof(rhs));
  c.CKTmode=MODEINITSMSIG;c.CKTomega=1;
  status=BSIM4load((GENmodel*)m,&c);if(status||model_fatal||integrations)return 13;
  status=BSIM4acLoad((GENmodel*)m,&c);if(status)return 14;
    if(!isfinite(h->BSIM4cd)||!isfinite(h->BSIM4gm)||!isfinite(h->BSIM4gds)||!isfinite(h->BSIM4gmbs))return 15;
  for(int i=1;i<=count;i++){if(!isfinite(dcf[i]))return 16;for(int j=1;j<=count;j++)if(!isfinite(matrix[i][j][0])||!isfinite(matrix[i][j][1]))return 16;}
  if(!isfinite(h->BSIM4qgate)||!isfinite(h->BSIM4qdrn)||!isfinite(h->BSIM4qbulk)||!isfinite(h->BSIM4qsrc)||!isfinite(states[h->BSIM4qg])||!isfinite(states[h->BSIM4qd])||!isfinite(states[h->BSIM4qb]))return 16;
  output=fopen(argv[5],"w");if(!output)return 33;
  fprintf(output,"{\"cd\":%.17g,\"gm\":%.17g,\"gds\":%.17g,\"gmbs\":%.17g,\"intrinsicQ\":[%.17g,%.17g,%.17g,%.17g],\"statesQ\":[%.17g,%.17g,%.17g],\"nodes\":%d,\"integrations\":%d,\"f\":[",h->BSIM4cd,h->BSIM4gm,h->BSIM4gds,h->BSIM4gmbs,h->BSIM4qgate,h->BSIM4qdrn,h->BSIM4qbulk,h->BSIM4qsrc,m->BSIM4type*states[h->BSIM4qg],m->BSIM4type*states[h->BSIM4qd],m->BSIM4type*states[h->BSIM4qb],count,integrations);
  for(int i=1;i<=count;i++)fprintf(output,"%s%.17g",i==1?"":",",dcf[i]);
  fprintf(output,"],\"g\":[");
  for(int i=1;i<=count;i++)for(int j=1;j<=count;j++)fprintf(output,"%s%.17g",i==1&&j==1?"":",",matrix[i][j][0]);
  fprintf(output,"],\"c\":[");
  for(int i=1;i<=count;i++)for(int j=1;j<=count;j++)fprintf(output,"%s%.17g",i==1&&j==1?"":",",matrix[i][j][1]);
  fprintf(output,"],\"evaluatedBias\":[%.17g,%.17g,%.17g]}\n",m->BSIM4type*states[h->BSIM4vds],m->BSIM4type*states[h->BSIM4vgs],m->BSIM4type*states[h->BSIM4vbs]);fclose(output);
  return 0;
}
