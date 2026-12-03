use crate::{
    error::{ErrorCode, SimError, SimResult},
    ids::NodeId,
};
use serde::{Deserialize, Serialize};
use std::collections::BTreeSet;
/// Maximum declared nodes including ground; independent of source and element limits.
pub const MAX_CIRCUIT_NODES: usize = 1024;
/// Maximum primitive/expanded elements; nodal and branch unknown budgets remain independent.
pub const MAX_CIRCUIT_ELEMENTS: usize = 4096;
fn unit_factor_offset() -> f64 { 1. }
fn is_unit_factor_offset(value: &f64) -> bool { *value == 1. }
/// SI terminal conventions: currents flow p -> n, including source and inductor branches.
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(tag = "kind", rename_all = "snake_case", deny_unknown_fields)]
pub enum Element {
    /// Exact uniform distributed four-terminal RL(C) line, G=0; DC/AC only.
    Ltra {
        id:String,
        p:NodeId,
        n:NodeId,
        p2:NodeId,
        n2:NodeId,
        model:crate::ltra::Model,
        #[serde(default,skip_serializing_if="Option::is_none")]
        history_controls:Option<crate::ltra::HistoryControls>,
    },
    /// DC-only exact BSIM4, with all internal voltages explicit in local order.
    /// Full-node four-terminal VBIC; base/substrate are physical terminals.
    Vbic { id:String,p:NodeId,n:NodeId,base:NodeId,substrate:NodeId,internal_nodes:Vec<NodeId>,model:crate::vbic::Model },
    Bsim482 { id:String,p:NodeId,n:NodeId,gate:NodeId,bulk:NodeId,internal_nodes:Vec<NodeId>,model:crate::bsim482::Model },
    /// DC-only BSIM1, retaining every native drain/source prime voltage.
    Bsim1 { id:String,p:NodeId,n:NodeId,gate:NodeId,bulk:NodeId,internal_nodes:Vec<NodeId>,model:crate::bsim1::Model },
    /// Full-node constant-base Gummel-Poon, DC only; C/B/E/S order is explicit.
    GummelPoon { id:String,p:NodeId,n:NodeId,base:NodeId,substrate:NodeId,internal_nodes:Vec<NodeId>,model:crate::gp::Model },
    /// Memoryless I(P->N)=(Vp-Vn)/R(Vcp-Vcn), high-impedance control.
    BehavioralResistor {
        id: String, p: NodeId, n: NodeId, cp: NodeId, cn: NodeId,
        expression: crate::expression::Expr,
    },
    /// DC-only voltage relation Vp-Vn=expression(Vcp-Vcn), with P-to-N branch current.
    BehavioralVoltage {
        id: String, p: NodeId, n: NodeId, cp: NodeId, cn: NodeId,
        expression: crate::expression::Expr,
    },
    /// Current-only four-terminal MOS1 channel; body and overlap storage are explicit companions.
    Mos1Channel {
        id: String,
        p: NodeId,
        n: NodeId,
        gate: NodeId,
        bulk: NodeId,
        model: crate::mos1::Mos1Model,
    },
    /// Four terminal bulk BSIM3 3.3.0 device; D/G/S/B currents enter the model.
    Bsim330 {
        id: String,
        p: NodeId,
        n: NodeId,
        gate: NodeId,
        bulk: NodeId,
        model: crate::bsim330::Model,
    },
    /// Pinned static FD SOI NMOS profile with independent back gate E.
    BsimSoiFdReference {
        id: String,
        p: NodeId,
        n: NodeId,
        gate: NodeId,
        back_gate: NodeId,
    },
    /// Charge-only junction companion. Transport IS is a Q scale and contributes
    /// no conduction F; sense branches can therefore exclude displacement.
    JunctionStorage {
        id: String,
        p: NodeId,
        n: NodeId,
        model: crate::spice_diode::SpiceDiodeModel,
        /// Optional normalized BC coupling; absent retains the legacy wire law.
        #[serde(default, skip_serializing_if = "Option::is_none")]
        early_effect: Option<crate::spice_diode::EarlyChargeControl>,
    },
    /// SPICE depletion and diffusion charge evaluated with effective SI parameters.
    SpiceDiode {
        id: String,
        p: NodeId,
        n: NodeId,
        model: crate::spice_diode::SpiceDiodeModel,
    },
    Resistor {
        id: String,
        p: NodeId,
        n: NodeId,
        ohms: f64,
    },
    Capacitor {
        id: String,
        p: NodeId,
        n: NodeId,
        farads: f64,
    },
    /// Magnetic linkage only: no electrical terminals or independent branch.
    MutualInductance { id:String, p:NodeId, n:NodeId, first:String, second:String, coefficient:f64 },
    Inductor {
        id: String,
        p: NodeId,
        n: NodeId,
        henries: f64,
    },
    Voltage {
        id: String,
        p: NodeId,
        n: NodeId,
        volts: f64,
    },
    Current {
        id: String,
        p: NodeId,
        n: NodeId,
        amps: f64,
    },
    /// Voltage-controlled current source; current p -> n equals siemens*(cp-cn).
    Vccs {
        id: String,
        p: NodeId,
        n: NodeId,
        cp: NodeId,
        cn: NodeId,
        siemens: f64,
    },
    /// Voltage-controlled voltage source; V(p)-V(n) equals gain*(V(cp)-V(cn)).
    Vcvs {
        id: String,
        p: NodeId,
        n: NodeId,
        cp: NodeId,
        cn: NodeId,
        gain: f64,
    },
    /// Smooth PSpice VSWITCH with ideal high-impedance differential control.
    PspiceSwitch {
        id: String,
        p: NodeId,
        n: NodeId,
        cp: NodeId,
        cn: NodeId,
        ron: f64,
        roff: f64,
        von: f64,
        voff: f64,
    },
    /// Current-controlled current source; current p -> n equals gain*i(control_id).
    Cccs {
        id: String,
        p: NodeId,
        n: NodeId,
        control_id: String,
        gain: f64,
    },
    /// High-impedance voltage modulation of a P-to-N branch current control.
    /// Iout=gain*i(control_id)*(factor_offset+voltage_coefficient*(Vcp-Vcn)); offset defaults to one.
    VoltageScaledCccs {
        id: String, p: NodeId, n: NodeId, cp: NodeId, cn: NodeId,
        control_id: String, gain: f64, voltage_coefficient: f64,
        /// Finite dimensionless offset; omitted legacy requests retain one.
        #[serde(default="unit_factor_offset", skip_serializing_if="is_unit_factor_offset")]
        factor_offset: f64,
    },
    /// Current-controlled voltage source; V(p)-V(n) equals ohms*i(control_id).
    Ccvs {
        id: String,
        p: NodeId,
        n: NodeId,
        control_id: String,
        ohms: f64,
    },
    /// Shockley diode with current defined from p to n.
    Diode {
        id: String,
        p: NodeId,
        n: NodeId,
        saturation_amps: f64,
        thermal_volts: f64,
    },
    /// Unchanged Shockley conduction plus explicit constant parallel capacitance.
    DiodeWithCapacitance {
        id: String,
        p: NodeId,
        n: NodeId,
        saturation_amps: f64,
        thermal_volts: f64,
        farads: f64,
    },
}
impl Element {
    pub fn id(&self) -> &str {
        match self {
            Self::Ltra {id,..} | Self::Vbic {id,..} | Self::Bsim482 {id,..} | Self::Bsim1 {id,..} | Self::GummelPoon {id,..} | Self::MutualInductance { id, .. } | Self::BsimSoiFdReference { id, .. }
            | Self::Bsim330 { id, .. }
            | Self::Mos1Channel { id, .. }
            | Self::Resistor { id, .. }
            | Self::JunctionStorage { id, .. }
            | Self::SpiceDiode { id, .. }
            | Self::Capacitor { id, .. }
            | Self::Inductor { id, .. }
            | Self::Voltage { id, .. }
            | Self::Current { id, .. }
            | Self::Vccs { id, .. }
            | Self::Vcvs { id, .. }
            | Self::BehavioralVoltage { id, .. }
            | Self::BehavioralResistor { id, .. }
            | Self::PspiceSwitch { id, .. }
            | Self::Cccs { id, .. }
            | Self::VoltageScaledCccs { id, .. }
            | Self::Ccvs { id, .. }
            | Self::Diode { id, .. }
            | Self::DiodeWithCapacitance { id, .. } => id,
        }
    }
    pub(crate) fn native_mos(&self) -> Option<([NodeId; 4], crate::bsim330::NativeModel)> {
        use crate::bsim330::NativeModel;
        match self {
            Self::Bsim330 {
                p,
                n,
                gate,
                bulk,
                model,
                ..
            } => Some(([*p, *gate, *n, *bulk], NativeModel::Bulk(*model))),
            Self::BsimSoiFdReference {
                p,
                n,
                gate,
                back_gate,
                ..
            } => Some(([*p, *gate, *n, *back_gate], NativeModel::SoiFd)),
            _ => None,
        }
    }

    /// Complete ordered BSIM4 local topology, including all private unknowns.
    pub(crate) fn native_bsim482(&self)->Option<(Vec<NodeId>,&crate::bsim482::Model)> {
        if let Self::Bsim482{p,n,gate,bulk,internal_nodes,model,..}=self {
            let mut nodes=vec![*p,*gate,*n,*bulk];nodes.extend(internal_nodes);Some((nodes,model))
        } else {None}
    }
    /// Complete ordered BSIM1 local topology, including all private unknowns.
    pub(crate) fn native_bsim1(&self)->Option<(Vec<NodeId>,&crate::bsim1::Model)> {
        if let Self::Bsim1{p,n,gate,bulk,internal_nodes,model,..}=self {
            let mut nodes=vec![*p,*gate,*n,*bulk];nodes.extend(internal_nodes);Some((nodes,model))
        } else {None}
    }
    pub(crate) fn native_gp(&self)->Option<(Vec<NodeId>,&crate::gp::Model)> {
        if let Self::GummelPoon{p,n,base,substrate,internal_nodes,model,..}=self {
            let mut nodes=vec![*p,*base,*n,*substrate];nodes.extend(internal_nodes);Some((nodes,model))
        } else {None}
    }
    /// Complete upstream C/B/E/S and internal coordinate order.
    pub(crate) fn native_vbic(&self)->Option<(Vec<NodeId>,&crate::vbic::Model)> {
        if let Self::Vbic{p,n,base,substrate,internal_nodes,model,..}=self {
            let mut nodes=vec![*p,*base,*n,*substrate];nodes.extend(internal_nodes);Some((nodes,model))
        }else{None}
    }

    /// Every referenced electrical/control/private coordinate for ownership checks.
    fn references_node(&self,node:NodeId)->bool{
        let (p,n)=self.terminals();if p==node||n==node{return true;}
        match self {
            Self::Ltra{p2,n2,..}=>*p2==node||*n2==node, Self::Vbic{base,substrate,internal_nodes,..}=>*base==node||*substrate==node||internal_nodes.contains(&node),
            Self::Bsim482{gate,bulk,internal_nodes,..}=>*gate==node||*bulk==node||internal_nodes.contains(&node),
            Self::Bsim1{gate,bulk,internal_nodes,..}=>*gate==node||*bulk==node||internal_nodes.contains(&node),
            Self::GummelPoon{base,substrate,internal_nodes,..}=>*base==node||*substrate==node||internal_nodes.contains(&node),
            Self::Bsim330{gate,bulk,..}|Self::Mos1Channel{gate,bulk,..}=>*gate==node||*bulk==node,
            Self::BsimSoiFdReference{gate,back_gate,..}=>*gate==node||*back_gate==node,
            Self::Vccs{cp,cn,..}|Self::Vcvs{cp,cn,..}|Self::PspiceSwitch{cp,cn,..}|Self::BehavioralVoltage{cp,cn,..}|Self::BehavioralResistor{cp,cn,..}|Self::VoltageScaledCccs{cp,cn,..}=>*cp==node||*cn==node,
            Self::JunctionStorage{early_effect:Some(control),..}=>control.cp==node||control.cn==node,
            _=>false,
        }
    }
    pub fn terminals(&self) -> (NodeId, NodeId) {
        match self {
            Self::MutualInductance{..} => (NodeId(0),NodeId(0)),
            Self::Ltra {p,n,..} | Self::Vbic {p,n,..} | Self::Bsim482 {p,n,..} | Self::Bsim1 {p,n,..} | Self::GummelPoon {p,n,..} | Self::BsimSoiFdReference { p, n, .. }
            | Self::Bsim330 { p, n, .. }
            | Self::Mos1Channel { p, n, .. }
            | Self::Resistor { p, n, .. }
            | Self::JunctionStorage { p, n, .. }
            | Self::SpiceDiode { p, n, .. }
            | Self::Capacitor { p, n, .. }
            | Self::Inductor { p, n, .. }
            | Self::Voltage { p, n, .. }
            | Self::Current { p, n, .. }
            | Self::Vccs { p, n, .. }
            | Self::Vcvs { p, n, .. }
            | Self::BehavioralVoltage { p, n, .. }
            | Self::BehavioralResistor { p, n, .. }
            | Self::PspiceSwitch { p, n, .. }
            | Self::Cccs { p, n, .. }
            | Self::VoltageScaledCccs { p, n, .. }
            | Self::Ccvs { p, n, .. }
            | Self::Diode { p, n, .. }
            | Self::DiodeWithCapacitance { p, n, .. } => (*p, *n),
        }
    }
}
/// Explicit ground and stable ordered node identities; no mutable compiled-plan backdoor.
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Circuit {
    pub nodes: Vec<String>,
    pub elements: Vec<Element>,
}
impl Circuit {
    /// Normalized native state coordinates are not electrical node potentials.
    pub(crate) fn is_auxiliary(&self,node:NodeId)->bool{self.elements.iter().any(|e|e.native_vbic().is_some_and(|(nodes,m)|m.auxiliary_nodes(&nodes).contains(&node)))}
    pub fn validate(&self) -> SimResult<()> {
        if self.nodes.first().map(String::as_str) != Some("0") {
            return Err(SimError::invalid("nodes[0] must be ground 0"));
        }
        if self.nodes.len() > MAX_CIRCUIT_NODES || self.elements.len() > MAX_CIRCUIT_ELEMENTS {
            return Err(SimError::new(
                ErrorCode::ResourceExhausted,
                "reference circuit limit exceeded",
            ));
        }
        let mut names = BTreeSet::new();
        for name in &self.nodes {
            if name.is_empty() || name.len() > 256 || !names.insert(name) {
                return Err(SimError::invalid(
                    "node names must be nonempty, unique and at most 256 bytes",
                ));
            }
        }
        let mut ids = BTreeSet::new();
        for e in &self.elements {
            if e.id().is_empty() || e.id().len() > 256 || !ids.insert(e.id()) {
                return Err(SimError::invalid(
                    "element IDs must be nonempty, unique and at most 256 bytes",
                ));
            }
            let (p, n) = e.terminals();
            // A validated SPICE junction tied entirely to reference ground has no
            // matrix/RHS slots, but keeps its law, charge and observable identity.
            // Do not generalize to nonground self-stamps: finite cancellation can erase a row.
            let grounded_junction = matches!(e,Element::SpiceDiode{..}) && p.0 == 0 && n.0 == 0;
            if !matches!(e,Element::MutualInductance{..}) && ((!grounded_junction && p == n) || p.0 >= self.nodes.len() || n.0 >= self.nodes.len()) {
                return Err(SimError::invalid(format!(
                    "invalid terminals on {}",
                    e.id()
                )));
            }
            if let Element::PspiceSwitch {
                cp,
                cn,
                ron,
                roff,
                von,
                voff,
                ..
            } = e
            {
                if cp.0 >= self.nodes.len() || cn.0 >= self.nodes.len() {
                    return Err(SimError::invalid("invalid switch control terminals"));
                }
                crate::pspice_switch::SwitchModel {
                    ron: *ron,
                    roff: *roff,
                    von: *von,
                    voff: *voff,
                }
                .validate()?;
            }
            if let Element::JunctionStorage{early_effect:Some(control),..}=e {
                if control.cp.0>=self.nodes.len() || control.cn.0>=self.nodes.len()
                    || !control.volts.is_finite() || control.volts<=0. || !control.volts.recip().is_finite() {
                    return Err(SimError::invalid("invalid forward Early charge control"));
                }
            }
            match e {
                Element::Ltra {p2,n2,model,history_controls,..}=> {
                    model.validate()?;
                    if let Some(controls)=history_controls {controls.validate()?;}
                    if p2==n2||p2.0>=self.nodes.len()||n2.0>=self.nodes.len() {
                        return Err(SimError::invalid("invalid LTRA second port"));
                    }
                },
                Element::Vbic{p,n,base,substrate,internal_nodes,model,..}=>{
                    model.validate()?;
                    for node in internal_nodes{if self.elements.iter().any(|other|!std::ptr::eq(e,other)&&other.references_node(*node)){return Err(SimError::invalid("VBIC private coordinate referenced by another element"));}}
                    let mut seen=BTreeSet::new();
                    if base.0>=self.nodes.len()||substrate.0>=self.nodes.len()||internal_nodes.len()+4!=model.count(){return Err(SimError::invalid("invalid VBIC complete topology"));}
                    for node in internal_nodes {if node.0==0||node.0>=self.nodes.len()||[*p,*n,*base,*substrate].contains(node)||!seen.insert(node.0){return Err(SimError::invalid("VBIC internal nodes must remain distinct"));}}
                }
                Element::Bsim482{p,n,gate,bulk,internal_nodes,model,..}=>{
                    model.validate()?;
                    let mut seen=BTreeSet::new();
                    if gate.0>=self.nodes.len()||bulk.0>=self.nodes.len()||internal_nodes.len()+4!=model.count(){return Err(SimError::invalid("invalid BSIM4 complete topology"));}
                    for node in internal_nodes {if node.0==0||node.0>=self.nodes.len()||[*p,*n,*gate,*bulk].contains(node)||!seen.insert(node.0){return Err(SimError::invalid("BSIM4 internal nodes must remain distinct"));}}
                }
                Element::Bsim1{p,n,gate,bulk,internal_nodes,model,..}=>{
                    model.validate()?;
                    // Private prime coordinates belong exclusively to this model.
                    for node in internal_nodes {if self.elements.iter().any(|other|!std::ptr::eq(e,other)&&other.references_node(*node)){return Err(SimError::invalid("BSIM1 private coordinate referenced by another element"));}}
                    let mut seen=BTreeSet::new();
                    if gate.0>=self.nodes.len()||bulk.0>=self.nodes.len()||internal_nodes.len()+4!=model.count(){return Err(SimError::invalid("invalid BSIM1 complete topology"));}
                    for node in internal_nodes {if node.0==0||node.0>=self.nodes.len()||[*p,*n,*gate,*bulk].contains(node)||!seen.insert(node.0){return Err(SimError::invalid("BSIM1 internal nodes must remain distinct"));}}
                }
                Element::GummelPoon{p,n,base,substrate,internal_nodes,model,..}=>{
                    model.validate()?;
                    // Private prime coordinates belong exclusively to this model.
                    for node in internal_nodes {if self.elements.iter().any(|other|!std::ptr::eq(e,other)&&other.references_node(*node)){return Err(SimError::invalid("GP private coordinate referenced by another element"));}}
                    let mut seen=BTreeSet::new();
                    if base.0>=self.nodes.len()||substrate.0>=self.nodes.len()||internal_nodes.len()+4!=model.count(){return Err(SimError::invalid("invalid GP complete topology"));}
                    for node in internal_nodes {if node.0==0||node.0>=self.nodes.len()||[*p,*n,*base,*substrate].contains(node)||!seen.insert(node.0){return Err(SimError::invalid("GP internal nodes must remain distinct"));}}
                }
                Element::BehavioralVoltage {cp,cn,expression,..} | Element::BehavioralResistor {cp,cn,expression,..} => {
                    if cp.0>=self.nodes.len() || cn.0>=self.nodes.len() {
                        return Err(SimError::invalid("invalid behavioral control terminals"));
                    }
                    expression.validate()?;
                }
                Element::BsimSoiFdReference {
                    gate, back_gate, ..
                } if gate.0 >= self.nodes.len() || back_gate.0 >= self.nodes.len() => {
                    return Err(SimError::invalid("invalid SOI FD gate/back-gate terminal"));
                }
                Element::Bsim330 {
                    gate, bulk, model, ..
                } => {
                    if gate.0 >= self.nodes.len() || bulk.0 >= self.nodes.len() {
                        return Err(SimError::invalid("invalid BSIM3 gate/bulk terminal"));
                    }
                    model.validate()?;
                }
                Element::Mos1Channel {
                    gate, bulk, model, ..
                } => {
                    if gate.0 >= self.nodes.len() || bulk.0 >= self.nodes.len() {
                        return Err(SimError::invalid("invalid MOS1 gate/bulk terminal"));
                    }
                    model.validate()?;
                }
                Element::Vccs {
                    cp, cn, siemens, ..
                } if cp == cn
                    || cp.0 >= self.nodes.len()
                    || cn.0 >= self.nodes.len()
                    || !siemens.is_finite() =>
                {
                    return Err(SimError::invalid("invalid VCCS control terminals or gain"));
                }
                Element::Vcvs { cp, cn, gain, .. }
                    if cp == cn
                        || cp.0 >= self.nodes.len()
                        || cn.0 >= self.nodes.len()
                        || !gain.is_finite() =>
                {
                    return Err(SimError::invalid("invalid VCVS control terminals or gain"));
                }
                Element::VoltageScaledCccs {cp,cn,voltage_coefficient,factor_offset,..}
                    if cp.0>=self.nodes.len() || cn.0>=self.nodes.len() || !voltage_coefficient.is_finite() || !factor_offset.is_finite() => {
                    return Err(SimError::invalid("invalid voltage-scaled CCCS voltage control"));
                }
                Element::Cccs {
                    control_id, gain, ..
                } | Element::VoltageScaledCccs {
                    control_id, gain, ..
                } if control_id.is_empty() || !gain.is_finite() => {
                    return Err(SimError::invalid("invalid CCCS control ID or gain"));
                }
                Element::Ccvs {
                    control_id, ohms, ..
                } if control_id.is_empty() || !ohms.is_finite() => {
                    return Err(SimError::invalid(
                        "invalid CCVS control ID or transresistance",
                    ));
                }
                Element::Resistor { ohms, .. } if !ohms.is_finite() || *ohms <= 0.0 => {
                    return Err(SimError::invalid("resistance must be finite and positive"));
                }
                Element::Capacitor { farads, .. } if !farads.is_finite() || *farads <= 0.0 => {
                    return Err(SimError::invalid("capacitance must be finite and positive"));
                }
                Element::Inductor { henries, .. } if !henries.is_finite() || *henries <= 0.0 => {
                    return Err(SimError::invalid("inductance must be finite and positive"));
                }
                Element::Voltage { volts, .. } if !volts.is_finite() => {
                    return Err(SimError::invalid("voltage must be finite"));
                }
                Element::Current { amps, .. } if !amps.is_finite() => {
                    return Err(SimError::invalid("current must be finite"));
                }
                Element::DiodeWithCapacitance { farads, .. }
                    if !farads.is_finite() || *farads <= 0. =>
                {
                    return Err(SimError::invalid(
                        "diode parallel capacitance must be finite and positive",
                    ));
                }
                Element::Diode {
                    saturation_amps,
                    thermal_volts,
                    ..
                }
                | Element::DiodeWithCapacitance {
                    saturation_amps,
                    thermal_volts,
                    ..
                } if !saturation_amps.is_finite()
                    || !thermal_volts.is_finite()
                    || *saturation_amps <= 0.
                    || *thermal_volts <= 0. =>
                {
                    return Err(SimError::invalid(
                        "diode parameters must be finite and positive",
                    ));
                }
                Element::SpiceDiode { model, .. } => model.validate()?,
                Element::JunctionStorage { model, .. } =>
                    crate::model::DiodeProfile::JunctionStorage(*model).validate()?,
                _ => {}
            }
        }
        crate::mutual_inductance::validate(self)?;
        Ok(())
    }
}

#[cfg(test)]
mod native_adapter_contracts {
    use super::*;
    use crate::bsim330::{Model,NativeModel};

    #[test]
    fn bsim330_native_accessor_preserves_four_terminal_order_and_kind() {
        let model=Model{polarity:1,tox:3.5e-9,nch:2.4e17,nsub:5e16,vth0:0.15,
            w:1e-6,l:3.5e-7,pd:1.5e-6,ps:1.5e-6,ad:1.5e-12,source_area:1.5e-12};
        let bulk=Element::Bsim330{id:"M".into(),p:NodeId(1),gate:NodeId(2),n:NodeId(3),bulk:NodeId(4),model};
        let fd=Element::BsimSoiFdReference{id:"M".into(),p:NodeId(1),gate:NodeId(2),n:NodeId(3),back_gate:NodeId(4)};
        // D/G/S/B (or FD back gate E) is the adapter's wire order. All indices
        // differ so a source/gate permutation cannot hide behind grounded pins.
        for (element,expect_bulk) in [(bulk,true),(fd,false)] {
            let (ports,kind)=element.native_mos().expect("native element lost its adapter");
            assert_eq!(ports,[NodeId(1),NodeId(2),NodeId(3),NodeId(4)]);
            match kind {
                NativeModel::Bulk(actual)=>{assert!(expect_bulk);assert_eq!(actual.w,model.w);assert_eq!(actual.tox,model.tox);}
                NativeModel::SoiFd=>assert!(!expect_bulk),
            }
        }
        assert!(Element::Resistor{id:"R".into(),p:NodeId(1),n:NodeId(0),ohms:1.}.native_mos().is_none());
    }
}
