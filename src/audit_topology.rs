//! Request-local topology lookup for independent audit reconstruction.
use super::{branch_ids, Circuit, SimError, SimResult};
use std::collections::HashMap;

/// Borrowed MNA branch offsets, built once per reconstruction. Declaration order
/// defines the offsets; lexical order and controlled-source traversal do not.
pub(super) struct BranchLookup<'a> {
    state: &'a [f64],
    indices: HashMap<&'a str, usize>,
}
impl<'a> BranchLookup<'a> {
    pub(super) fn new(circuit: &'a Circuit, state: &'a [f64]) -> SimResult<Self> {
        let base = circuit.nodes.len().checked_sub(1)
            .ok_or_else(|| SimError::invalid("audit requires a ground node"))?;
        let ids = branch_ids(circuit);
        if state.len() != base + ids.len() || state.iter().any(|v| !v.is_finite()) {
            return Err(SimError::invalid("audit requires a finite complete MNA state"));
        }
        let mut indices = HashMap::with_capacity(ids.len());
        for (i, id) in ids.into_iter().enumerate() {
            // Preserve the legacy first-match rule even for an invalid duplicate
            // ID; public audit entry points separately validate the circuit.
            indices.entry(id).or_insert(base + i);
        }
        Ok(Self { state, indices })
    }
    pub(super) fn get(&self, id: &str) -> SimResult<f64> {
        self.indices.get(id).map(|&i| self.state[i])
            .ok_or_else(|| SimError::invalid(format!("audit missing branch {id}")))
    }
}
#[cfg(test)]
mod contracts {
    use super::*;
    #[test]
    fn branch_order_and_control_currents_are_independent_of_lexical_id_order() {
        let circuit=crate::netlist::parse("* Ordered controls\nR1 a 0 100\nVb b 0 0\nVcontrol a 0 0\nL1 c 0 1m\nF1 c 0 Vcontrol 2\nH1 d 0 Vb 3\nE1 e 0 a b 4\n.end\n").unwrap();
        let ids=super::super::branch_ids(&circuit);
        assert_eq!(ids,["VB","VCONTROL","L1","H1","E1"]);
        let base=circuit.nodes.len()-1;let mut state=vec![0.;base+ids.len()];
        for i in 0..ids.len(){state[base+i]=(i+1) as f64/1000.;}
        let lookup=BranchLookup::new(&circuit,&state).unwrap();
        for (i,id) in ids.iter().enumerate(){assert_eq!(lookup.get(id).unwrap(),(i+1) as f64/1000.);}
        assert!(lookup.get("F1").is_err(),"a CCCS has no own MNA branch");
        assert_eq!(super::super::dc_currents(&circuit,&state).unwrap(),[0.,0.001,0.002,0.003,0.004,0.004,0.005]);
        assert!(BranchLookup::new(&circuit,&state[..state.len()-1]).is_err());
        let mut bad=state.clone();bad[0]=f64::NAN;assert!(BranchLookup::new(&circuit,&bad).is_err());
    }
}
