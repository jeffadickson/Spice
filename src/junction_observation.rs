//! Explicit model observations reuse the exact compiled charge accessor.
//! No managed duplicate device equation or implicit zero for an unknown model.
use crate::{api::Signal,ac::{AcSample,ComplexValue},compile::CompiledCircuit,
 error::{SimError,SimResult},experiment::ObservableSpec,model::DiodeProfile,transient::Sample};
/// Prepared observation indices are immutable and validated before solving.
pub(crate) struct JunctionProbe { signal_id:String, terms:Vec<usize> }
pub(crate) fn prepare(plan:&CompiledCircuit,specs:&[ObservableSpec])->SimResult<Vec<JunctionProbe>> {
 let mut probes=Vec::new();
 for ObservableSpec::JunctionCapacitance{id,elements} in specs {
  let mut terms=Vec::new();let mut terminals=None;
  for name in elements {
   let index=plan.diodes.iter().position(|d|d.id==*name).ok_or_else(||SimError::invalid("unknown junction observation element"))?;
   let d=&plan.diodes[index];
   if !matches!(d.model,DiodeProfile::Spice(_)|DiodeProfile::JunctionStorage(_)) {
    return Err(SimError::invalid("junction observation requires an explicit SPICE charge law"));
   }
   let pair=(d.p,d.n);if terminals.is_some_and(|old|old!=pair){return Err(SimError::invalid("junction observation terms must be same-oriented parallel junctions"));}
   terminals=Some(pair);terms.push(index);
  }
  probes.push(JunctionProbe{signal_id:format!("c_junction({id})"),terms});
 }
 Ok(probes)
}
fn value(plan:&CompiledCircuit,probe:&JunctionProbe,state:&[f64])->SimResult<f64>{
 let mut total=0.;for &i in &probe.terms {
  let q=plan.diodes[i].charge(state)?.ok_or_else(||SimError::invalid("missing explicit junction charge"))?;
  total+=q.capacitance_farads;
  if !total.is_finite(){return Err(SimError::invalid("junction capacitance observation overflow"));}
 }Ok(total)
}
/// Capacitance is a bias/state scalar in F, never a small-signal voltage phasor.
pub(crate) fn append(plan:&CompiledCircuit,probes:&[JunctionProbe],signals:&mut Vec<Signal>,samples:&mut [Sample],ac:&mut [AcSample],bias:Option<&[f64]>)->SimResult<()> {
 for probe in probes {
  signals.push(Signal{id:probe.signal_id.clone(),quantity:"capacitance",unit:"F"});
  for sample in samples.iter_mut(){let c=value(plan,probe,&sample.values)?;sample.values.push(c);}
  if !ac.is_empty(){let c=value(plan,probe,bias.ok_or_else(||SimError::invalid("missing capacitance observation bias"))?)?;
   for sample in ac.iter_mut(){sample.values.push(ComplexValue{real:c,imag:0.});}}
 }Ok(())
}
