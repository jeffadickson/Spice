#ifndef SPICE_LTRA_HISTORY_ABI_H
#define SPICE_LTRA_HISTORY_ABI_H
/* Version 0x00010000. Caller retains all input storage; no pointer is retained.
 * LC/RLC only, G=0. Parameters per chosen length unit; length uses that unit.
 * This model boundary does not accept a step or choose an integration method. */
typedef struct {double resistance,inductance,capacitance,conductance,length;} SpiceLtraParameters;
/* Values: V1+,V1-,V2+,V2-,I1,I2. Currents enter positive terminals. */
typedef struct {double time,values[6];} SpiceLtraSample;
/* Row-major A*x=b. breakpoint is > trial time or positive infinity. */
typedef struct {double matrix[6][6],rhs[6],breakpoint,delay;} SpiceLtraTrial;
unsigned spice_ltra_abi_version(void);
/* 0 success; -1 malformed history/time; -2 delay violation; -3 unsupported
 * or numerically invalid parameters; -4 time-array allocation failure.
 * Upstream allocations can abort on OOM: this is not process isolation. */
int spice_ltra_evaluate(const SpiceLtraParameters*,const SpiceLtraSample*,int,double,SpiceLtraTrial*);
#endif
