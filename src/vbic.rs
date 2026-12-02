//! Immutable wire parameters and full-node DC provider integration.
use crate::{error::{ErrorCode,SimError,SimResult},ids::NodeId};
use serde::{Deserialize,Serialize};
use std::{collections::BTreeMap,sync::{Arc,OnceLock}};
fn cache()->Arc<OnceLock<SimResult<spice_vbic_host::Model>>>{Arc::new(OnceLock::new())}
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
    cached:Arc<OnceLock<SimResult<spice_vbic_host::Model>>>,
}
impl Model {
    pub(crate) fn validate(&self)->SimResult<()> {
        if !matches!(self.polarity,-1|1)||!self.temperature_celsius.is_finite()||self.temperature_celsius<=-273.15||!self.gmin_siemens.is_finite()||self.gmin_siemens<0.||self.model_parameters.len()+self.instance_parameters.len()>2048||self.internal_node_names.len()>59 {return Err(SimError::invalid("invalid VBIC DC model configuration"));}
        for (name,value) in self.model_parameters.iter().chain(&self.instance_parameters){if name.is_empty()||!name.is_ascii()||name.contains('\0')||!value.is_finite(){return Err(SimError::invalid("invalid VBIC scalar parameter"));}}
        Ok(())
    }
    pub(crate) fn native(&self)->SimResult<&spice_vbic_host::Model>{
        self.cached.get_or_init(||{
            self.validate()?;
            let parameters:Vec<_>=[(spice_vbic_host::Scope::Model,&self.model_parameters),(spice_vbic_host::Scope::Instance,&self.instance_parameters)].into_iter().flat_map(|(scope,values)|values.iter().map(move |(name,value)|spice_vbic_host::Parameter{scope,name:name.clone(),value:spice_vbic_host::Value::CatalogNumber(*value)})).collect();
            let model=spice_vbic_host::Model::new(self.polarity,&parameters,self.temperature_celsius,self.gmin_siemens).map_err(error)?;
            if model.roles().iter().enumerate().any(|(i,role)|(*role==spice_vbic_host::CoordinateRole::ExcessPhaseState)!=(i>=4&&matches!(model.nodes()[i].as_str(),"xf1"|"xf2")))||model.nodes()[4..]!=self.internal_node_names {return Err(SimError::new(ErrorCode::Unsupported,"VBIC internal-node description mismatch"));}Ok(model)
        }).as_ref().map_err(Clone::clone)
    }
    pub(crate) fn evaluate(&self,nodes:&[NodeId],state:&[f64])->SimResult<spice_vbic_host::Trial>{
        let bias:Vec<_>=nodes.iter().map(|node|node.unknown().map_or(0.,|i|state[i])).collect();self.native()?.evaluate(&bias).map_err(error)
    }
    /// Optional fixed-bias storage capability. Exported arrays are already in
    /// public normalized units (u, normalized auxiliary residual, Qaux seconds).
    /// The native facade owns normalization; applying it again is incorrect.
    pub(crate) fn require_charge(&self)->SimResult<spice_vbic_host::DynamicCapability>{
        self.native()?.dynamic_capability().map_err(error)?.ok_or_else(||SimError::new(ErrorCode::Unsupported,"VBIC provider has no fixed-bias charge extension"))
    }
    pub(crate) fn evaluate_dynamic(&self,nodes:&[NodeId],state:&[f64])->SimResult<spice_vbic_host::DynamicTrial>{
        self.require_charge()?;
        let bias:Vec<_>=nodes.iter().map(|node|node.unknown().map_or(0.,|i|state[i])).collect();
        self.native()?.evaluate_dynamic(&bias).map_err(error)
    }
    pub(crate) fn auxiliary_nodes(&self,nodes:&[NodeId])->Vec<NodeId>{self.internal_node_names.iter().enumerate().filter(|(_,n)|matches!(n.as_str(),"xf1"|"xf2")).map(|(i,_)|nodes[i+4]).collect()}
    pub(crate) fn count(&self)->usize {4+self.internal_node_names.len()}
}
fn error(e:spice_vbic_host::Error)->SimError {let code=match &e{spice_vbic_host::Error::InvalidInput(_)=>ErrorCode::InvalidInput,spice_vbic_host::Error::Unavailable(_)=>ErrorCode::Unsupported,spice_vbic_host::Error::Native{code:4,..}=>ErrorCode::Unsupported,spice_vbic_host::Error::Native{code:1|2|3,..}=>ErrorCode::InvalidInput,spice_vbic_host::Error::Native{code:6,..}=>ErrorCode::IoError,spice_vbic_host::Error::Native{..}=>ErrorCode::NumericalFailure};SimError::new(code,e.to_string())}
