/* Proof-only full-node storage evaluation. All configuration/topology is owned by
 * the existing immutable DC facade; no accepted integration history is stored.
 * Local proof electrical x is V, F is A, Q is C, G is A/V and C is C/V.
 * Here xf coordinates use i_eq=(1 A)*u; public u and auxiliary residuals remain
 * dimensionless under the existing one-amp normalization. See README transforms.
 * Local A-equivalent xf coordinates have
 * upstream current-like normalization (A); their F rows are A and Q rows A*s,
 * so state derivatives G are dimensionless and C have seconds units. */
extern int VBICacLoad(GENmodel*,CKTcircuit*);
extern int VBICpzLoad(GENmodel*,CKTcircuit*,SPcomplex*);
static void q_pair(double *q,int p,int n,double value) { if(p)q[p-1]+=value;if(n)q[n-1]-=value; }
static int evaluate_dynamic(vbic_context *c,const double *x,uint32_t n,double *f,double *g,double *q,double *cap) {
 double local_f[N],local_g[N*N],local_q[N]={0},local_c[N*N];int status;
 if(!c||!x||!f||!g||!q||!cap)return VBIC_INPUT;
 if(c->phase!=1)return VBIC_STATE;
 if(n!=c->count)return VBIC_BUFFER;
 /* This model-only proof does not admit an active fifth thermal coordinate. */
 if(c->instance->VBICtempNode!=0)return VBIC_UNSUPPORTED;
 for(uint32_t i=0;i<n;i++)if(!isfinite(x[i]))return VBIC_INPUT;
 status=vbic_evaluate_dc(c,x,n,local_f,n,local_g,n*n);if(status)return status;
 /* evaluate_dc seeded both CKTrhsOld and branch state0 at this exact fixed
  * bias and already refused any limiting. SMSIG records unintegrated Q/dQ. */
 memset(c->matrix,0,sizeof(c->matrix));memset(c->rhs,0,sizeof(c->rhs));
 c->circuit.CKTmode=MODEINITSMSIG;c->circuit.CKTbypass=0;c->integrations=c->fatal=0;
 active=c;status=VBICload((GENmodel*)c->model,&c->circuit);active=NULL;
 if(status||c->fatal||c->integrations){c->phase=2;return VBIC_MODEL;}
 VBICinstance *h=c->instance;double type=c->model->VBICtype;
 /* Signed charges use the same pair incidences as the pinned AC stamps;
  * polarity converts upstream normalized electrical Q to physical node Q. */
 q_pair(local_q,h->VBICbaseBINode,h->VBICemitEINode,type*c->states[h->VBICqbe]);
 q_pair(local_q,h->VBICbaseBXNode,h->VBICemitEINode,type*c->states[h->VBICqbex]);
 q_pair(local_q,h->VBICbaseBINode,h->VBICcollCINode,type*c->states[h->VBICqbc]);
 q_pair(local_q,h->VBICbaseBINode,h->VBICcollCXNode,type*c->states[h->VBICqbcx]);
 q_pair(local_q,h->VBICbaseBXNode,h->VBICbaseBPNode,type*c->states[h->VBICqbep]);
 q_pair(local_q,h->VBICsubsSINode,h->VBICbaseBPNode,type*c->states[h->VBICqbcp]);
 q_pair(local_q,h->VBICbaseNode,h->VBICemitNode,type*c->states[h->VBICqbeo]);
 q_pair(local_q,h->VBICbaseNode,h->VBICcollNode,type*c->states[h->VBICqbco]);
 if(h->VBIC_excessPhase){local_q[h->VBICxf1Node-1]=c->states[h->VBICqxf1];local_q[h->VBICxf2Node-1]=c->states[h->VBICqxf2];}
 /* Independent full local AC loader stamps every cross/overlap/substrate term.
  * Unit omega gives the storage derivative in the imaginary matrix directly. */
 c->circuit.CKTomega=1.;memset(c->matrix,0,sizeof(c->matrix));active=c;status=VBICacLoad((GENmodel*)c->model,&c->circuit);active=NULL;
 if(status||c->fatal){c->phase=2;return VBIC_MODEL;}
 for(uint32_t i=0;i<n;i++)for(uint32_t j=0;j<n;j++)local_c[i*n+j]=c->matrix[i+1][j+1][1];
 for(uint32_t i=0;i<n;i++){if(!isfinite(local_q[i])){c->phase=2;return VBIC_MODEL;}for(uint32_t j=0;j<n;j++)if(!isfinite(local_c[i*n+j])){c->phase=2;return VBIC_MODEL;}}
 /* Atomically publish only complete finite arrays. Capacities are fixed by
  * this internal proof function; promotion requires a versioned public ABI. */
 memcpy(f,local_f,n*sizeof(double));memcpy(g,local_g,n*n*sizeof(double));memcpy(q,local_q,n*sizeof(double));memcpy(cap,local_c,n*n*sizeof(double));return VBIC_OK;
}
/* Internal proof boundary: capacities are counts of doubles and all four output
 * arrays must be disjoint. Alias checking is deliberately caller-owned here,
 * matching ABI1; this is not a production ABI declaration. */
static int evaluate_checked(vbic_context *c,const double *x,uint32_t n,double *f,uint32_t nf,double *g,uint32_t ng,double *q,uint32_t nq,double *cap,uint32_t nc) {
 if(!c||!x||!f||!g||!q||!cap)return VBIC_INPUT;
 if(n!=c->count||nf<n||ng<n*n||nq<n||nc<n*n)return VBIC_BUFFER;
 return evaluate_dynamic(c,x,n,f,g,q,cap);
}
