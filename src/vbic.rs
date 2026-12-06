//! Immutable wire parameters and full-node DC provider integration.
use crate::{error::{ErrorCode,SimError,SimResult},ids::NodeId};
use serde::{Deserialize,Serialize};
use std::{collections::BTreeMap,sync::{Arc,OnceLock}};

/// Bounded function-result reuse, never accepted transient history. The owner
/// fixes every model/instance parameter; keys contain every local bias bit.
#[derive(Debug,Default)]
struct DynamicMemo {
    slots:std::sync::Mutex<[Option<DynamicEntry>;2]>,
}
#[derive(Debug)]
struct DynamicEntry { key:Vec<u64>, value:Arc<spice_vbic_host::DynamicTrial> }
impl DynamicMemo {
    fn evaluate(&self,bias:&[f64],evaluate:impl FnOnce()->SimResult<spice_vbic_host::DynamicTrial>)
        ->SimResult<Arc<spice_vbic_host::DynamicTrial>> {
        if bias.iter().any(|v|!v.is_finite()) {
            self.clear();return Err(SimError::invalid("nonfinite VBIC memo bias"));
        }
        let key:Vec<_>=bias.iter().map(|v|v.to_bits()).collect();
        {
            let mut slots=self.slots.lock().unwrap_or_else(std::sync::PoisonError::into_inner);
            if let Some(index)=slots.iter().position(|entry|entry.as_ref().is_some_and(|entry|entry.key==key)) {
                slots.swap(0,index);
                tracing::trace!(coordinates=bias.len(),"vbic_fixed_bias_memo_hit");
                return Ok(Arc::clone(&slots[0].as_ref().expect("matched above").value));
            }
        }
        // Native calls stay outside this lock. Concurrent duplicate work is
        // permitted; every stored value is a complete validated pure result.
        match evaluate() {
            Ok(trial)=>{
                let value=Arc::new(trial);
                let mut slots=self.slots.lock().unwrap_or_else(std::sync::PoisonError::into_inner);
                slots[1]=slots[0].take();slots[0]=Some(DynamicEntry{key,value:Arc::clone(&value)});
                Ok(value)
            }
            Err(error)=>{self.clear();Err(error)}
        }
    }
    fn clear(&self){*self.slots.lock().unwrap_or_else(std::sync::PoisonError::into_inner)=[None,None];}
}

#[cfg(test)]
mod dynamic_memo_contracts {
    use super::*;
    fn raw(v:f64)->spice_vbic_host::DynamicTrial {
        spice_vbic_host::DynamicTrial{currents:vec![v],jacobian:vec![v],charges:vec![v],capacitance:vec![v]}
    }
    #[test]
    fn two_exact_biases_are_reused_and_least_recent_bias_is_evicted() {
        let memo=DynamicMemo::default();
        let first=memo.evaluate(&[1.],||Ok(raw(1.))).unwrap();
        let second=memo.evaluate(&[2.],||Ok(raw(2.))).unwrap();
        assert!(Arc::ptr_eq(&first,&memo.evaluate(&[1.],||panic!("exact bias was recomputed")).unwrap()));
        memo.evaluate(&[3.],||Ok(raw(3.))).unwrap();
        assert!(Arc::ptr_eq(&first,&memo.evaluate(&[1.],||panic!("recent bias was evicted")).unwrap()));
        let new_second=memo.evaluate(&[2.],||Ok(raw(2.))).unwrap();
        assert!(!Arc::ptr_eq(&second,&new_second));
    }
    #[test]
    fn signed_zero_and_all_coordinate_bits_are_part_of_the_key() {
        let memo=DynamicMemo::default();
        let a=memo.evaluate(&[0.,1.],||Ok(raw(1.))).unwrap();
        let b=memo.evaluate(&[-0.,1.],||Ok(raw(2.))).unwrap();
        let c=memo.evaluate(&[-0.,1_f64.next_up()],||Ok(raw(3.))).unwrap();
        assert!(!Arc::ptr_eq(&a,&b));assert!(!Arc::ptr_eq(&b,&c));
    }
    #[test]
    fn errors_clear_prior_results_and_nonfinite_inputs_never_enter_the_producer() {
        let memo=DynamicMemo::default();let first=memo.evaluate(&[1.],||Ok(raw(1.))).unwrap();
        assert!(memo.evaluate(&[2.],||Err(SimError::invalid("failed producer"))).is_err());
        let after=memo.evaluate(&[1.],||Ok(raw(1.))).unwrap();assert!(!Arc::ptr_eq(&first,&after));
        assert!(memo.evaluate(&[f64::NAN],||Ok(raw(2.))).is_err());
        memo.clear();
        assert!(!Arc::ptr_eq(&after,&memo.evaluate(&[1.],||Ok(raw(1.))).unwrap()));
    }
    #[test]
    #[ignore="requires explicitly selected trusted Windows full-node QC provider"]
    fn native_owner_memo_matches_independent_context_and_recovers_after_both_error_paths() {
        use spice_vbic_host::{Parameter,Scope,Value};
        let scalars=BTreeMap::from([("rcx".to_string(),10.),("rbx".to_string(),10.),
            ("td".to_string(),20e-12),("cje".to_string(),1e-12)]);
        let parameters:Vec<_>=scalars.iter().map(|(name,value)|Parameter {
            scope:Scope::Model,name:name.clone(),value:Value::CatalogNumber(*value)
        }).collect();
        let reference=spice_vbic_host::Model::new(1,&parameters,27.,0.).unwrap();
        let model=Model{polarity:1,temperature_celsius:27.,gmin_siemens:0.,model_parameters:scalars,
            instance_parameters:BTreeMap::new(),internal_node_names:reference.nodes()[4..].to_vec(),cached:cache()};
        let nodes:Vec<_>=(1..=reference.nodes().len()).map(NodeId).collect();
        let mut bias:Vec<_>=reference.nodes().iter().map(|name| {
            if name.starts_with("coll") || name=="collector" {1.}
            else if name.starts_with("base") {0.6}else{0.}
        }).collect();
        let bits=|trial:&spice_vbic_host::DynamicTrial|trial.currents.iter().chain(&trial.jacobian)
            .chain(&trial.charges).chain(&trial.capacitance).map(|v|v.to_bits()).collect::<Vec<_>>();
        let first=model.evaluate_dynamic(&nodes,&bias).unwrap();
        assert_eq!(bits(&first),bits(&reference.evaluate_dynamic(&bias).unwrap()));
        let circuit=crate::circuit::Circuit {
            nodes:(0..=nodes.len()).map(|i|if i==0{"0".into()}else{format!("v{i}")}).collect(),
            elements:vec![crate::circuit::Element::Vbic{id:"q".into(),p:nodes[0],base:nodes[1],n:nodes[2],
                substrate:nodes[3],internal_nodes:nodes[4..].to_vec(),model:model.clone()}],
        };
        let audit_options=crate::audit::AuditOptions::default();
        // Arbitrary finite states may fail KCL; the invariant is that corrupting
        // solver memo data cannot change any independently recomputed audit.
        let before_be=crate::audit::backward_euler_step(&circuit,&bias,&bias,1e-9,audit_options).unwrap();
        let ac=crate::ac::AcSample{frequency_hz:1e6,values:(0..nodes.len()).map(|i|
            crate::ac::ComplexValue{real:(i+1) as f64/100.,imag:-((i+1) as f64)/200.}).collect()};
        let before_ac=crate::audit::ac_at_bias(&circuit,&ac,&[],audit_options,Some(&bias)).unwrap();
        // Deliberately corrupt only the optimization entry. The audit path must
        // recompute the native law rather than agreeing with this cached fault.
        {
            let prepared=model.prepared().unwrap();
            let mut slots=prepared.dynamic.slots.lock().unwrap();
            let mut poisoned=(*first).clone();
            poisoned.currents[0]+=1.;
            poisoned.jacobian[0]+=1.;
            poisoned.capacitance[0]+=1.;
            slots[0].as_mut().unwrap().value=Arc::new(poisoned);
        }
        assert_ne!(bits(&model.evaluate_dynamic(&nodes,&bias).unwrap()),bits(&first));
        assert_eq!(bits(&model.evaluate_dynamic_reference(&nodes,&bias).unwrap()),bits(&first));
        let after_be=crate::audit::backward_euler_step(&circuit,&bias,&bias,1e-9,audit_options).unwrap();
        let after_ac=crate::audit::ac_at_bias(&circuit,&ac,&[],audit_options,Some(&bias)).unwrap();
        assert_eq!(serde_json::to_value(before_be).unwrap(),serde_json::to_value(after_be).unwrap());
        assert_eq!(serde_json::to_value(before_ac).unwrap(),serde_json::to_value(after_ac).unwrap());
        model.prepared().unwrap().dynamic.clear();
        let first=model.evaluate_dynamic(&nodes,&bias).unwrap();
        assert!(Arc::ptr_eq(&first,&model.clone().evaluate_dynamic(&nodes,&bias).unwrap()));
        let mut other=bias.clone();other[0]+=0.01;
        let second=model.evaluate_dynamic(&nodes,&other).unwrap();
        assert_eq!(bits(&second),bits(&reference.evaluate_dynamic(&other).unwrap()));
        assert!(Arc::ptr_eq(&first,&model.evaluate_dynamic(&nodes,&bias).unwrap()));
        let mut bad=bias.clone();bad[0]=f64::MAX;bad[1]=-f64::MAX;
        assert!(model.evaluate_dynamic(&nodes,&bad).is_err());
        let recovered=model.evaluate_dynamic(&nodes,&bias).unwrap();
        assert!(!Arc::ptr_eq(&first,&recovered));assert_eq!(bits(&recovered),bits(&first));
        assert!(model.evaluate(&nodes,&bad).is_err());
        let after_dc_error=model.evaluate_dynamic(&nodes,&bias).unwrap();
        assert!(!Arc::ptr_eq(&recovered,&after_dc_error));assert_eq!(bits(&after_dc_error),bits(&first));
        // A distinct local coordinate must not alias the prior complete bias.
        bias[0]=bias[0].next_up();
        assert_eq!(bits(&model.evaluate_dynamic(&nodes,&bias).unwrap()),bits(&reference.evaluate_dynamic(&bias).unwrap()));
    }
}
#[derive(Debug)]
struct Prepared { model:spice_vbic_host::Model, dynamic:DynamicMemo }
fn cache()->Arc<OnceLock<SimResult<Prepared>>>{Arc::new(OnceLock::new())}
/// Exact upstream parameter units are preserved. Internal names define the full
/// local-node order; executable and logging paths are never part of wire data.
#[derive(Debug,Clone,Serialize,Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Model {
    polarity:i32,
    temperature_celsius:f64,
    gmin_siemens:f64,
    model_parameters:BTreeMap<String,f64>,
    instance_parameters:BTreeMap<String,f64>,
    internal_node_names:Vec<String>,
    #[serde(skip,default="cache")]
    cached:Arc<OnceLock<SimResult<Prepared>>>,
}
impl Model {
    pub(crate) fn validate(&self)->SimResult<()> {
        if !matches!(self.polarity,-1|1)||!self.temperature_celsius.is_finite()||self.temperature_celsius<=-273.15||!self.gmin_siemens.is_finite()||self.gmin_siemens<0.||self.model_parameters.len()+self.instance_parameters.len()>2048||self.internal_node_names.len()>59 {return Err(SimError::invalid("invalid VBIC DC model configuration"));}
        for (name,value) in self.model_parameters.iter().chain(&self.instance_parameters){if name.is_empty()||!name.is_ascii()||name.contains('\0')||!value.is_finite(){return Err(SimError::invalid("invalid VBIC scalar parameter"));}}
        Ok(())
    }
    fn prepared(&self)->SimResult<&Prepared>{
        self.cached.get_or_init(||{
            self.validate()?;
            let parameters:Vec<_>=[(spice_vbic_host::Scope::Model,&self.model_parameters),(spice_vbic_host::Scope::Instance,&self.instance_parameters)].into_iter().flat_map(|(scope,values)|values.iter().map(move |(name,value)|spice_vbic_host::Parameter{scope,name:name.clone(),value:spice_vbic_host::Value::CatalogNumber(*value)})).collect();
            let model=spice_vbic_host::Model::new(self.polarity,&parameters,self.temperature_celsius,self.gmin_siemens).map_err(error)?;
            if model.roles().iter().enumerate().any(|(i,role)|(*role==spice_vbic_host::CoordinateRole::ExcessPhaseState)!=(i>=4&&matches!(model.nodes()[i].as_str(),"xf1"|"xf2")))||model.nodes()[4..]!=self.internal_node_names {return Err(SimError::new(ErrorCode::Unsupported,"VBIC internal-node description mismatch"));}Ok(Prepared{model,dynamic:DynamicMemo::default()})
        }).as_ref().map_err(Clone::clone)
    }
    pub(crate) fn native(&self)->SimResult<&spice_vbic_host::Model>{Ok(&self.prepared()?.model)}
    pub(crate) fn evaluate(&self,nodes:&[NodeId],state:&[f64])->SimResult<spice_vbic_host::Trial>{
        let bias:Vec<_>=nodes.iter().map(|node|node.unknown().map_or(0.,|i|state[i])).collect();
        let prepared=self.prepared()?;let result=prepared.model.evaluate(&bias).map_err(error);
        if result.is_err(){prepared.dynamic.clear();}result
    }
    /// Optional fixed-bias storage capability. Exported arrays are already in
    /// public normalized units (u, normalized auxiliary residual, Qaux seconds).
    /// The native facade owns normalization; applying it again is incorrect.
    pub(crate) fn require_charge(&self)->SimResult<spice_vbic_host::DynamicCapability>{
        self.native()?.dynamic_capability().map_err(error)?.ok_or_else(||SimError::new(ErrorCode::Unsupported,"VBIC provider has no fixed-bias charge extension"))
    }
    pub(crate) fn evaluate_dynamic(&self,nodes:&[NodeId],state:&[f64])->SimResult<Arc<spice_vbic_host::DynamicTrial>>{
        self.require_charge()?;
        let bias:Vec<_>=nodes.iter().map(|node|node.unknown().map_or(0.,|i|state[i])).collect();
        let prepared=self.prepared()?;
        prepared.dynamic.evaluate(&bias,||{
            let started=tracing::enabled!(target:"circuit_simulator::profile",tracing::Level::DEBUG)
                .then(std::time::Instant::now);
            let result=prepared.model.evaluate_dynamic(&bias).map_err(error);
            if let Some(started)=started {
                tracing::debug!(target:"circuit_simulator::profile",stage="vbic_native_fixed_bias",
                    elapsed_us=started.elapsed().as_secs_f64()*1e6,success=result.is_ok());
            }
            result
        })
    }
    /// Recompute the model law without consulting or populating the optimization
    /// memo. Audits must not echo a corrupted cached solver result.
    pub(crate) fn evaluate_dynamic_reference(&self,nodes:&[NodeId],state:&[f64])->SimResult<spice_vbic_host::DynamicTrial>{
        self.require_charge()?;
        let bias:Vec<_>=nodes.iter().map(|node|node.unknown().map_or(0.,|i|state[i])).collect();
        let prepared=self.prepared()?;
        let result=prepared.model.evaluate_dynamic(&bias).map_err(error);
        if result.is_err(){prepared.dynamic.clear();}
        result
    }
    pub(crate) fn auxiliary_nodes(&self,nodes:&[NodeId])->Vec<NodeId>{self.internal_node_names.iter().enumerate().filter(|(_,n)|matches!(n.as_str(),"xf1"|"xf2")).map(|(i,_)|nodes[i+4]).collect()}
    pub(crate) fn count(&self)->usize {4+self.internal_node_names.len()}
}
fn error(e:spice_vbic_host::Error)->SimError {let code=match &e{spice_vbic_host::Error::InvalidInput(_)=>ErrorCode::InvalidInput,spice_vbic_host::Error::Unavailable(_)=>ErrorCode::Unsupported,spice_vbic_host::Error::Native{code:4,..}=>ErrorCode::Unsupported,spice_vbic_host::Error::Native{code:1|2|3,..}=>ErrorCode::InvalidInput,spice_vbic_host::Error::Native{code:6,..}=>ErrorCode::IoError,spice_vbic_host::Error::Native{..}=>ErrorCode::NumericalFailure};SimError::new(code,e.to_string())}
