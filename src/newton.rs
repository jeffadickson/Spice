//! Residual/Jacobian assembly and bounded damped Newton operating-point solves.

#[cfg(test)]
mod cancellation_residual_contracts {
    use super::*;
    use crate::{circuit::{Circuit, Element}, ids::NodeId};

    #[test]
    fn linear_residual_retains_small_current_between_opposing_large_terms() {
        // Binary powers and unit voltages make this an exact independent
        // current-balance oracle: 2^54 + 1 - 2^54 - 1 = 0 amperes.
        let gain = 2_f64.powi(54);
        let plan = crate::compile::compile(&Circuit {
            nodes: vec!["0".into(), "out".into(), "a".into(), "b".into()],
            elements: vec![
                Element::Resistor { id:"R".into(), p:NodeId(1), n:NodeId(0), ohms:1. },
                Element::Vccs { id:"G1".into(), p:NodeId(1), n:NodeId(0), cp:NodeId(2), cn:NodeId(0), siemens:gain },
                Element::Vccs { id:"G2".into(), p:NodeId(1), n:NodeId(0), cp:NodeId(3), cn:NodeId(0), siemens:-gain },
                Element::Current { id:"I".into(), p:NodeId(0), n:NodeId(1), amps:1. },
            ],
        }).unwrap();
        let result = linearize(&plan, &[1., 1., 1.]).unwrap();
        assert_eq!(result.residual[0], 0., "Cancellation must not manufacture a one-ampere imbalance");
    }

    #[test]
    fn product_rounding_is_retained_before_rhs_cancellation() {
        let u=2_f64.powi(-27);
        // (1+u)(1-u)-1 = -u^2 exactly; rounding the product first loses it.
        assert_eq!(compensated_product_sum([(1.+u,1.-u)].into_iter(),-1.),-u*u);
        assert_eq!(compensated_product_sum([(2_f64.powi(54),1.),(1.,1.),(-2_f64.powi(54),1.)].into_iter(),0.),1.);
        assert!(!compensated_product_sum([(f64::MAX,2.)].into_iter(),0.).is_finite());
    }

    fn assert_sparse_dense_bits(matrix: &Matrix, values: &[f64], rhs: &[f64]) {
        let sparse=crate::sparse::CscMatrix::from_dense(matrix).unwrap();
        let actual=compensated_sparse_residual(&sparse,values,rhs);
        for row in 0..matrix.n {
            let expected=compensated_product_sum((0..matrix.n)
                .map(|column|(matrix.at(row,column),values[column])),-rhs[row]);
            assert_eq!(actual[row].to_bits(),expected.to_bits(),"row {row}");
        }
    }

    #[test]
    fn sparse_base_preserves_cancellation_signed_zero_and_subnormal_reduction() {
        let mut matrix=Matrix::zeros(4).unwrap();
        matrix.values[0]=2_f64.powi(54);matrix.values[1]=1.;matrix.values[2]=-2_f64.powi(54);
        matrix.values[8]=f64::from_bits(1);matrix.values[11]=f64::MIN_POSITIVE;
        assert_sparse_dense_bits(&matrix,&[1.,1.,1.,f64::MIN_POSITIVE],&[1.,-0.,0.,0.]);
        let empty=Matrix::zeros(4).unwrap();
        assert_sparse_dense_bits(&empty,&[-0.,0.,-1.,1.],&[-0.,0.,f64::from_bits(1),-f64::from_bits(1)]);
        let overflow=crate::sparse::CscMatrix::new(1,vec![0,1],vec![0],vec![f64::MAX]).unwrap();
        assert!(!compensated_sparse_residual(&overflow,&[2.],&[0.])[0].is_finite(),
            "sparsity must not hide an overflowing present coefficient");
    }

    proptest::proptest! {
        // The runner retains the fixed seed and minimized failing inputs in its
        // E: log; do not create regression artifacts beside the source checkout.
        #![proptest_config(proptest::test_runner::Config {
            cases:256, failure_persistence:None, ..Default::default()
        })]
        #[test]
        fn csc_base_matches_dense_term_order(
            coefficients in proptest::collection::vec((-1e12_f64..1e12,proptest::prelude::any::<bool>()),16),
            values in proptest::collection::vec(-1e12_f64..1e12,4),
            rhs in proptest::collection::vec(-1e24_f64..1e24,4),
        ) {
            let matrix=Matrix {n:4,values:coefficients.into_iter().map(|(value,present)|if present{value}else{0.}).collect()};
            assert_sparse_dense_bits(&matrix,&values,&rhs);
        }
    }

    proptest::proptest! {
        #![proptest_config(proptest::test_runner::Config::with_cases(128))]
        #[test]
        fn dyadic_cancellation_retains_the_exact_small_term(exponent in -400_i32..400) {
            let small=2_f64.powi(exponent);let large=2_f64.powi(exponent+54);
            let result=compensated_product_sum([(large,1.),(small,1.),(-large,1.)].into_iter(),0.);
            proptest::prop_assert_eq!(result,small);
        }
    }
}

use crate::{
    compile::CompiledCircuit,
    error::{ErrorCode, SimError, SimResult},
    linalg::{LinearSolver, Matrix},
};

/// Residual F(x) and analytic Jacobian dF/dx at one immutable circuit trial.
#[derive(Debug, Clone)]
pub struct LinearizedSystem {
    pub residual: Vec<f64>,
    pub jacobian: Matrix,
}

fn voltage(values: &[f64], p: crate::ids::NodeId, n: crate::ids::NodeId) -> f64 {
    p.unknown().map(|index| values[index]).unwrap_or(0.)
        - n.unknown().map(|index| values[index]).unwrap_or(0.)
}

fn stamp_vector(values: &mut [f64], p: crate::ids::NodeId, n: crate::ids::NodeId, current: f64) {
    if let Some(index) = p.unknown() {
        values[index] += current;
    }
    if let Some(index) = n.unknown() {
        values[index] -= current;
    }
}

/// Assemble the MNA residual and analytic diode Jacobian at `values`.
pub fn linearize(plan: &CompiledCircuit, values: &[f64]) -> SimResult<LinearizedSystem> {
    linearize_with_rhs(plan, values, &plan.rhs)
}

/// Assemble incremental conductance directly in CSC at a finite bias vector.
/// This omits source/residual work and preserves diode terminal polarity.
/// DC bias convergence remains the caller's responsibility.
pub fn conductance_at_bias_csc(
    plan: &CompiledCircuit,
    values: &[f64],
) -> SimResult<crate::sparse::CscMatrix> {
    conductance_at_bias_csc_selected(plan,values,true)
}
fn conductance_at_bias_csc_selected(plan:&CompiledCircuit,values:&[f64],include_vbic:bool)->SimResult<crate::sparse::CscMatrix>{
    if values.len() != plan.unknown_count() || values.iter().any(|value| !value.is_finite()) {
        return Err(SimError::invalid("invalid incremental bias vector"));
    }
    let mut stamps = crate::sparse::SparseAccumulator::new(plan.unknown_count())?;
    for ((row, column), value) in plan
        .conductance_sparse()
        .pattern()
        .slots()
        .zip(plan.conductance_sparse().values())
    {
        stamps.add(row, column, *value);
    }
    for diode in &plan.diodes {
        let contribution = diode.model.linearize(voltage(values, diode.p, diode.n))?;
        crate::compile::stamp_pair(
            &mut stamps,
            diode.p,
            diode.n,
            contribution.conductance_siemens,
        );
    }
    for source in &plan.scaled_currents {
        let c=crate::voltage_scaled_cccs::linearize_with_offset(source.gain,source.voltage_coefficient,source.factor_offset,
            values[source.control],voltage(values,source.cp,source.cn))?;
        stamp_scaled_current(&mut stamps,source,c);
    }
    for resistance in &plan.resistances {
        let c=crate::behavioral_resistor::linearize(&resistance.expression,
            voltage(values,resistance.p,resistance.n),voltage(values,resistance.cp,resistance.cn))?;
        stamp_four_terminal(&mut stamps,resistance.p,resistance.n,resistance.cp,resistance.cn,c.output_siemens,c.control_siemens);
    }
    for switch in &plan.switches {
        let c = switch.model.linearize(
            voltage(values, switch.p, switch.n),
            voltage(values, switch.cp, switch.cn),
        )?;
        stamp_switch(&mut stamps, switch, c.output_siemens, c.control_siemens);
    }
    for channel in &plan.mos1 {
        let c = channel.model.spice_ac_linearize(
            [channel.p,channel.gate,channel.n,channel.bulk]
                .map(|node|node.unknown().map(|i|values[i]).unwrap_or(0.)))?;
        stamp_mos1(&mut stamps, channel, c.partials_siemens);
    }
    stamp_bsim_bias(plan, values, &mut stamps, false, include_vbic)?;
    stamps.to_csc()
}

/// Local dQ/dx at an immutable bias, including nonlinear junction storage.
/// Distributed line dispersion is separately assembled in AC/native history.
pub fn charge_at_bias_csc(
    plan: &CompiledCircuit,
    values: &[f64],
) -> SimResult<crate::sparse::CscMatrix> {
    charge_at_bias_csc_selected(plan,values,true)
}
fn charge_at_bias_csc_selected(plan:&CompiledCircuit,values:&[f64],include_vbic:bool)->SimResult<crate::sparse::CscMatrix>{
    // AC uses this local charge Jacobian too; its distributed line law is separate.
    plan.require_ac_native_models()?;
    if values.len() != plan.unknown_count() || values.iter().any(|v| !v.is_finite()) {
        return Err(SimError::invalid("invalid charge bias vector"));
    }
    let mut stamps = crate::sparse::SparseAccumulator::new(plan.unknown_count())?;
    for (row, col, value) in plan.charge_sparse().entries() {
        stamps.add(row, col, value);
    }
    for diode in &plan.diodes {
        if let Some(q) = diode.charge(values)?
        {
            crate::compile::stamp_pair(&mut stamps, diode.p, diode.n, q.capacitance_farads);
            if let Some(control)=diode.early_effect {
                stamp_four_terminal(&mut stamps,diode.p,diode.n,control.cp,control.cn,0.,q.control_farads);
            }
        }
    }
    for channel in &plan.mos1 {
        for (terminal, farads) in meyer_branches(channel, values)? {
            crate::compile::stamp_pair(&mut stamps, channel.gate, terminal, farads);
        }
    }
    stamp_bsim_bias(plan, values, &mut stamps, true, include_vbic)?;
    stamps.to_csc()
}

/// Paired fixed-bias incremental matrices. Each VBIC contributes one coherent
/// F/G/Q/C trial at the caller's converged immutable bias, including all private
/// electrical and normalized auxiliary coordinates. Public dense references
/// remain available; internal Newton corrections use the selected CSC provider.
pub(crate) fn bias_matrices_csc(plan:&CompiledCircuit,values:&[f64])->SimResult<(crate::sparse::CscMatrix,crate::sparse::CscMatrix)>{
    plan.require_ac_native_models()?;
    if plan.vbic.is_empty(){return Ok((conductance_at_bias_csc(plan,values)?,charge_at_bias_csc(plan,values)?));}
    let mut g=crate::sparse::SparseAccumulator::new(plan.unknown_count())?;
    let mut c=crate::sparse::SparseAccumulator::new(plan.unknown_count())?;
    for (r,col,v) in conductance_at_bias_csc_selected(plan,values,false)?.entries(){g.add(r,col,v);}
    for (r,col,v) in charge_at_bias_csc_selected(plan,values,false)?.entries(){c.add(r,col,v);}
    for (nodes,model) in &plan.vbic {
        let trial=model.evaluate_dynamic(nodes,values)?;
        for (r,row) in nodes.iter().enumerate(){if let Some(i)=row.unknown(){for (col,node) in nodes.iter().enumerate(){if let Some(j)=node.unknown(){
            g.add(i,j,trial.jacobian[r*nodes.len()+col]);c.add(i,j,trial.capacitance[r*nodes.len()+col]);
        }}}}
    }
    Ok((g.to_csc()?,c.to_csc()?))
}

fn stamp_bsim_bias(
    plan: &CompiledCircuit,
    values: &[f64],
    matrix: &mut impl crate::compile::StampMatrix,
    charge: bool,
    include_vbic:bool,
) -> SimResult<()> {
    for (nodes,model) in plan.vbic.iter().filter(|_|include_vbic) {
        let jacobian=if charge{model.evaluate_dynamic(nodes,values)?.capacitance.clone()}else{model.evaluate(nodes,values)?.jacobian};
        for (r,node) in nodes.iter().enumerate(){if let Some(i)=node.unknown(){for (c,node) in nodes.iter().enumerate(){if let Some(j)=node.unknown(){matrix.add_stamp(i,j,jacobian[r*nodes.len()+c]);}}}}
    }
    for (nodes,model) in &plan.bsim482 {
        if charge{return Err(SimError::new(ErrorCode::Unsupported,"BSIM4 charge Jacobian unavailable"));}
        let trial=model.evaluate(nodes,values)?;
        for (r,node) in nodes.iter().enumerate(){if let Some(i)=node.unknown(){for (c,node) in nodes.iter().enumerate(){if let Some(j)=node.unknown(){matrix.add_stamp(i,j,trial.jacobian[r*nodes.len()+c]);}}}}
    }
    for (nodes,model) in &plan.bsim1 {
        if charge{return Err(SimError::new(ErrorCode::Unsupported,"BSIM1 charge Jacobian unavailable"));}
        let trial=model.evaluate(nodes,values)?;
        for (r,node) in nodes.iter().enumerate(){if let Some(i)=node.unknown(){for (c,node) in nodes.iter().enumerate(){if let Some(j)=node.unknown(){matrix.add_stamp(i,j,trial.jacobian[r*nodes.len()+c]);}}}}
    }
    for (nodes,model) in &plan.gp {
        if charge{return Err(SimError::new(ErrorCode::Unsupported,"Gummel-Poon charge Jacobian unavailable"));}
        let trial=model.evaluate(nodes,values)?;
        for (r,node) in nodes.iter().enumerate(){if let Some(i)=node.unknown(){for (c,node) in nodes.iter().enumerate(){if let Some(j)=node.unknown(){matrix.add_stamp(i,j,trial.jacobian[r*nodes.len()+c]);}}}}
    }
    for &(nodes, model) in &plan.bsim330 {
        let trial = crate::bsim330::linearize(model, crate::bsim330::voltages(nodes, values))?;
        for (row, terminal) in nodes.iter().enumerate() {
            if let Some(i) = terminal.unknown() {
                for (col, terminal) in nodes.iter().enumerate() {
                    if let Some(j) = terminal.unknown() {
                        let value = if charge {
                            trial.charge_derivative.ok_or_else(|| {
                                SimError::new(
                                    ErrorCode::Unsupported,
                                    "native charge derivative unavailable",
                                )
                            })?[row][col]
                        } else {
                            trial.derivative[row][col]
                        };
                        matrix.add_stamp(i, j, value);
                    }
                }
            }
        }
    }
    Ok(())
}

// Output current enters p and leaves n. The AC matrix uses exactly these DC
// partials; negating either differential gain recreates bug883.
fn stamp_switch(
    matrix: &mut impl crate::compile::StampMatrix,
    s: &crate::compile::CompiledSwitch,
    g: f64,
    gm: f64,
) {
    stamp_four_terminal(matrix,s.p,s.n,s.cp,s.cn,g,gm);
}
/// Add, never overwrite: output and control nodes may alias each other.
fn stamp_four_terminal(matrix:&mut impl crate::compile::StampMatrix,
    p:crate::ids::NodeId,n:crate::ids::NodeId,cp:crate::ids::NodeId,cn:crate::ids::NodeId,g:f64,gm:f64) {
    crate::compile::stamp_pair(matrix, p, n, g);
    for (row, sign) in [(p, 1.), (n, -1.)] {
        for (col, polarity) in [(cp, 1.), (cn, -1.)] {
            if let (Some(r), Some(c)) = (row.unknown(), col.unknown()) {
                matrix.add_stamp(r, c, sign * polarity * gm);
            }
        }
    }
}
/// Current-control and voltage-control columns are independent MNA partials;
/// shared output/control nodes accumulate through the same signed stamp surface.
fn stamp_scaled_current(matrix:&mut impl crate::compile::StampMatrix,
    source:&crate::compile::CompiledScaledCurrent,c:crate::voltage_scaled_cccs::ScaledCurrentContribution) {
    stamp_four_terminal(matrix,source.p,source.n,source.cp,source.cn,0.,c.control_siemens);
    if let Some(row)=source.p.unknown(){matrix.add_stamp(row,source.control,c.current_gain);}
    if let Some(row)=source.n.unknown(){matrix.add_stamp(row,source.control,-c.current_gain);}
}
/// Assemble against an explicit independent-source right-hand side.
///
/// Source continuation owns scaling this vector; the circuit topology, device
/// equations and Jacobian convention remain unchanged at every stage.
pub fn linearize_with_rhs(
    plan: &CompiledCircuit,
    values: &[f64],
    rhs: &[f64],
) -> SimResult<LinearizedSystem> {
    linearize_with_rhs_gmin(plan, values, rhs, None, None)
}

/// Adds only explicitly requested DC Gmin shunts; it never changes a nominal solve silently.
// Dot2-style residual reduction (Ogita/Rump/Oishi, SISC 2005). Standard
// mul_add retains each product's rounding remainder; TwoSum retains each
// addition's remainder. Include the RHS in the same reduction rather than
// subtracting it after losing a small KCL term between opposing large terms.
// This improves evaluation of the SAME binary64 equations, not tolerances.
// No exactness claim is made for underflow/overflow; nonfinite results still
// fail the existing residual checks. Do not enable reassociation/fast-math.
fn compensated_add_product(sum: &mut f64, correction: &mut f64, a:f64, b:f64) {
    let product=a*b;
    let product_error=a.mul_add(b,-product);
    let next=*sum+product;
    let back=next-*sum;
    let addition_error=(*sum-(next-back))+(product-back);
    *correction+=product_error+addition_error;
    *sum=next;
}

#[cfg(test)]
fn compensated_product_sum(products: impl Iterator<Item=(f64,f64)>, offset:f64) -> f64 {
    let mut sum=offset;let mut correction=0.;
    for (a,b) in products { compensated_add_product(&mut sum,&mut correction,a,b); }
    sum+correction
}

/// Reduce the immutable base in O(nnz+n), without a fused multiply/add for
/// every structural zero. Canonical CSC visits each row's terms in the same
/// increasing-column order as the dense reference. Inputs have already passed
/// finite-state/RHS validation; omitted entries are known mathematical zeros.
fn compensated_sparse_residual(matrix:&crate::sparse::CscMatrix,values:&[f64],rhs:&[f64]) -> Vec<f64> {
    let mut sums:Vec<_>=rhs.iter().map(|&value|-value).collect();
    let mut corrections=vec![0.;rhs.len()];
    for (row,column,coefficient) in matrix.entries() {
        compensated_add_product(&mut sums[row],&mut corrections[row],coefficient,values[column]);
    }
    sums.into_iter().zip(corrections).map(|(sum,correction)|sum+correction).collect()
}

fn linearize_with_rhs_gmin(
    plan:&CompiledCircuit, values:&[f64], rhs:&[f64], gmin_siemens:Option<f64>,
    charge_history:Option<(&[f64],f64)>,
)->SimResult<LinearizedSystem> {
    let system=assemble_system(plan,values,rhs,gmin_siemens,charge_history,plan.conductance.clone())?;
    Ok(LinearizedSystem{residual:system.residual,jacobian:system.jacobian})
}

/// Shared stamp order for public dense references and internal sparse trials.
struct AssembledSystem<M> { residual:Vec<f64>, jacobian:M }

/// Backtracked trials consume only F. Models still evaluate/validate the same
/// constitutive terms; discard derivative stamps instead of allocating a matrix.
struct ResidualStamps;
impl crate::compile::StampMatrix for ResidualStamps {
    fn add_stamp(&mut self,_row:usize,_column:usize,_value:f64) {}
}

/// Tiny matrices retain the bounded contiguous reference buffer: tree stamps
/// cost more than its few cache lines. Large graphs never allocate n*n here.
enum NewtonJacobian { Tiny(Matrix), Sparse(crate::sparse::SparseAccumulator) }
impl crate::compile::StampMatrix for NewtonJacobian {
    fn add_stamp(&mut self,row:usize,column:usize,value:f64) {
        match self {Self::Tiny(matrix)=>matrix.add(row,column,value),Self::Sparse(matrix)=>matrix.add(row,column,value)}
    }
}
impl NewtonJacobian {
    fn to_csc(&self)->SimResult<crate::sparse::CscMatrix> {
        match self {Self::Tiny(matrix)=>crate::sparse::CscMatrix::from_dense(matrix),Self::Sparse(matrix)=>matrix.to_csc()}
    }
}
fn sparse_base(plan:&CompiledCircuit)->SimResult<NewtonJacobian> {
    if plan.unknown_count()<=32{return Ok(NewtonJacobian::Tiny(plan.conductance.clone()));}
    let mut matrix=crate::sparse::SparseAccumulator::new(plan.unknown_count())?;
    for (row,column,value) in plan.conductance_sparse.entries(){matrix.add(row,column,value);}
    Ok(NewtonJacobian::Sparse(matrix))
}
fn sparse_system(plan:&CompiledCircuit,values:&[f64],rhs:&[f64],gmin:Option<f64>)
    ->SimResult<AssembledSystem<NewtonJacobian>> {
    assemble_system(plan,values,rhs,gmin,None,sparse_base(plan)?)
}

fn assemble_system<M:crate::compile::StampMatrix>(
    plan: &CompiledCircuit,
    values: &[f64],
    rhs: &[f64],
    gmin_siemens: Option<f64>,
    charge_history: Option<(&[f64], f64)>,
    mut jacobian:M,
) -> SimResult<AssembledSystem<M>> {
    require_finite_mna_state(plan, values, "invalid Newton trial vector")?;
    if rhs.len() != values.len() || rhs.iter().any(|value| !value.is_finite()) {
        return Err(SimError::invalid("invalid Newton source right-hand side"));
    }
    let mut residual = compensated_sparse_residual(&plan.conductance_sparse,values,rhs);
    for source in &plan.behaviors {
        let (value,slope)=source.expression.evaluate(voltage(values,source.cp,source.cn))?;
        residual[source.branch]-=value;
        if let Some(column)=source.cp.unknown(){jacobian.add_stamp(source.branch,column,-slope);}
        if let Some(column)=source.cn.unknown(){jacobian.add_stamp(source.branch,column,slope);}
    }
    for diode in &plan.diodes {
        if diode.early_effect.is_some() { diode.charge(values)?; }
        let contribution = diode.model.linearize(voltage(values, diode.p, diode.n))?;
        stamp_vector(&mut residual, diode.p, diode.n, contribution.current_amps);
        crate::compile::stamp_pair(
            &mut jacobian,
            diode.p,
            diode.n,
            contribution.conductance_siemens,
        );
    }
    for source in &plan.scaled_currents {
        let c=crate::voltage_scaled_cccs::linearize_with_offset(source.gain,source.voltage_coefficient,source.factor_offset,
            values[source.control],voltage(values,source.cp,source.cn))?;
        stamp_vector(&mut residual,source.p,source.n,c.current_amps);
        stamp_scaled_current(&mut jacobian,source,c);
    }
    for resistance in &plan.resistances {
        let c=crate::behavioral_resistor::linearize(&resistance.expression,
            voltage(values,resistance.p,resistance.n),voltage(values,resistance.cp,resistance.cn))?;
        stamp_vector(&mut residual,resistance.p,resistance.n,c.current);
        stamp_four_terminal(&mut jacobian,resistance.p,resistance.n,resistance.cp,resistance.cn,c.output_siemens,c.control_siemens);
    }
    for switch in &plan.switches {
        let c = switch.model.linearize(
            voltage(values, switch.p, switch.n),
            voltage(values, switch.cp, switch.cn),
        )?;
        stamp_vector(&mut residual, switch.p, switch.n, c.current);
        stamp_switch(&mut jacobian, switch, c.output_siemens, c.control_siemens);
    }
    for channel in &plan.mos1 {
        let c = mos1_contribution(channel, values)?;
        stamp_vector(&mut residual, channel.p, channel.n, c.current_amps);
        stamp_mos1(&mut jacobian, channel, c.partials_siemens);
        if let Some((previous, step)) = charge_history.filter(|_| channel.model.oxide_farads != 0.)
        {
            let old = meyer_branches(channel, previous)?;
            let columns = [channel.p, channel.gate, channel.n, channel.bulk];
            let trial = channel.model.meyer_linearize(
                columns.map(|node| voltage(values, node, crate::ids::NodeId(0))),
            )?;
            for (branch, (terminal, old_farads)) in old.into_iter().enumerate() {
                let farads = trial.capacitances_farads[branch];
                // The accepted capacitance is fixed history. Differentiate both
                // trial voltage and trial capacitance in the unchanged averaged
                // companion current; activation boundaries otherwise stall Newton.
                let conductance = (0.5 * farads + 0.5 * old_farads) / step;
                let change = voltage(values, channel.gate, terminal)
                    - voltage(previous, channel.gate, terminal);
                stamp_vector(&mut residual, channel.gate, terminal, conductance * change);
                crate::compile::stamp_pair(&mut jacobian, channel.gate, terminal, conductance);
                for (column, derivative) in columns
                    .iter()
                    .zip(trial.partials_farads_per_volt[branch])
                {
                    if let Some(j) = column.unknown() {
                        let slope = meyer_capacitance_slope(change, step, derivative);
                        if !slope.is_finite() {
                            return Err(SimError::invalid("nonfinite Meyer companion slope"));
                        }
                        if let Some(i) = channel.gate.unknown() {
                            jacobian.add_stamp(i, j, slope);
                        }
                        if let Some(i) = terminal.unknown() {
                            jacobian.add_stamp(i, j, -slope);
                        }
                    }
                }
            }
        }
    }
    for &(nodes, model) in &plan.bsim330 {
        let trial = crate::bsim330::linearize(model, crate::bsim330::voltages(nodes, values))?;
        let history = charge_history
            .map(|(previous, h)| {
                model
                    .evaluate(crate::bsim330::voltages(nodes, previous))
                    .and_then(|old| {
                        Ok((
                            old.require_charge()?,
                            trial.output.require_charge()?,
                            trial.charge_derivative.ok_or_else(|| {
                                SimError::new(
                                    ErrorCode::Unsupported,
                                    "native charge derivative unavailable",
                                )
                            })?,
                            h,
                        ))
                    })
            })
            .transpose()?;
        for (row, terminal) in nodes.iter().enumerate() {
            if let Some(i) = terminal.unknown() {
                residual[i] += trial.output.current[row];
                if let Some((old, new, _, h)) = &history {
                    residual[i] += (new[row] - old[row]) / h;
                }
                for (col, terminal) in nodes.iter().enumerate() {
                    if let Some(j) = terminal.unknown() {
                        let dynamic = history
                            .as_ref()
                            .map_or(0.0, |(_, _, derivative, h)| derivative[row][col] / h);
                        jacobian.add_stamp(i, j, trial.derivative[row][col] + dynamic);
                    }
                }
            }
        }
    }
    for (nodes,model) in &plan.vbic {
        if let Some((previous, h)) = charge_history {
            // QC owns the units and normalization of ALL local coordinates.
            // Electrical charge is in C; excess-phase storage is in seconds.
            // Immutable endpoint evaluation makes rejected Newton/LTE trials
            // unable to commit or corrupt the accepted device history.
            let trial = model.evaluate_dynamic(nodes, values)?;
            let old = model.evaluate_dynamic(nodes, previous)?;
            for (r, node) in nodes.iter().enumerate() {
                if let Some(i) = node.unknown() {
                    residual[i] += trial.currents[r] + (trial.charges[r] - old.charges[r]) / h;
                    for (c, node) in nodes.iter().enumerate() {
                        if let Some(j) = node.unknown() {
                            let k = r * nodes.len() + c;
                            jacobian.add_stamp(i, j, trial.jacobian[k] + trial.capacitance[k] / h);
                        }
                    }
                }
            }
            continue;
        }
        let trial=model.evaluate(nodes,values)?;
        for (r,node) in nodes.iter().enumerate(){if let Some(i)=node.unknown(){residual[i]+=trial.currents[r];for (c,node) in nodes.iter().enumerate(){if let Some(j)=node.unknown(){jacobian.add_stamp(i,j,trial.jacobian[r*nodes.len()+c]);}}}}
    }
    for (nodes,model) in &plan.bsim482 {
        if charge_history.is_some(){return Err(SimError::new(ErrorCode::Unsupported,"BSIM4 dynamic history unavailable"));}
        let trial=model.evaluate(nodes,values)?;
        for (r,node) in nodes.iter().enumerate(){if let Some(i)=node.unknown(){residual[i]+=trial.currents[r];for (c,node) in nodes.iter().enumerate(){if let Some(j)=node.unknown(){jacobian.add_stamp(i,j,trial.jacobian[r*nodes.len()+c]);}}}}
    }
    for (nodes,model) in &plan.bsim1 {
        if charge_history.is_some(){return Err(SimError::new(ErrorCode::Unsupported,"BSIM1 dynamic history unavailable"));}
        let trial=model.evaluate(nodes,values)?;
        for (r,node) in nodes.iter().enumerate(){if let Some(i)=node.unknown(){residual[i]+=trial.currents[r];for (c,node) in nodes.iter().enumerate(){if let Some(j)=node.unknown(){jacobian.add_stamp(i,j,trial.jacobian[r*nodes.len()+c]);}}}}
    }
    for (nodes,model) in &plan.gp {
        if charge_history.is_some(){return Err(SimError::new(ErrorCode::Unsupported,"Gummel-Poon dynamic history unavailable"));}
        let trial=model.evaluate(nodes,values)?;
        for (r,node) in nodes.iter().enumerate(){if let Some(i)=node.unknown(){residual[i]+=trial.currents[r];for (c,node) in nodes.iter().enumerate(){if let Some(j)=node.unknown(){jacobian.add_stamp(i,j,trial.jacobian[r*nodes.len()+c]);}}}}
    }
    if let Some(gmin) = gmin_siemens {
        for node in 0..plan.circuit.nodes.len() - 1 {
            if plan.circuit.is_auxiliary(crate::ids::NodeId(node+1)){continue;}
            residual[node] += gmin * values[node];
            jacobian.add_stamp(node, node, gmin);
        }
    }
    if residual.iter().any(|value| !value.is_finite()) {
        return Err(SimError::invalid("nonfinite Newton residual"));
    }
    Ok(AssembledSystem { residual, jacobian })
}

/// Assemble a backward-Euler residual/Jacobian for one nonlinear transient step.
/// `previous` is committed only by the caller after this solve converges; this keeps
/// rejected trials from mutating capacitor/inductor history.
pub fn linearize_backward_euler(
    plan:&CompiledCircuit, values:&[f64], previous:&[f64], step_s:f64, rhs:&[f64],
)->SimResult<LinearizedSystem> {
    let system=assemble_backward_euler(plan,values,previous,step_s,rhs,plan.conductance.clone())?;
    Ok(LinearizedSystem{residual:system.residual,jacobian:system.jacobian})
}

fn assemble_backward_euler<M:crate::compile::StampMatrix>(
    plan: &CompiledCircuit,
    values: &[f64],
    previous: &[f64],
    step_s: f64,
    rhs: &[f64],
    jacobian:M,
) -> SimResult<AssembledSystem<M>> {
    plan.require_transient_models()?;
    if previous.len() != plan.unknown_count()
        || rhs.len() != plan.unknown_count()
        || previous.iter().any(|value| !value.is_finite())
        || rhs.iter().any(|value| !value.is_finite())
        || !step_s.is_finite()
        || step_s <= 0.
    {
        return Err(SimError::invalid("invalid nonlinear transient step inputs"));
    }
    // Accepted charge history must be representable independently of the
    // chosen step size. Scaling an overflowing Q by a large h must not hide it.
    for diode in &plan.diodes {
        if let Some(farads) = diode.model.capacitance() {
            crate::charge::constant_capacitance(farads, voltage(previous, diode.p, diode.n))?;
        }
    }
    // Assemble the requested excitation directly. Cancelling the nominal RHS
    // afterwards can overflow even when the requested residual is finite.
    let mut system = assemble_system(plan, values, rhs, None, Some((previous, step_s)),jacobian)?;
    for diode in &plan.diodes {
        if let Some(q) = diode.charge(values)?
        {
            let old = diode.charge(previous)?
                .ok_or_else(|| SimError::invalid("inconsistent diode charge profile"))?;
            let displacement = (q.charge_coulombs - old.charge_coulombs) / step_s;
            stamp_vector(&mut system.residual, diode.p, diode.n, displacement);
            crate::compile::stamp_pair(
                &mut system.jacobian,
                diode.p,
                diode.n,
                q.capacitance_farads / step_s,
            );
            if let Some(control)=diode.early_effect {
                stamp_four_terminal(&mut system.jacobian,diode.p,diode.n,control.cp,control.cn,0.,q.control_farads/step_s);
            }
        }
    }
    // CSC retains each row's increasing-column summation order while avoiding
    // dense scans/divisions for absent storage terms. The public Jacobian is
    // dense in the public reference; internal Newton retains sparse stamps.
    for (row,column,charge) in plan.charge_sparse.entries() {
            let coefficient = charge / step_s;
            if coefficient == 0. {
                continue;
            }
            system.jacobian.add_stamp(row, column, coefficient);
            let difference = values[column] - previous[column];
            // If subtraction overflows, separately scaled finite terms may
            // still represent a finite displacement current.
            let displacement = if difference.is_finite() {
                coefficient * difference
            } else {
                coefficient * values[column] - coefficient * previous[column]
            };
            system.residual[row] += displacement;
    }
    if system.residual.iter().any(|value| !value.is_finite()) {
        return Err(SimError::invalid("nonfinite nonlinear transient residual"));
    }
    Ok(system)
}

/// Infinity norm used for scale-independent Newton convergence and line search.
pub fn norm_inf(values: &[f64]) -> SimResult<f64> {
    // f64::max deliberately returns its other operand for NaN. Reject every
    // nonfinite component before reducing, or NaN could masquerade as zero.
    if values.iter().any(|value| !value.is_finite()) {
        return Err(SimError::invalid("nonfinite Newton norm"));
    }
    let norm = values
        .iter()
        .fold(0_f64, |worst, value| worst.max(value.abs()));
    if !norm.is_finite() {
        return Err(SimError::invalid("nonfinite Newton norm"));
    }
    Ok(norm)
}

/// Provider success is insufficient: every MNA correction must match the plan
/// and remain finite before any diode terminal indexing or history trial.
fn validate_correction(plan: &CompiledCircuit, correction: &[f64]) -> SimResult<()> {
    if correction.len() != plan.unknown_count() || correction.iter().any(|value| !value.is_finite())
    {
        return Err(SimError::new(
            ErrorCode::NumericalFailure,
            "Newton linear solve returned invalid update",
        ));
    }
    Ok(())
}

/// Private accounting adapter for the real correction path used by Newton.
/// The counter belongs to one invocation, including failed continuation stages.
pub(crate) struct CorrectionCounter<'a> {
    pub(crate) inner: &'a dyn LinearSolver,
    pub(crate) calls: std::sync::atomic::AtomicUsize,
}
impl LinearSolver for CorrectionCounter<'_> {
    fn capabilities(&self)->crate::linalg::BackendCapabilities {
        let mut caps=self.inner.capabilities();
        caps.prepared_real=false;
        caps
    }
    fn prepare_csc(&self,_:&crate::sparse::CscMatrix)->SimResult<Option<crate::linalg::PreparedSparseReal>> {
        // Request direct uncached CSC so every actual provider call is counted.
        Ok(None)
    }
    fn solve_csc(&self,matrix:&crate::sparse::CscMatrix,rhs:&[f64])->SimResult<Vec<f64>> {
        let result=self.inner.solve_csc(matrix,rhs);
        if !matches!(&result,Err(error) if error.code==ErrorCode::Unsupported) {
            self.calls.fetch_add(1,std::sync::atomic::Ordering::Relaxed);
        }
        result
    }
    fn name(&self) -> &'static str {
        self.inner.name()
    }
    fn solve(&self, matrix: &Matrix, rhs: &[f64]) -> SimResult<Vec<f64>> {
        self.calls
            .fetch_add(1, std::sync::atomic::Ordering::Relaxed);
        self.inner.solve(matrix, rhs)
    }
}

/// Dimension-aware norms: MNA node rows are current equations; branch rows are voltage equations.
/// Overflow in a finite tolerance calculation must never become a zero ratio.
fn scaled_component(value: f64, reference: f64, absolute: f64, relative: f64) -> SimResult<f64> {
    let scale = absolute + relative * reference.abs().max(absolute);
    let ratio = value.abs() / scale;
    if !value.is_finite()
        || !reference.is_finite()
        || !scale.is_finite()
        || scale <= 0.
        || !ratio.is_finite()
    {
        return Err(SimError::invalid(
            "nonfinite Newton tolerance scale or ratio",
        ));
    }
    Ok(ratio)
}

fn scaled_residual_norm(
    plan: &CompiledCircuit,
    residual: &[f64],
    rhs: &[f64],
    options: NewtonOptions,
) -> SimResult<f64> {
    if residual.len() != rhs.len() || residual.len() != plan.unknown_count() {
        return Err(SimError::invalid("invalid scaled residual"));
    }
    let node_rows = plan.circuit.nodes.len() - 1;
    let mut worst = 0_f64;
    for (index, value) in residual.iter().enumerate() {
        let absolute = if index < node_rows {
            options.current_absolute_tolerance
        } else {
            options.voltage_absolute_tolerance
        };
        worst = worst.max(scaled_component(
            *value,
            rhs[index],
            absolute,
            options.relative_tolerance,
        )?);
    }
    if worst.is_finite() {
        Ok(worst)
    } else {
        Err(SimError::invalid("nonfinite scaled residual"))
    }
}

/// Physical merit is needed only to establish linear voltage-constraint
/// feasibility. Once feasible, keep the established strict residual descent;
/// a common limited Newton scale preserves those linear constraints.
fn voltage_constraints_infeasible(
    plan: &CompiledCircuit,
    residual: &[f64],
    rhs: &[f64],
    options: NewtonOptions,
) -> SimResult<bool> {
    if residual.len() != plan.unknown_count() || rhs.len() != residual.len() {
        return Err(SimError::invalid(
            "invalid voltage-constraint residual dimensions",
        ));
    }
    for row in plan.circuit.nodes.len() - 1..residual.len() {
        // A behavioral branch is a nonlinear constitutive row, not one of
        // the linear voltage constraints whose feasibility this phase tracks.
        if plan.behaviors.iter().any(|source|source.branch==row){continue;}
        if scaled_component(
            residual[row],
            rhs[row],
            options.voltage_absolute_tolerance,
            options.relative_tolerance,
        )? > 1.
        {
            return Ok(true);
        }
    }
    Ok(false)
}
/// Freeze physical row magnitudes for one line search. The Jacobian times the
/// larger current-state/correction magnitude estimates each row's SI magnitude without
/// cancelling opposing terms. These weights guide progress only: acceptance
/// still requires the unchanged dimensional residual and update tolerances.
#[cfg(test)]
fn line_search_references(
    plan: &CompiledCircuit,
    jacobian: &Matrix,
    rhs: &[f64],
    values: &[f64],
    delta: &[f64],
    options: NewtonOptions,
) -> SimResult<Vec<f64>> {
    jacobian.validate(rhs)?;
    if values.len() != plan.unknown_count()
        || delta.len() != values.len()
        || rhs.len() != values.len()
        || values.iter().chain(delta).any(|value| !value.is_finite())
    {
        return Err(SimError::invalid("invalid Newton line-search dimensions"));
    }
    let nodes = plan.circuit.nodes.len() - 1;
    (0..values.len())
        .map(|row| {
            let magnitude = (0..values.len())
                .map(|column| {
                    jacobian.at(row, column).abs() * values[column].abs().max(delta[column].abs())
                })
                .sum::<f64>();
            let absolute = if row < nodes {
                options.current_absolute_tolerance
            } else {
                options.voltage_absolute_tolerance
            };
            let scale = magnitude.max(rhs[row].abs()).max(absolute);
            if !magnitude.is_finite() || !scale.is_finite() || scale <= 0. {
                return Err(SimError::invalid("nonfinite Newton line-search scale"));
            }
            Ok(scale)
        })
        .collect()
}

/// Use the same frozen weights for the current state and every backtracked trial.
fn line_search_norm(residual: &[f64], references: &[f64]) -> SimResult<f64> {
    if residual.len() != references.len() {
        return Err(SimError::invalid(
            "invalid Newton line-search residual dimensions",
        ));
    }
    let mut worst = 0_f64;
    for (value, scale) in residual.iter().zip(references) {
        let ratio = value.abs() / scale;
        if !value.is_finite() || !scale.is_finite() || *scale <= 0. || !ratio.is_finite() {
            return Err(SimError::invalid("nonfinite Newton line-search merit"));
        }
        worst = worst.max(ratio);
    }
    Ok(worst)
}

/// Measure only the deficit outside the unchanged physical convergence band.
/// Otherwise an already acceptable almost-off current equation can obstruct
/// reducing an unfinished voltage constraint by demanding sub-tolerance KCL.
/// This merit guides recovery only; final residual/update tests remain strict.
fn line_search_deficit_norm(plan:&CompiledCircuit,residual:&[f64],rhs:&[f64],
    references:&[f64],options:NewtonOptions)->SimResult<f64> {
    if residual.len()!=plan.unknown_count() || rhs.len()!=residual.len() {
        return Err(SimError::invalid("invalid feasibility merit dimensions"));
    }
    let nodes=plan.circuit.nodes.len()-1;
    let mut deficits=Vec::with_capacity(residual.len());
    for (row,(&value,&source)) in residual.iter().zip(rhs).enumerate() {
        let absolute=if row<nodes{options.current_absolute_tolerance}else{options.voltage_absolute_tolerance};
        scaled_component(value,source,absolute,options.relative_tolerance)?;
        let threshold=absolute+options.relative_tolerance*source.abs().max(absolute);
        deficits.push((value.abs()-threshold).max(0.));
    }
    let merit=line_search_norm(&deficits,references)?;
    tracing::trace!(merit,raw_merit=?line_search_norm(residual,references),"newton_feasibility_merit");
    Ok(merit)
}

fn recovery_merit(plan:&CompiledCircuit,residual:&[f64],rhs:&[f64],references:&[f64],options:NewtonOptions)->SimResult<f64> {
    match options.recovery_profile {
        RecoveryProfile::Conservative=>line_search_norm(residual,references),
        RecoveryProfile::PnCriticalToleranceBand=>line_search_deficit_norm(plan,residual,rhs,references,options),
    }
}
fn scaled_update_norm(
    plan: &CompiledCircuit,
    update: &[f64],
    values: &[f64],
    options: NewtonOptions,
) -> SimResult<f64> {
    if update.len() != values.len() || update.len() != plan.unknown_count() {
        return Err(SimError::invalid("invalid scaled update"));
    }
    let node_values = plan.circuit.nodes.len() - 1;
    let mut worst = 0_f64;
    for (index, value) in update.iter().enumerate() {
        let absolute = if index < node_values {
            options.voltage_absolute_tolerance
        } else {
            options.current_absolute_tolerance
        };
        worst = worst.max(scaled_component(
            *value,
            values[index],
            absolute,
            options.relative_tolerance,
        )?);
    }
    if worst.is_finite() {
        Ok(worst)
    } else {
        Err(SimError::invalid("nonfinite scaled update"))
    }
}

/// Bounded Newton policy for the reference diode operating-point solver.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq, serde::Serialize, serde::Deserialize)]
#[serde(rename_all="snake_case")]
pub enum RecoveryProfile {
    /// Preserve the established MOS/line bias trajectory and raw recovery merit.
    #[default]
    Conservative,
    /// Critical PN startup steps with a tolerance-band voltage-feasibility merit.
    PnCriticalToleranceBand,
}
impl RecoveryProfile {
    fn is_conservative(&self)->bool{*self==Self::Conservative}
}

/// Explicit convergence budgets and recovery policy; final physical tests are
/// independent of the selected recovery profile.
#[derive(Debug, Clone, Copy, serde::Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct NewtonOptions {
    pub max_iterations: usize,
    /// Retained and validated for legacy wire compatibility. Convergence uses
    /// the explicit voltage/current tolerances below, not this unitless field.
    pub absolute_tolerance: f64,
    pub relative_tolerance: f64,
    #[serde(default = "default_voltage_tolerance")]
    pub voltage_absolute_tolerance: f64,
    #[serde(default = "default_current_tolerance")]
    pub current_absolute_tolerance: f64,
    /// Optional bounded source-stepping policy for difficult DC operating points.
    #[serde(default)]
    pub continuation: Option<ContinuationOptions>,
    /// Optional explicit DC shunt conductance from each non-reference node to ground.
    #[serde(default)]
    pub gmin_siemens: Option<f64>,
    /// Optional staged Gmin warm-start policy; the final stage is always unregularized.
    #[serde(default)]
    pub gmin_continuation: Option<GminContinuationOptions>,
    /// Omitted legacy requests retain the conservative recovery trajectory.
    #[serde(default,skip_serializing_if="RecoveryProfile::is_conservative")]
    pub recovery_profile: RecoveryProfile,
}

impl Default for NewtonOptions {
    fn default() -> Self {
        Self {
            max_iterations: 50,
            absolute_tolerance: 1e-12,
            relative_tolerance: 1e-9,
            voltage_absolute_tolerance: 1e-9,
            current_absolute_tolerance: 1e-12,
            continuation: None,
            gmin_siemens: None,
            gmin_continuation: None,
            recovery_profile: RecoveryProfile::Conservative,
        }
    }
}

impl NewtonOptions {
    pub fn validate(self) -> SimResult<()> {
        if self.max_iterations == 0
            || self.max_iterations > 500
            || !self.absolute_tolerance.is_finite()
            || !self.relative_tolerance.is_finite()
            || self.absolute_tolerance <= 0.
            || self.relative_tolerance <= 0.
            || !self.voltage_absolute_tolerance.is_finite()
            || self.voltage_absolute_tolerance <= 0.
            || !self.current_absolute_tolerance.is_finite()
            || self.current_absolute_tolerance <= 0.
        {
            return Err(SimError::invalid("invalid Newton options"));
        }
        if self
            .gmin_siemens
            .is_some_and(|value| !value.is_finite() || value <= 0. || value > 1.)
        {
            return Err(SimError::invalid("invalid gmin_siemens"));
        }
        if self.gmin_siemens.is_some() && self.gmin_continuation.is_some() {
            return Err(SimError::invalid(
                "gmin_siemens and gmin_continuation are exclusive",
            ));
        }
        if self.continuation.is_some() && self.gmin_continuation.is_some() {
            return Err(SimError::invalid(
                "source continuation and gmin_continuation are exclusive",
            ));
        }
        if let Some(continuation) = self.gmin_continuation {
            continuation.validate()?;
        }
        if let Some(continuation) = self.continuation {
            continuation.validate()?;
        }
        Ok(())
    }
}
fn default_voltage_tolerance() -> f64 {
    1e-9
}
fn default_current_tolerance() -> f64 {
    1e-12
}

/// Bounded source-stepping policy. Each accepted stage becomes the next Newton initial state.
#[derive(Debug, Clone, Copy, serde::Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct ContinuationOptions {
    /// Initial fraction of the full independent-source right-hand side.
    pub initial_step: f64,
    /// Smallest permitted source-fraction increment after failed stages.
    pub minimum_step: f64,
    /// Maximum accepted and rejected source-stage attempts combined.
    pub max_stages: usize,
}

impl Default for ContinuationOptions {
    fn default() -> Self {
        Self {
            initial_step: 0.125,
            minimum_step: 1e-4,
            max_stages: 64,
        }
    }
}

impl ContinuationOptions {
    pub fn validate(self) -> SimResult<()> {
        if !self.initial_step.is_finite()
            || !self.minimum_step.is_finite()
            || self.initial_step <= 0.
            || self.initial_step > 1.
            || self.minimum_step <= 0.
            || self.minimum_step > self.initial_step
            || self.max_stages == 0
            || self.max_stages > 1024
        {
            return Err(SimError::invalid("invalid continuation options"));
        }
        Ok(())
    }
}

/// Bounded DC Gmin stepping. Accepted regularized stages warm-start one final,
/// physically unregularized Newton solve; they are never returned as the result.
#[derive(Debug, Clone, Copy, serde::Serialize, serde::Deserialize)]
#[serde(deny_unknown_fields)]
pub struct GminContinuationOptions {
    pub initial_siemens: f64,
    pub minimum_siemens: f64,
    pub reduction_factor: f64,
    pub max_stages: usize,
}
impl Default for GminContinuationOptions {
    fn default() -> Self {
        Self {
            initial_siemens: 1e-3,
            minimum_siemens: 1e-12,
            reduction_factor: 0.1,
            max_stages: 16,
        }
    }
}
impl GminContinuationOptions {
    pub fn validate(self) -> SimResult<()> {
        if !self.initial_siemens.is_finite()
            || !self.minimum_siemens.is_finite()
            || !self.reduction_factor.is_finite()
            || self.initial_siemens <= 0.
            || self.minimum_siemens <= 0.
            || self.minimum_siemens > self.initial_siemens
            || self.reduction_factor <= 0.
            || self.reduction_factor >= 1.
            || self.max_stages == 0
            || self.max_stages > 128
        {
            return Err(SimError::invalid("invalid Gmin continuation options"));
        }
        Ok(())
    }
}

/// Deterministic convergence evidence for an accepted operating point.
/// Iteration/damping fields describe the final stage; linear_solves counts all
/// real correction calls, including rejected recovery stages and final Gmin removal.
#[derive(Debug, Clone, serde::Serialize)]
pub struct NewtonReport {
    pub iterations: usize,
    pub residual_inf: f64,
    pub update_inf: f64,
    pub damped_steps: usize,
    pub linear_solves: usize,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub gmin_siemens: Option<f64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub continuation: Option<ContinuationReport>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub gmin_continuation: Option<GminContinuationReport>,
}

/// One accepted source-stepping stage retained as reproducible convergence evidence.
#[derive(Debug, Clone, serde::Serialize)]
pub struct ContinuationStage {
    pub source_scale: f64,
    pub iterations: usize,
    pub residual_inf: f64,
    pub update_inf: f64,
    pub damped_steps: usize,
}

/// Aggregate source-stepping evidence; rejected attempts are counted but not presented as solves.
#[derive(Debug, Clone, serde::Serialize)]
pub struct ContinuationReport {
    pub accepted_stages: usize,
    pub rejected_stages: usize,
    pub stages: Vec<ContinuationStage>,
}
#[derive(Debug, Clone, serde::Serialize)]
pub struct GminContinuationStage {
    pub gmin_siemens: f64,
    pub iterations: usize,
    pub residual_inf: f64,
}
#[derive(Debug, Clone, serde::Serialize)]
pub struct GminContinuationReport {
    pub stages: Vec<GminContinuationStage>,
    pub final_unregularized: bool,
}

#[cfg(test)]
fn limited_candidate(
    plan:&CompiledCircuit,current:&[f64],delta:&[f64],alpha:f64,establishing_voltage_constraints:bool,
) -> (Vec<f64>,bool) {
    limited_candidate_with_profile(plan,current,delta,alpha,establishing_voltage_constraints,RecoveryProfile::Conservative)
}

fn limited_candidate_with_profile(
    plan: &CompiledCircuit,
    current: &[f64],
    delta: &[f64],
    alpha: f64,
    establishing_voltage_constraints: bool,
    profile: RecoveryProfile,
) -> (Vec<f64>, bool) {
    let mut limit = 1_f64;
    let mut limiting_device="";
    let mut limiting_bias=0.;let mut limiting_change=0.;
    for diode in &plan.diodes {
        let previous_limit=limit;
        let old = voltage(current, diode.p, diode.n);
        let change = voltage(delta, diode.p, diode.n);
        if change<0. {
            if let Some(headroom)=diode.model.avalanche_reverse_headroom(old) {
                if -change>headroom{limit=limit.min(headroom/-change);}
            }
        }
        // Forward growth needs thermal-voltage scaling to bound the exponential.
        // While establishing independent voltage constraints, reverse bias has
        // no exponential growth: use the classic SPICE reverse
        // floor (-old-1 V from a positive bias, otherwise 2*old-1 V). Applying
        // the forward 2-Vt ceiling in both directions can exhaust the default
        // iteration budget on an ordinary five-volt reverse-biased junction.
        // Once voltage constraints are feasible, retain the conservative thermal
        // limiter: a larger step can change the basin of a bistable MOS circuit
        // during Gmin reduction. The full MNA vector shares one scale throughout.
        let vt=diode.model.thermal_volts();
        let mut maximum_change = (2. * vt).min(0.5);
        if profile==RecoveryProfile::PnCriticalToleranceBand && establishing_voltage_constraints && change>maximum_change {
            if let Some(critical)=diode.model.forward_critical_volts() {
                if old+change<=critical {
                    // Do not globally stall a linear source constraint merely
                    // because an almost-off junction moves by more than 2 VT.
                    maximum_change=change;
                } else {
                    // RSpice's logarithmic PN increment, applied as one common
                    // MNA direction scale (not independent per-device clipping).
                    // Avoid overflowing a finite change/VT ratio first.
                    let ratio=change/vt;
                    let logarithm=if ratio.is_finite(){ratio.ln_1p()}
                        else{change.ln()-vt.ln()};
                    let predicted=old+change;
                    let allowed=if old<=0. && predicted.is_finite() {
                        // The classical reverse-to-forward startup branch
                        // limits the new junction voltage, not its distance
                        // from a potentially far-reverse accepted state.
                        vt*(predicted.ln()-vt.ln())-old
                    }else{vt*logarithm};
                    if allowed.is_finite() && allowed>0. {
                        maximum_change=allowed.min(change);
                    }
                }
            }
        }
        if change > maximum_change || (!establishing_voltage_constraints && -change > maximum_change) {
            limit = limit.min(maximum_change / change.abs());
        } else if change < 0. {
            let reverse_headroom = if old > 0. { 2. * old + 1. } else { 1. - old };
            if -change > reverse_headroom {
                limit = limit.min(reverse_headroom / -change);
            }
        }
        if change > 0. {
            let ceiling = (700. * diode.model.thermal_volts()).min(f64::MAX);
            limit = limit.min(((ceiling - old).max(0.) / change).min(1.));
        }
        if limit<previous_limit {limiting_device=&diode.id;limiting_bias=old;limiting_change=change;}
    }
    // Backtracking scales the already-limited direction. min(alpha, limit)
    // repeats an identical candidate until alpha becomes smaller than limit.
    let scale = alpha * limit;
    tracing::trace!(limit,alpha,scale,establishing_voltage_constraints,?profile,limiting_device,limiting_bias,limiting_change,"newton_direction_limit");
    (
        current
            .iter()
            .zip(delta)
            .map(|(x, d)| x + scale * d)
            .collect(),
        scale < 1.,
    )
}

// Near MOS cutoff the current-row scale can still be the absolute tolerance
// while a trial activates a new channel. Permit a smaller bounded trial before
// declaring failure; this changes model evaluations, never acceptance tolerances
// or the maximum number of Newton corrections/provider calls.
const MAX_BACKTRACK_TRIALS: usize = 24;

/// Solve F(x)=0 using analytic diode Jacobians, bounded damping and a supplied
/// independently replaceable linear solver.
pub fn solve(
    plan: &CompiledCircuit,
    solver: &dyn LinearSolver,
    options: NewtonOptions,
) -> SimResult<(Vec<f64>, NewtonReport)> {
    if plan.behaviors.is_empty() {
        return solve_from(plan, solver, options, vec![0.; plan.unknown_count()]);
    }
    options.validate()?;
    // The base MNA system temporarily sets each behavioral output to zero.
    // This is a seed only: it establishes actual independent-source voltages
    // before domain-sensitive model evaluation. The final solve/audit always
    // uses the unmodified nonlinear equations; count this provider call too.
    let (initial,_)=crate::dc::solve_compiled_verified(plan,solver)?;
    let (values,mut report)=solve_from(plan,solver,options,initial)?;
    report.linear_solves+=1;
    Ok((values,report))
}

/// Solve from an explicit finite MNA state. This is useful for continuation and
/// transient work, while the public operating-point path deliberately starts at zero.
pub fn solve_from(
    plan: &CompiledCircuit,
    solver: &dyn LinearSolver,
    options: NewtonOptions,
    initial: Vec<f64>,
) -> SimResult<(Vec<f64>, NewtonReport)> {
    options.validate()?;
    require_finite_mna_state(plan, &initial, "invalid Newton initial state")?;
    let counted = CorrectionCounter {
        inner: solver,
        calls: std::sync::atomic::AtomicUsize::new(0),
    };
    let (values, mut report) = if let Some(continuation) = options.continuation {
        continuation.validate()?;
        solve_with_source_continuation(plan, &counted, options, continuation, initial)
    } else if let Some(continuation) = options.gmin_continuation {
        solve_with_gmin_continuation(plan, &counted, options, continuation, initial)
    } else {
        solve_from_rhs(plan, &counted, options, initial, &plan.rhs)
    }?;
    report.linear_solves = counted.calls.load(std::sync::atomic::Ordering::Relaxed);
    tracing::debug!(
        final_iterations = report.iterations,
        linear_solves_total = report.linear_solves,
        "newton_completed"
    );
    Ok((values, report))
}

/// Solves one fixed independent-source excitation with explicit residual/update evidence.
fn solve_from_rhs(
    plan: &CompiledCircuit,
    solver: &dyn LinearSolver,
    options: NewtonOptions,
    initial: Vec<f64>,
    rhs: &[f64],
) -> SimResult<(Vec<f64>, NewtonReport)> {
    let mut values = initial;
    let mut damped_steps = 0;
    let mut last_update = f64::INFINITY;
    for iteration in 0..=options.max_iterations {
        let system = sparse_system(plan, &values, rhs, options.gmin_siemens)?;
        let residual = norm_inf(&system.residual)?;
        tracing::trace!(iteration, residual_inf = residual, "newton_iteration");
        let scaled_residual = scaled_residual_norm(plan, &system.residual, rhs, options)?;
        if scaled_residual <= 1. && (iteration == 0 || last_update <= 1.) {
            return Ok((
                values,
                NewtonReport {
                    iterations: iteration,
                    residual_inf: residual,
                    update_inf: if iteration == 0 { 0. } else { last_update },
                    damped_steps,
                    linear_solves: iteration,
                    gmin_siemens: options.gmin_siemens,
                    continuation: None,
                    gmin_continuation: None,
                },
            ));
        }
        // Check the last permitted correction before declaring exhaustion,
        // without spending an additional provider call.
        if iteration == options.max_iterations {
            break;
        }
        let correction_rhs: Vec<f64> = system.residual.iter().map(|value| -value).collect();
        let jacobian=system.jacobian.to_csc()?;
        let delta = solve_newton_csc(solver,&jacobian, &correction_rhs)?;
        validate_correction(plan, &delta)?;
        let references = if voltage_constraints_infeasible(plan, &system.residual, rhs, options)? {
            Some(sparse_line_search_references(
                plan,
                &jacobian,
                rhs,
                &values,
                &delta,
                options,
            )?)
        } else {
            None
        };
        let merit = if let Some(ref weights) = references {
            recovery_merit(plan,&system.residual,rhs,weights,options)?
        } else {
            scaled_residual
        };
        let mut accepted = None;
        for attempt in 0..MAX_BACKTRACK_TRIALS {
            let (candidate, damped) = limited_candidate_with_profile(plan, &values, &delta, 2f64.powi(-(attempt as i32)), references.is_some(),options.recovery_profile);
            let candidate_system = match
                assemble_system(plan, &candidate, rhs, options.gmin_siemens, None, ResidualStamps)
            {
                Ok(system) => system,
                Err(error) => {
                // A trial can overflow even with finite provider components.
                // Smaller steps may remain inside the already-validated model.
                tracing::trace!(iteration, attempt, reason = %error, "newton_trial_rejected");
                continue;
                }
            };
            let candidate_residual =
                scaled_residual_norm(plan, &candidate_system.residual, rhs, options)?;
            let candidate_merit = if let Some(ref weights) = references {
                recovery_merit(plan,&candidate_system.residual,rhs,weights,options)?
            } else {
                candidate_residual
            };
            if candidate_merit < merit || candidate_residual <= 1. {
                let update = candidate
                    .iter()
                    .zip(&values)
                    .map(|(candidate, previous)| candidate - previous)
                    .collect::<Vec<_>>();
                accepted = Some((
                    candidate,
                    damped || attempt > 0,
                    scaled_update_norm(plan, &update, &values, options)?,
                ));
                break;
            }
        }
        let Some((candidate, damped, update)) = accepted else {
            return Err(SimError::new(
                ErrorCode::NumericalFailure,
                "Newton line search failed to reduce residual",
            ));
        };
        if damped {
            damped_steps += 1;
        }
        last_update = update;
        values = candidate;
    }
    Err(SimError::new(
        ErrorCode::NumericalFailure,
        "Newton iteration limit exceeded",
    ))
}

fn solve_with_gmin_continuation(
    plan: &CompiledCircuit,
    solver: &dyn LinearSolver,
    options: NewtonOptions,
    continuation: GminContinuationOptions,
    initial: Vec<f64>,
) -> SimResult<(Vec<f64>, NewtonReport)> {
    let mut values = initial;
    let mut gmin = continuation.initial_siemens;
    let mut stages = Vec::new();
    for _ in 0..continuation.max_stages {
        let mut stage_options = options;
        stage_options.gmin_continuation = None;
        stage_options.gmin_siemens = Some(gmin);
        let (candidate, report) = solve_from_rhs(plan, solver, stage_options, values, &plan.rhs)?;
        tracing::debug!(
            gmin_siemens = gmin,
            iterations = report.iterations,
            "gmin_stage_accepted"
        );
        stages.push(GminContinuationStage {
            gmin_siemens: gmin,
            iterations: report.iterations,
            residual_inf: report.residual_inf,
        });
        values = candidate;
        if gmin <= continuation.minimum_siemens {
            break;
        }
        let next_gmin = (gmin * continuation.reduction_factor).max(continuation.minimum_siemens);
        if next_gmin >= gmin {
            return Err(SimError::new(
                ErrorCode::NumericalFailure,
                "Gmin continuation cannot make representable conductance progress",
            ));
        }
        gmin = next_gmin;
    }
    if stages
        .last()
        .is_some_and(|stage| stage.gmin_siemens > continuation.minimum_siemens)
    {
        return Err(SimError::new(
            ErrorCode::NumericalFailure,
            "Gmin continuation stage budget exhausted",
        ));
    }
    let mut final_options = options;
    final_options.gmin_continuation = None;
    final_options.gmin_siemens = None;
    tracing::debug!("gmin_physical_final_solve");
    let (values, mut report) = solve_from_rhs(plan, solver, final_options, values, &plan.rhs)?;
    report.gmin_continuation = Some(GminContinuationReport {
        stages,
        final_unregularized: true,
    });
    Ok((values, report))
}

/// Solves one explicitly supplied DC excitation without enabling continuation.
/// Configured transient initialization uses this to honor source values at t=0.
pub fn solve_with_rhs(
    plan: &CompiledCircuit,
    solver: &dyn LinearSolver,
    options: NewtonOptions,
    initial: Vec<f64>,
    rhs: &[f64],
) -> SimResult<(Vec<f64>, NewtonReport)> {
    options.validate()?;
    if options.continuation.is_some() || options.gmin_continuation.is_some() {
        return Err(SimError::new(
            ErrorCode::Unsupported,
            "continuation is only valid for the circuit's nominal DC source vector",
        ));
    }
    require_finite_mna_state(plan, &initial, "invalid Newton initial state")?;
    solve_from_rhs(plan, solver, options, initial, rhs)
}

/// Solves progressively scaled independent sources, shrinking failed increments.
fn solve_with_source_continuation(
    plan: &CompiledCircuit,
    solver: &dyn LinearSolver,
    options: NewtonOptions,
    continuation: ContinuationOptions,
    initial: Vec<f64>,
) -> SimResult<(Vec<f64>, NewtonReport)> {
    let mut source_scale = 0.0;
    let mut step = continuation.initial_step;
    let mut values = initial;
    let mut attempts = 0;
    let mut rejected_stages = 0;
    let mut stages = Vec::new();
    let mut final_report = None;
    while source_scale < 1.0 {
        if attempts >= continuation.max_stages {
            return Err(SimError::new(
                ErrorCode::NumericalFailure,
                format!(
                    "source continuation exhausted {} stage attempts at scale {source_scale}",
                    continuation.max_stages
                ),
            ));
        }
        attempts += 1;
        let target_scale = (source_scale + step).min(1.0);
        if target_scale <= source_scale {
            return Err(SimError::new(
                ErrorCode::NumericalFailure,
                "source continuation cannot make representable excitation progress",
            ));
        }
        let scaled_rhs = plan
            .rhs
            .iter()
            .map(|value| value * target_scale)
            .collect::<Vec<_>>();
        match solve_from_rhs(plan, solver, options, values.clone(), &scaled_rhs) {
            Ok((candidate, report)) => {
                tracing::debug!(
                    source_scale = target_scale,
                    iterations = report.iterations,
                    "source_stage_accepted"
                );
                stages.push(ContinuationStage {
                    source_scale: target_scale,
                    iterations: report.iterations,
                    residual_inf: report.residual_inf,
                    update_inf: report.update_inf,
                    damped_steps: report.damped_steps,
                });
                source_scale = target_scale;
                values = candidate;
                final_report = Some(report);
                step = (step * 2.0).min(1.0 - source_scale);
            }
            Err(error) => {
                // A smaller source increment can repair conditioning or a
                // nonlinear failure, not cancellation, transport or contracts.
                if !matches!(
                    error.code,
                    ErrorCode::NumericalFailure | ErrorCode::SingularMatrix
                ) {
                    tracing::debug!(source_scale = target_scale, error_code = ?error.code, "source_stage_terminal_error");
                    return Err(error);
                }
                if step <= continuation.minimum_step {
                    return Err(SimError::new(
                        ErrorCode::NumericalFailure,
                        format!(
                            "source continuation failed at scale {target_scale} with minimum step {}: {}",
                            continuation.minimum_step, error.message
                        ),
                    ));
                }
                tracing::debug!(source_scale = target_scale, error_code = ?error.code, "source_stage_rejected");
                rejected_stages += 1;
                step *= 0.5;
                if step < continuation.minimum_step {
                    return Err(SimError::new(
                        ErrorCode::NumericalFailure,
                        format!(
                            "source continuation cannot reduce below minimum step {} after failure at scale {target_scale}: {}",
                            continuation.minimum_step, error.message
                        ),
                    ));
                }
            }
        }
    }
    let mut report =
        final_report.ok_or_else(|| SimError::invalid("source continuation produced no stages"))?;
    report.continuation = Some(ContinuationReport {
        accepted_stages: stages.len(),
        rejected_stages,
        stages,
    });
    Ok((values, report))
}

/// Solve a bounded backward-Euler nonlinear step from a finite committed state.
pub fn solve_backward_euler_step(
    plan: &CompiledCircuit,
    solver: &dyn LinearSolver,
    options: NewtonOptions,
    previous: &[f64],
    step_s: f64,
    rhs: &[f64],
) -> SimResult<(Vec<f64>, NewtonReport)> {
    solve_dynamic_step(plan, solver, options, previous, step_s, rhs, None, None)
}

/// Configured transient safety policy is separate from initial DC policy.
pub(crate) fn solve_backward_euler_step_with_raw_bound(
    plan:&CompiledCircuit, solver:&dyn LinearSolver, options:NewtonOptions,
    previous:&[f64], step_s:f64, rhs:&[f64], raw_bound:Option<f64>,
) -> SimResult<(Vec<f64>,NewtonReport)> {
    solve_dynamic_step(plan,solver,options,previous,step_s,rhs,None,raw_bound)
}

/// Solve Q(x)-Q(old) with the trapezoidal endpoint current balance. The
/// previous excitation and complete committed MNA state determine the old
/// conduction residual; trial solves never mutate that history.
pub fn solve_trapezoidal_step(
    plan: &CompiledCircuit,
    solver: &dyn LinearSolver,
    options: NewtonOptions,
    previous: &[f64],
    step_s: f64,
    rhs: &[f64],
    previous_rhs: &[f64],
) -> SimResult<(Vec<f64>, NewtonReport)> {
    solve_trapezoidal_step_with_raw_bound(plan,solver,options,previous,step_s,rhs,previous_rhs,None)
}

pub(crate) fn solve_trapezoidal_step_with_raw_bound(
    plan:&CompiledCircuit, solver:&dyn LinearSolver, options:NewtonOptions,
    previous:&[f64], step_s:f64, rhs:&[f64], previous_rhs:&[f64],raw_bound:Option<f64>,
) -> SimResult<(Vec<f64>,NewtonReport)> {
    options.validate()?;
    require_trapezoidal_models(plan)?;
    let old = assemble_system(plan, previous, previous_rhs, None, None, ResidualStamps)?.residual;
    // Endpoint averaging is valid only for a committed state satisfying its
    // algebraic voltage constraints. Otherwise Fold would change the next
    // source voltage. KCL may contain displacement current, and an inductor's
    // constitutive row is dynamic, so neither is an old DC-zero requirement.
    for row in plan.circuit.nodes.len()-1..plan.unknown_count() {
        let dynamic = (0..plan.unknown_count()).any(|col|plan.charge.at(row,col)!=0.);
        if !dynamic && scaled_component(old[row],previous_rhs[row],
            options.voltage_absolute_tolerance,options.relative_tolerance)? > 1. {
            return Err(SimError::invalid("trapezoidal history violates an algebraic voltage constraint"));
        }
    }
    solve_dynamic_step(plan, solver, options, previous, step_s, rhs, Some(&old),raw_bound)
}

// Keep configured and direct public Newton admission identical. Exact native
// charge profiles still require separate trapezoidal qualification. Meyer
// branch displacement is included by dynamic_system and the independent audit.
pub(crate) fn require_trapezoidal_models(plan: &CompiledCircuit) -> SimResult<()> {
    if !plan.bsim330.is_empty() {
        return Err(SimError::new(ErrorCode::Unsupported,
            "configured nonlinear trapezoidal native charge is not yet qualified"));
    }
    Ok(())
}

// Seed the admitted grounded memoryless graph in dependency order. Cycles or
// duplicate drivers use the normal path. A verified CSC solve computes currents;
// the caller still checks the original nonlinear equations and counts the solve.
fn grounded_behavior_seed(plan:&CompiledCircuit, solver:&dyn LinearSolver, rhs:&[f64]) -> SimResult<Option<Vec<f64>>> {
    if plan.behaviors.is_empty() || !plan.memoryless_behavioral_profile() {return Ok(None);}
    let mut known=vec![None;plan.circuit.nodes.len()];known[0]=Some(0.);
    for element in &plan.circuit.elements {
        if let crate::circuit::Element::Voltage{id,p,n,..}=element {
            let (node,sign)=if n.0==0 {(*p,1.)} else if p.0==0 {(*n,-1.)} else {continue};
            if known[node.0].is_some(){return Ok(None);}
            known[node.0]=Some(sign*rhs[plan.branch_index(id).ok_or_else(||SimError::invalid("missing source branch"))?]);
        }
    }
    let mut excitation=rhs.to_vec();let mut pending:Vec<_>=plan.behaviors.iter().collect();
    while !pending.is_empty() {
        let before=pending.len();let mut deferred=Vec::new();
        for source in pending {
            let (Some(cp),Some(cn))=(known[source.cp.0],known[source.cn.0]) else {deferred.push(source);continue};
            let (node,sign)=if source.n.0==0 {(source.p,1.)} else {(source.n,-1.)};
            if known[node.0].is_some(){return Ok(None);}
            let value=source.expression.evaluate(cp-cn)?.0;
            excitation[source.branch]+=value;known[node.0]=Some(sign*excitation[source.branch]);
        }
        if deferred.len()==before {return Ok(None);}
        pending=deferred;
    }
    Ok(Some(crate::dc::solve_csc_verified(plan.conductance_sparse(),&excitation,solver)?.0))
}
// Full physical residual, shared by Newton stopping and cached linear trials.
// TRAP uses Fold + Fnew + 2*(Qnew-Qold)/h, never J(x)*x as a substitute.
fn dynamic_system(plan:&CompiledCircuit,trial:&[f64],previous:&[f64],step_s:f64,
    rhs:&[f64],old_conduction:Option<&[f64]>) -> SimResult<AssembledSystem<ResidualStamps>> {
    assemble_dynamic_system(plan,trial,previous,step_s,rhs,old_conduction,ResidualStamps)
}

/// Sparse dynamic assembly shares the exact device/charge stamp sequence with
/// the public dense reference. Rejected candidates need no CSC materialization.
fn dynamic_sparse_system(plan:&CompiledCircuit,trial:&[f64],previous:&[f64],step_s:f64,
    rhs:&[f64],old_conduction:Option<&[f64]>)
    ->SimResult<AssembledSystem<NewtonJacobian>> {
    assemble_dynamic_system(plan,trial,previous,step_s,rhs,old_conduction,sparse_base(plan)?)
}

fn assemble_dynamic_system<M:crate::compile::StampMatrix>(plan:&CompiledCircuit,trial:&[f64],
    previous:&[f64],step_s:f64,rhs:&[f64],old_conduction:Option<&[f64]>,jacobian:M)
    ->SimResult<AssembledSystem<M>> {
    let h=if old_conduction.is_some(){step_s/2.}else{step_s};
    let mut system=assemble_backward_euler(plan,trial,previous,h,rhs,jacobian)?;
    if let Some(old)=old_conduction {
        for (value,before) in system.residual.iter_mut().zip(old){*value+=before;}
        if system.residual.iter().any(|v|!v.is_finite()){
            return Err(SimError::invalid("nonfinite trapezoidal residual"));
        }
    }
    Ok(system)
}

/// Only Unsupported permits materialization for the SAME selected provider.
/// Numerical/backend failures must never select another solver or method.
fn solve_newton_csc(solver:&dyn LinearSolver,matrix:&crate::sparse::CscMatrix,rhs:&[f64])->SimResult<Vec<f64>> {
    match solver.solve_csc(matrix,rhs) {
        Err(error) if error.code==ErrorCode::Unsupported=>solver.solve(&matrix.to_dense()?,rhs),
        result=>result,
    }
}

fn sparse_line_search_references(plan:&CompiledCircuit,jacobian:&crate::sparse::CscMatrix,
    rhs:&[f64],values:&[f64],delta:&[f64],options:NewtonOptions)->SimResult<Vec<f64>> {
    options.validate()?;
    let n=plan.unknown_count();
    if jacobian.dimension()!=n || values.len()!=n || delta.len()!=n || rhs.len()!=n
        || values.iter().chain(delta).chain(rhs).any(|v|!v.is_finite()) {
        return Err(SimError::invalid("invalid Newton line-search dimensions"));
    }
    let mut magnitudes=vec![0.;n];
    // Per-row increasing-column order matches the dense sum. Omitted terms
    // are known zeros, after validating all state components as finite.
    for (row,column,value) in jacobian.entries(){
        magnitudes[row]+=value.abs()*values[column].abs().max(delta[column].abs());
    }
    let nodes=plan.circuit.nodes.len()-1;
    magnitudes.into_iter().enumerate().map(|(row,magnitude)|{
        // Finite nonnegative products can sum to +Inf, but cannot yield NaN.
        // With validated finite RHS and positive finite tolerances, the max
        // below is finite and positive exactly when this sum is finite.
        if !magnitude.is_finite(){return Err(SimError::invalid("nonfinite Newton line-search scale"));}
        let absolute=if row<nodes{options.current_absolute_tolerance}else{options.voltage_absolute_tolerance};
        let scale=magnitude.max(rhs[row].abs()).max(absolute);
        Ok(scale)
    }).collect()
}

fn raw_residual_met(residual:&[f64],bound:Option<f64>)->SimResult<bool> {
    match bound {
        None=>Ok(true),
        Some(bound)=>{crate::quantity::positive(bound,"raw_residual_inf_tolerance")?;Ok(norm_inf(residual)?<bound)}
    }
}

/// Audit a cached linear trial before it can affect adaptive/history state.
/// With no authored cap this performs no assembly or new numerical work.
pub(crate) fn check_dynamic_raw_residual(plan:&CompiledCircuit,trial:&[f64],previous:&[f64],
    step_s:f64,rhs:&[f64],previous_rhs:&[f64],trap:bool,bound:Option<f64>)->SimResult<()> {
    if bound.is_none(){return Ok(());}
    let old=if trap{Some(assemble_system(plan,previous,previous_rhs,None,None,ResidualStamps)?.residual)}else{None};
    let system=dynamic_system(plan,trial,previous,step_s,rhs,old.as_deref())?;
    if !raw_residual_met(&system.residual,bound)? {
        return Err(SimError::new(ErrorCode::NumericalFailure,format!("transient raw residual {} exceeds strict bound {}",norm_inf(&system.residual)?,bound.unwrap())));
    }
    Ok(())
}

#[cfg(test)]
mod raw_residual_contracts {
    use super::raw_residual_met;
    #[test]
    fn strict_infinity_bound_is_not_a_two_norm_or_inclusive_comparison() {
        let t=1e-13_f64;
        assert!(raw_residual_met(&[0.8*t,0.8*t],Some(t)).unwrap());
        assert!(raw_residual_met(&[1.],None).unwrap());
        assert!(!raw_residual_met(&[t],Some(t)).unwrap());
        assert!(raw_residual_met(&[t.next_down()],Some(t)).unwrap());
        assert!(!raw_residual_met(&[t.next_up()],Some(t)).unwrap());
        assert!(!raw_residual_met(&[-t],Some(t)).unwrap());
        assert!(raw_residual_met(&[0.],Some(f64::from_bits(1))).unwrap());
        assert!(raw_residual_met(&[f64::NAN],Some(t)).is_err());
        for invalid in [0.,-1.,f64::NAN,f64::INFINITY] {assert!(raw_residual_met(&[0.],Some(invalid)).is_err());}
    }
}

fn solve_dynamic_step(
    plan: &CompiledCircuit,
    solver: &dyn LinearSolver,
    options: NewtonOptions,
    previous: &[f64],
    step_s: f64,
    rhs: &[f64],
    old_conduction: Option<&[f64]>, raw_bound: Option<f64>,
) -> SimResult<(Vec<f64>, NewtonReport)> {
    options.validate()?;
    if let Some(bound)=raw_bound {crate::quantity::positive(bound,"raw_residual_inf_tolerance")?;}
    if options.continuation.is_some()
        || options.gmin_continuation.is_some()
        || options.gmin_siemens.is_some()
    {
        return Err(SimError::new(
            ErrorCode::Unsupported,
            "continuation and Gmin regularization are limited to DC operating points",
        ));
    }
    require_finite_mna_state(plan,previous,"invalid transient history")?;
    if rhs.len()!=plan.unknown_count() || rhs.iter().any(|value|!value.is_finite()) {
        return Err(SimError::invalid("invalid transient excitation"));
    }
    let seed=if old_conduction.is_none() {grounded_behavior_seed(plan,solver,rhs)?} else {None};
    let seed_solves=usize::from(seed.is_some());
    let mut values = seed.unwrap_or_else(||previous.to_vec());
    // BE contributes (Q-Qold)/h. Halving h and adding Fold gives the
    // trapezoidal identity Fnew+Fold+2*(Q-Qold)/h=0, including source/inductor
    // rows and each nonlinear junction charge derivative.
    let linearize = |trial: &[f64]| dynamic_sparse_system(plan,trial,previous,step_s,rhs,old_conduction);
    let mut damped_steps = 0;
    let mut last_update = f64::INFINITY;
    for iteration in 0..=options.max_iterations {
        let system = linearize(&values)?;
        let residual = norm_inf(&system.residual)?;
        tracing::trace!(iteration, residual_inf = residual, "newton_iteration");
        let scaled_residual = scaled_residual_norm(plan, &system.residual, rhs, options)?;
        // A small current residual does not bound voltage error on a weak row.
        // At entry there is no correction estimate yet: only an exactly zero
        // residual can establish equilibrium without a solve. Otherwise require
        // the existing dimensional update test as well as the residual test.
        let update_met=if iteration==0 {residual==0.}else{last_update<=1.};
        if scaled_residual <= 1. && raw_residual_met(&system.residual,raw_bound)? && update_met {
            return Ok((
                values,
                NewtonReport {
                    iterations: iteration,
                    residual_inf: residual,
                    update_inf: if iteration == 0 { 0. } else { last_update },
                    damped_steps,
                    linear_solves: iteration+seed_solves,
                    gmin_siemens: None,
                    continuation: None,
                    gmin_continuation: None,
                },
            ));
        }
        if iteration == options.max_iterations {
            break;
        }
        let jacobian=system.jacobian.to_csc()?;
        let update = solve_newton_csc(solver,
            &jacobian,
            &system
                .residual
                .iter()
                .map(|value| -value)
                .collect::<Vec<_>>(),
        )?;
        validate_correction(plan, &update)?;
        let references = if voltage_constraints_infeasible(plan, &system.residual, rhs, options)? {
            Some(sparse_line_search_references(
                plan,
                &jacobian,
                rhs,
                &values,
                &update,
                options,
            )?)
        } else {
            None
        };
        let merit = if let Some(ref weights) = references {
            recovery_merit(plan,&system.residual,rhs,weights,options)?
        } else {
            scaled_residual
        };
        let mut accepted = None;
        for attempt in 0..MAX_BACKTRACK_TRIALS {
            let (candidate, damped) =
                limited_candidate_with_profile(plan, &values, &update, 2f64.powi(-(attempt as i32)), references.is_some(),options.recovery_profile);
            let candidate_system = match
                dynamic_system(plan,&candidate,previous,step_s,rhs,old_conduction)
            {
                Ok(system) => system,
                Err(error) => {
                    tracing::trace!(iteration, attempt, step_s, reason = %error,
                        "newton_transient_trial_rejected");
                    continue;
                }
            };
            let candidate_residual =
                scaled_residual_norm(plan, &candidate_system.residual, rhs, options)?;
            let candidate_merit = if let Some(ref weights) = references {
                recovery_merit(plan,&candidate_system.residual,rhs,weights,options)?
            } else {
                candidate_residual
            };
            if candidate_merit < merit || candidate_residual <= 1. {
                let update_values = candidate
                    .iter()
                    .zip(&values)
                    .map(|(candidate, previous)| candidate - previous)
                    .collect::<Vec<_>>();
                let update_norm = scaled_update_norm(plan, &update_values, &values, options)?;
                accepted = Some((candidate, damped || attempt > 0, update_norm));
                break;
            }
        }
        let Some((candidate, damped, update_norm)) = accepted else {
            return Err(SimError::new(
                ErrorCode::NumericalFailure,
                "nonlinear transient Newton line search failed",
            ));
        };
        if damped {
            damped_steps += 1;
        }
        last_update = update_norm;
        values = candidate;
    }
    Err(SimError::new(
        ErrorCode::NumericalFailure,
        "nonlinear transient Newton iteration limit exceeded",
    ))
}

#[cfg(test)]
mod trial_contracts {
    use super::limited_candidate;
    use crate::{
        circuit::{Circuit, Element},
        compile::compile,
        ids::NodeId,
    };

    #[test]
    fn reverse_junction_steps_use_a_voltage_bound_not_forward_exponential_scaling() {
        let plan = compile(&Circuit {
            nodes: vec!["0".into(), "x".into()],
            elements: vec![Element::Diode {
                id: "D".into(), p: NodeId(1), n: NodeId(0),
                saturation_amps: 1e-12, thermal_volts: 0.025,
            }],
        }).unwrap();
        // The bounded reverse floor starts at -1 V and doubles the already
        // negative bias plus one volt. It is independent of the forward Vt.
        for (old, delta, expected) in [(0., -5., -1.), (-1., -5., -3.), (-3., -1., -4.), (0.5, -5., -1.5)] {
            let (candidate, _) = limited_candidate(&plan, &[old], &[delta], 1., true);
            assert!((candidate[0] - expected).abs() < 1e-14);
            let (half, damped) = limited_candidate(&plan, &[old], &[delta], 0.5, true);
            assert!((half[0] - (old + (expected-old)*0.5)).abs() < 1e-14);
            assert!(damped);
        }
        let (conservative, _) = limited_candidate(&plan, &[0.], &[-5.], 1., false);
        assert!((conservative[0] + 0.05).abs() < 1e-14);
    }

    proptest::proptest! {
        #[test]
        fn reverse_trials_stay_between_the_old_bias_and_the_reverse_floor(
            old in -20f64..1., change in -1000f64..-0.01, alpha in 0.01f64..1.
        ) {
            let plan = compile(&Circuit {
                nodes: vec!["0".into(), "x".into()],
                elements: vec![Element::Diode {
                    id: "D".into(), p: NodeId(1), n: NodeId(0),
                    saturation_amps: 1e-12, thermal_volts: 0.025,
                }],
            }).unwrap();
            let (candidate, _) = limited_candidate(&plan, &[old], &[change], alpha, true);
            let floor = if old > 0. { -old-1. } else { 2.*old-1. };
            proptest::prop_assert!(candidate[0].is_finite());
            proptest::prop_assert!(candidate[0] <= old);
            proptest::prop_assert!(candidate[0] >= floor-1e-12);
            // The exponential current cannot increase on this negative step.
            proptest::prop_assert!(candidate[0].exp() <= old.exp());
        }
    }

    #[test]
    fn trial_ceiling_and_damping_evidence_have_exact_boundary_semantics() {
        let vt = 0.025;
        let plan = compile(&Circuit {
            nodes: vec!["0".into(), "x".into()],
            elements: vec![Element::Diode {
                id: "D".into(),
                p: NodeId(1),
                n: NodeId(0),
                saturation_amps: 1e-300,
                thermal_volts: vt,
            }],
        })
        .unwrap();
        // Close to the accepted exponent ceiling, the domain bound is tighter
        // than the two-Vt increment. Backtracking must contract that bound.
        let old = 699.5 * vt;
        let ceiling = 700. * vt;
        let (full, damped) = limited_candidate(&plan, &[old], &[2. * vt], 1., false);
        assert!((full[0] - ceiling).abs() < 1e-14);
        assert!(damped);
        let (half, damped) = limited_candidate(&plan, &[old], &[2. * vt], 0.5, false);
        assert!((half[0] - (old + (ceiling - old) * 0.5)).abs() < 1e-14);
        assert!(damped);
        // A safe negative correction is not limited. Its evidence flag must
        // distinguish a full step from an explicitly backtracked step.
        let (reverse, damped) = limited_candidate(&plan, &[old], &[-vt], 1., false);
        assert_eq!(reverse[0], old - vt);
        assert!(!damped);
        assert!(limited_candidate(&plan, &[old], &[-vt], 0.5, false).1);
        // Signed zero is a valid provider correction. A >=0 ceiling predicate
        // would divide by -0 and introduce an infinite limiter/NaN candidate.
        for zero in [0., -0.] {
            let (unchanged, damped) = limited_candidate(&plan, &[old], &[zero], 1., false);
            assert_eq!(unchanged, vec![old]);
            assert!(!damped);
        }
    }
}

#[cfg(test)]
mod survivor_norm_contracts {
    use super::*;
    #[test]
    fn scaled_updates_reject_either_inconsistent_dimension() {
        let plan = crate::compile::compile(
            &crate::netlist::parse("title\nV1 out 0 1m\nD1 out 0 1p 25m").unwrap(),
        )
        .unwrap();
        assert!(scaled_update_norm(&plan, &[], &[], Default::default()).is_err());
        assert!(scaled_update_norm(&plan, &[0., 0.], &[0.], Default::default()).is_err());
    }
    #[test]
    fn equality_at_limiter_ceiling_and_backtracking_flags_preserve_their_invariants() {
        let plan = crate::compile::compile(
            &crate::netlist::parse("title\nV1 out 0 1m\nD1 out 0 1p 25m").unwrap(),
        )
        .unwrap();
        let delta = [0.05, 0.125];
        let (candidate, damped) = limited_candidate(&plan, &[0., 0.], &delta, 1., false);
        assert_eq!(candidate, delta);
        assert!(!damped);
        for alpha in [0.5, 0.25, 0.125] {
            let (_, damped) = limited_candidate(&plan, &[0., 0.], &delta, alpha, false);
            assert!(damped);
        }
    }
}

#[cfg(test)]
mod october29_contracts {
    use super::*;
    #[test]
    fn branch_current_update_uses_amperes_not_voltage_tolerance() {
        let plan =
            crate::compile::compile(&crate::netlist::parse("title\nV1 x 0 1\nR1 x 0 1").unwrap())
                .unwrap();
        let options = NewtonOptions {
            voltage_absolute_tolerance: 1.,
            current_absolute_tolerance: 0.01,
            relative_tolerance: 1e-6,
            ..Default::default()
        };
        // One voltage row then one branch-current row; 0.02 A is twice its bound.
        let norm = scaled_update_norm(&plan, &[0., 0.02], &[0., 0.], options).unwrap();
        assert!((norm - 0.02 / (0.01 * (1. + 1e-6))).abs() < 1e-15);
    }
}

#[cfg(test)]
mod november1_contracts {
    use super::*;

    #[test]
    fn first_branch_constraint_residual_uses_volts_not_amperes() {
        let plan = crate::compile::compile(
            &crate::netlist::parse("* Row units\nV1 x 0 1\nR1 x 0 1\n.end").unwrap(),
        )
        .unwrap();
        let options = NewtonOptions {
            voltage_absolute_tolerance: 1e-6,
            current_absolute_tolerance: 1e-12,
            relative_tolerance: 1e-9,
            ..Default::default()
        };
        // Node KCL is exact. The first voltage-constraint row is 0.5 microvolt
        // away from its RHS. The relative floor adds 1e-9 of the absolute
        // voltage bound; current-row tolerance must not enter this ratio.
        let norm = scaled_residual_norm(&plan, &[0., 0.5e-6], &[0., 0.], options).unwrap();
        assert!((norm - 0.5 / (1. + 1e-9)).abs() < 1e-15);
    }
}

#[cfg(test)]
mod november2_contracts {
    use super::*;
    #[test]
    fn correction_accounting_preserves_the_wrapped_provider_identity() {
        let counter = CorrectionCounter {
            inner: &crate::backend::DenseLu,
            calls: std::sync::atomic::AtomicUsize::new(0),
        };
        assert_eq!(counter.name(), "nalgebra_dense_lu_reference");
    }
}

/// Form half the displacement rate times dC/dV without an avoidable overflow
/// in the rate alone. Alternate associations also rescue a tiny intermediate
/// product when the final physical conductance is representable.
fn meyer_capacitance_slope(change: f64, step: f64, derivative: f64) -> f64 {
    if change == 0. || derivative == 0. { return 0.; }
    let product = (0.5 * change) * derivative;
    let rate = change / step;
    let derivative_rate = derivative / step;
    let candidates = [
        (product / step, (0.5 * change).is_normal() && product.is_normal()),
        (rate * (0.5 * derivative), rate.is_normal() && (0.5 * derivative).is_normal()),
        (derivative_rate * (0.5 * change), derivative_rate.is_normal() && (0.5 * change).is_normal()),
    ];
    // A subnormal intermediate can discard significant bits before a later
    // division magnifies it. Prefer a normal-intermediate association.
    candidates.into_iter().find(|(v, normal)| *normal && v.is_finite())
        .or_else(|| candidates.into_iter().find(|(v, _)| v.is_finite() && *v != 0.))
        .map_or(candidates[0].0, |(v, _)| v)
}

#[cfg(test)]
mod meyer_scaling_tests {
    #[test]
    fn avoids_magnifying_subnormal_intermediate_roundoff() {
        let actual = super::meyer_capacitance_slope(1e-200, 1e-300, 1e-123);
        assert!((actual / 5e-24 - 1.).abs() < 1e-15);
    }
}

fn meyer_branches(
    m: &crate::compile::CompiledMos1,
    values: &[f64],
) -> SimResult<[(crate::ids::NodeId, f64); 3]> {
    let volts = [m.p, m.gate, m.n, m.bulk].map(|node| voltage(values, node, crate::ids::NodeId(0)));
    let [gs, gd, gb] = m.model.meyer(volts)?;
    Ok([(m.n, gs), (m.p, gd), (m.bulk, gb)])
}

/// Evaluate absolute four-terminal potentials; the model owns polarity and mode.
fn mos1_contribution(
    m: &crate::compile::CompiledMos1,
    values: &[f64],
) -> SimResult<crate::mos1::Mos1Linearization> {
    m.model.linearize(
        [m.p, m.gate, m.n, m.bulk].map(|node| node.unknown().map(|i| values[i]).unwrap_or(0.)),
    )
}
/// Channel contributes equal and opposite drain/source residuals; gate/bulk are ideal controls.
fn stamp_mos1(
    matrix: &mut impl crate::compile::StampMatrix,
    m: &crate::compile::CompiledMos1,
    partials: [f64; 4],
) {
    for (row, sign) in [(m.p, 1.), (m.n, -1.)] {
        for (column, partial) in [m.p, m.gate, m.n, m.bulk].into_iter().zip(partials) {
            if let (Some(r), Some(c)) = (row.unknown(), column.unknown()) {
                matrix.add_stamp(r, c, sign * partial);
            }
        }
    }
}

#[cfg(test)]
mod november3_globalization_contracts {
    use super::*;
    fn plan() -> CompiledCircuit {
        crate::compile::compile(&crate::netlist::parse("title\nV1 x 0 2\nR1 x 0 100").unwrap())
            .unwrap()
    }
    #[test]
    fn row_references_have_si_units_and_do_not_cancel_opposing_currents() {
        let p = plan();
        let weights = line_search_references(
            &p,
            &p.conductance,
            &p.rhs,
            &[0., 0.],
            &[2., -0.02],
            Default::default(),
        )
        .unwrap();
        assert!((weights[0] - 0.04).abs() < 1e-15); // sum of 20 mA load and 20 mA source magnitudes
        assert_eq!(weights[1], 2.); // voltage-defined branch equation, in volts
        assert!((line_search_norm(&[0.004, 0.2], &weights).unwrap() - 0.1).abs() < 1e-15);
    }
    #[test]
    fn line_search_rejects_malformed_and_nonfinite_scaling_instead_of_masking_it() {
        let p = plan();
        let o = NewtonOptions::default();
        assert!(line_search_references(&p, &p.conductance, &p.rhs, &[0.], &[0.], o).is_err());
        assert!(
            line_search_references(&p, &p.conductance, &p.rhs, &[f64::NAN, 0.], &[0., 0.], o)
                .is_err()
        );
        for scale in [0., -1., f64::NAN, f64::INFINITY] {
            assert!(line_search_norm(&[0.], &[scale]).is_err());
        }
        assert!(line_search_norm(&[0.], &[]).is_err());
        assert!(line_search_norm(&[f64::NAN], &[1.]).is_err());
        assert!(line_search_norm(&[f64::MAX], &[f64::MIN_POSITIVE]).is_err());
    }
    proptest::proptest! {
        #![proptest_config(proptest::test_runner::Config {cases:128,rng_seed:proptest::test_runner::RngSeed::Fixed(2026110304),..Default::default()})]
        #[test]
        fn frozen_merit_is_invariant_under_finite_row_unit_changes(exponent in -6i32..6, residual in -0.01f64..0.01) {
            let p=plan();let factor=10f64.powi(exponent);let mut changed=p.conductance.clone();
            for entry in changed.values.iter_mut().take(2){*entry*=factor;}
            let base=line_search_references(&p,&p.conductance,&p.rhs,&[0.,0.],&[2.,-0.02],Default::default()).unwrap();
            let scaled=line_search_references(&p,&changed,&p.rhs,&[0.,0.],&[2.,-0.02],Default::default()).unwrap();
            let before=line_search_norm(&[residual,0.2],&base).unwrap();
            let after=line_search_norm(&[residual*factor,0.2],&scaled).unwrap();
            proptest::prop_assert!((before-after).abs()<1e-13);
        }
    }
}

#[cfg(test)]
mod november3_feasibility_contracts {
    use super::*;
    fn plan() -> CompiledCircuit {
        crate::compile::compile(&crate::netlist::parse("title\nV1 x 0 2\nR1 x 0 100").unwrap())
            .unwrap()
    }
    #[test]
    fn feasible_zero_source_and_current_driven_systems_retain_legacy_merit() {
        let p = plan();
        let o = NewtonOptions::default();
        let bound = o.voltage_absolute_tolerance + o.relative_tolerance * 2.;
        assert!(!voltage_constraints_infeasible(&p, &[1., bound], &p.rhs, o).unwrap());
        assert!(voltage_constraints_infeasible(&p, &[0., bound * 1.01], &p.rhs, o).unwrap());
        assert!(!voltage_constraints_infeasible(&p, &[1., 0.], &[0., 0.], o).unwrap());
        let current =
            crate::compile::compile(&crate::netlist::parse("title\nI1 0 x 1\nR1 x 0 1").unwrap())
                .unwrap();
        assert!(!voltage_constraints_infeasible(&current, &[1.], &current.rhs, o).unwrap());
        assert!(voltage_constraints_infeasible(&p, &[], &p.rhs, o).is_err());
    }
    #[test]
    fn common_backtracking_scale_preserves_feasible_linear_constraints() {
        let p = plan();
        let o = NewtonOptions::default();
        let values = [2. + 0.5e-9, -0.02];
        let delta = [2. - values[0], 10.];
        for alpha in [1., 0.5, 0.125] {
            let (candidate, _) = limited_candidate(&p, &values, &delta, alpha, false);
            assert!(
                !voltage_constraints_infeasible(&p, &[0., candidate[0] - 2.], &p.rhs, o).unwrap()
            );
        }
    }
}

#[cfg(test)]
mod issue61_dimensional_and_rhs_contracts {
    use super::*;
    fn zero_source_plan() -> CompiledCircuit {
        crate::compile::compile(&crate::netlist::parse("title\nV1 x 0 0\nR1 x 0 100\n.end").unwrap()).unwrap()
    }
    #[test]
    fn zero_magnitude_row_floors_distinguish_amperes_from_volts() {
        let plan=zero_source_plan();
        let mut options=NewtonOptions::default();
        options.current_absolute_tolerance=1e-12;
        options.voltage_absolute_tolerance=1e-3;
        // Ground is excluded from voltage unknowns. Row0 is KCL in amperes;
        // row1 is the ideal-source voltage constraint, despite being the first branch.
        let refs=line_search_references(&plan,&plan.conductance,&plan.rhs,
            &[0.,0.],&[0.,0.],options).unwrap();
        assert_eq!(refs,vec![1e-12,1e-3]);
    }
    #[test]
    fn explicit_rhs_refuses_each_continuation_policy_before_provider_dispatch() {
        let plan=zero_source_plan();let rhs=[0.,1.5];
        for source_policy in [true,false] {
            let mut options=NewtonOptions::default();
            if source_policy {options.continuation=Some(Default::default());}
            else {options.gmin_continuation=Some(Default::default());}
            options.validate().unwrap();
            let counter=CorrectionCounter{inner:&crate::backend::DenseLu,
                calls:std::sync::atomic::AtomicUsize::new(0)};
            let error=solve_with_rhs(&plan,&counter,options,vec![0.,0.],&rhs).err().expect("policy must be refused");
            assert_eq!(error.code,ErrorCode::Unsupported);
            assert_eq!(counter.calls.load(std::sync::atomic::Ordering::Relaxed),0);
        }
        // Wrong length and nonfiniteness are independent invalid inputs. Neither
        // may reach a linear provider, even when the other property is valid.
        for initial in [vec![],vec![0.],vec![0.,0.,0.],vec![f64::NAN,0.],vec![0.,f64::INFINITY]] {
            let counter=CorrectionCounter{inner:&crate::backend::DenseLu,calls:std::sync::atomic::AtomicUsize::new(0)};
            let error=solve_with_rhs(&plan,&counter,Default::default(),initial,&rhs).err().expect("invalid initial vector");
            assert_eq!(error.code,ErrorCode::InvalidInput);
            assert_eq!(counter.calls.load(std::sync::atomic::Ordering::Relaxed),0);
        }
        // Without an inapplicable policy, solve the supplied1.5 V RHS rather
        // than substituting the plan's nominal0 V source.
        let (values,_)=solve_with_rhs(&plan,&crate::backend::DenseLu,Default::default(),vec![0.,0.],&rhs).unwrap();
        assert!((values[0]-1.5).abs()<1e-12);
        assert!((values[1]+0.015).abs()<1e-12);
    }
    #[test]
    fn shared_mna_state_validator_rejects_each_fault_without_downstream_masking() {
        let plan=zero_source_plan();
        for values in [vec![],vec![0.],vec![0.,0.,0.],vec![f64::NAN,0.],vec![0.,f64::NEG_INFINITY]] {
            assert_eq!(require_finite_mna_state(&plan,&values,"test state").unwrap_err().code,ErrorCode::InvalidInput);
        }
        require_finite_mna_state(&plan,&[0.,0.],"test state").unwrap();
        require_finite_mna_state(&plan,&[1.5,-0.015],"test state").unwrap();
    }
}
/// Own the full-MNA input invariant shared by explicit initialization and trial
/// assembly. Caller context preserves existing diagnostics; provider corrections
/// have a different error class and deliberately retain their separate validator.
fn require_finite_mna_state(plan:&CompiledCircuit,values:&[f64],context:&'static str)->SimResult<()> {
    if values.len()!=plan.unknown_count() || values.iter().any(|value|!value.is_finite()) {
        return Err(SimError::invalid(context));
    }
    Ok(())
}

#[cfg(test)]
mod november18_pending_contracts {
    use super::*;
    #[test]
    fn mismatched_correction_is_rejected_even_when_state_and_rhs_match() {
        let p=crate::compile::compile(&crate::netlist::parse("test\nV1 a 0 2\nR1 a 0 10\n.end").unwrap()).unwrap();
        for delta in [vec![],vec![0.],vec![0.;3]] {
            assert!(line_search_references(&p,&p.conductance,&p.rhs,&[0.,0.],&delta,Default::default()).is_err());
        }
        assert!(line_search_references(&p,&p.conductance,&p.rhs,&[0.,0.],&[0.,0.],Default::default()).is_ok());
    }
    #[test]
    fn every_backtracked_step_is_already_reported_as_damped() {
        // For integer attempt>0, alpha=2^-attempt<1 and 0<=limit<=1;
        // therefore alpha*limit<1. The OR with attempt>0 is redundant.
        let p=crate::compile::compile(&crate::netlist::parse("test\nR1 a 0 1\n.end").unwrap()).unwrap();
        for attempt in 1..MAX_BACKTRACK_TRIALS {
            let (_,damped)=limited_candidate(&p,&[0.],&[2.],2f64.powi(-(attempt as i32)),false);
            assert!(damped);
        }
    }
}

#[cfg(test)]
mod sparse_counter_contract {
 use super::*;
 struct SparseOnly;
 impl LinearSolver for SparseOnly {
  fn name(&self)->&'static str {"sparse_only"}
  fn solve(&self,_:&Matrix,_:&[f64])->SimResult<Vec<f64>> {panic!("dense routing lost selected CSC capability")}
  fn solve_csc(&self,a:&crate::sparse::CscMatrix,b:&[f64])->SimResult<Vec<f64>> {Ok(vec![b[0]/a.coefficient(0,0)])}
 }
 #[test]
 fn correction_counter_forwards_direct_csc_without_dense_substitution() {
  let counter=CorrectionCounter{inner:&SparseOnly,calls:std::sync::atomic::AtomicUsize::new(0)};
  let a=crate::sparse::CscMatrix::new(1,vec![0,1],vec![0],vec![2.]).unwrap();
  assert_eq!(counter.solve_csc(&a,&[6.]).unwrap(),vec![3.]);assert_eq!(counter.calls.load(std::sync::atomic::Ordering::Relaxed),1);
 }
}

#[cfg(test)]
mod sparse_newton_contracts {
    use super::*;
    struct ScalarSparse;
    impl LinearSolver for ScalarSparse {
        fn name(&self)->&'static str {"scalar_sparse_only"}
        fn solve(&self,_:&Matrix,_:&[f64])->SimResult<Vec<f64>> {
            panic!("Newton must use the selected direct CSC provider");
        }
        fn solve_csc(&self,a:&crate::sparse::CscMatrix,b:&[f64])->SimResult<Vec<f64>> {
            assert_eq!(a.dimension(),1);
            Ok(vec![b[0]/a.coefficient(0,0)])
        }
    }
    fn scalar(storage:bool)->CompiledCircuit {
        let deck=if storage {"scalar\nR1 x 0 2\nI1 0 x 3\nC1 x 0 1\n.end"}
            else {"scalar\nR1 x 0 2\nI1 0 x 3\n.end"};
        crate::compile::compile(&crate::netlist::parse(deck).unwrap()).unwrap()
    }
    #[test]
    fn operating_point_uses_direct_csc_and_keeps_analytical_solution() {
        let p=scalar(false);
        let (x,_)=solve(&p,&ScalarSparse,Default::default()).unwrap();
        assert_eq!(x,vec![6.]); // V=IR, not an implementation-derived oracle.
    }
    #[test]
    fn dynamic_steps_use_direct_csc_and_preserve_charge_balance() {
        let p=scalar(true);
        let (be,_)=solve_backward_euler_step(&p,&ScalarSparse,Default::default(),&[0.],2.,&p.rhs).unwrap();
        assert_eq!(be,vec![3.]); // 3=A: V/2 + V/2.
        let (tr,_)=solve_trapezoidal_step(&p,&ScalarSparse,Default::default(),&[0.],2.,&p.rhs,&[0.]).unwrap();
        assert!((tr[0]-2.).abs()<1e-14); // V/2 + V = 3 A.
    }

    fn assert_system_bits(dense:&LinearizedSystem,sparse:AssembledSystem<NewtonJacobian>) {
        assert_eq!(dense.residual.iter().map(|v|v.to_bits()).collect::<Vec<_>>(),
            sparse.residual.iter().map(|v|v.to_bits()).collect::<Vec<_>>());
        let matrix=sparse.jacobian.to_csc().unwrap().to_dense().unwrap();
        assert_eq!(dense.jacobian.values.iter().map(|v|v.to_bits()).collect::<Vec<_>>(),
            matrix.values.iter().map(|v|v.to_bits()).collect::<Vec<_>>());
    }
    #[test]
    fn large_sparse_and_tiny_paths_preserve_duplicate_stamps_and_trial_residuals() {
        for n in [31,32,33,64] {
            let mut deck=String::from("* sparse threshold\n");
            for i in 1..=n {
                deck.push_str(&format!("R{i} n{i} 0 1k\nC{i} n{i} 0 2n\n"));
                if i>1{deck.push_str(&format!("Rx{i} n{i} n{} 3k\n",i-1));}
            }
            deck.push_str("D1 n1 n2 1p 25m\nD2 n1 n2 2p 25m\n.end\n");
            let p=crate::compile::compile(&crate::netlist::parse(&deck).unwrap()).unwrap();
            let x:Vec<_>=(0..n).map(|i|0.01*(i as f64).sin()).collect();
            let previous=vec![0.;n];
            let dense=linearize_backward_euler(&p,&x,&previous,1e-8,&p.rhs).unwrap();
            let sparse=assemble_backward_euler(&p,&x,&previous,1e-8,&p.rhs,sparse_base(&p).unwrap()).unwrap();
            assert_system_bits(&dense,sparse);
            let residual=dynamic_system(&p,&x,&previous,1e-8,&p.rhs,None).unwrap().residual;
            assert_eq!(residual,dense.residual);
            if n>32{assert!(matches!(sparse_base(&p).unwrap(),NewtonJacobian::Sparse(_)));}
        }
    }
    proptest::proptest! {
        #![proptest_config(proptest::test_runner::Config {
            cases:128,failure_persistence:None,..Default::default()
        })]
        #[test]
        fn sparse_stamps_match_dense_dc_and_charge_derivatives(
            a in -0.2_f64..0.5,b in -0.2_f64..0.5,old in -0.1_f64..0.4,h in 1e-9_f64..1e-6
        ) {
            let p=crate::compile::compile(&crate::netlist::parse(
                "derivatives\nV1 a 0 .5\nR1 a b 1k\nD1 b 0 1p 25m\nC1 b 0 2n\n.end").unwrap()).unwrap();
            let values=[a,b,0.001];let previous=[0.1,old,0.];
            assert_system_bits(&linearize_with_rhs_gmin(&p,&values,&p.rhs,Some(1e-10),None).unwrap(),
                sparse_system(&p,&values,&p.rhs,Some(1e-10)).unwrap());
            assert_system_bits(&linearize_backward_euler(&p,&values,&previous,h,&p.rhs).unwrap(),
                assemble_backward_euler(&p,&values,&previous,h,&p.rhs,sparse_base(&p).unwrap()).unwrap());
            let jac=crate::sparse::CscMatrix::from_dense(&linearize(&p,&values).unwrap().jacobian).unwrap();
            let dense=jac.to_dense().unwrap();let delta=[0.3,-0.2,0.01];
            let reference=line_search_references(&p,&dense,&p.rhs,&values,&delta,Default::default()).unwrap();
            let actual=sparse_line_search_references(&p,&jac,&p.rhs,&values,&delta,Default::default()).unwrap();
            proptest::prop_assert_eq!(actual,reference);
        }
    }
    #[test]
    fn sparse_merit_rejects_invalid_and_overflowing_scales() {
        let p=scalar(false);let a=crate::sparse::CscMatrix::from_dense(&p.conductance).unwrap();
        for state in [f64::NAN,f64::INFINITY] {
            assert!(sparse_line_search_references(&p,&a,&p.rhs,&[state],&[0.],Default::default()).is_err());
            assert!(sparse_line_search_references(&p,&a,&[state],&[0.],&[0.],Default::default()).is_err());
            assert!(sparse_line_search_references(&p,&a,&p.rhs,&[0.],&[state],Default::default()).is_err());
        }
        // Each boundary is independently invalid. Combining malformed inputs
        // would conceal a dropped OR guard behind a different valid rejection.
        for bad in [vec![],vec![0.,0.]] {
            assert!(sparse_line_search_references(&p,&a,&bad,&[0.],&[0.],Default::default()).is_err());
            assert!(sparse_line_search_references(&p,&a,&p.rhs,&bad,&[0.],Default::default()).is_err());
            assert!(sparse_line_search_references(&p,&a,&p.rhs,&[0.],&bad,Default::default()).is_err());
        }
        let large=crate::sparse::CscMatrix::new(1,vec![0,1],vec![0],vec![f64::MAX]).unwrap();
        assert!(sparse_line_search_references(&p,&large,&p.rhs,&[2.],&[0.],Default::default()).is_err());
        for absolute in [0.,-1.,f64::NAN,f64::INFINITY] {
            let options=NewtonOptions{current_absolute_tolerance:absolute,..Default::default()};
            assert!(sparse_line_search_references(&p,&a,&p.rhs,&[0.],&[0.],options).is_err());
        }
    }
    #[test]
    fn sparse_row_floors_distinguish_current_and_voltage_equations() {
        let p=crate::compile::compile(&crate::netlist::parse(
            "* SI floors\nV1 x 0 0\nR1 x 0 1k\n.end").unwrap()).unwrap();
        let a=crate::sparse::CscMatrix::from_dense(&p.conductance).unwrap();
        let options=NewtonOptions{current_absolute_tolerance:1e-12,
            voltage_absolute_tolerance:1e-3,..Default::default()};
        let reference=sparse_line_search_references(&p,&a,&p.rhs,&[0.;2],&[0.;2],options).unwrap();
        assert_eq!(reference,vec![1e-12,1e-3]); // KCL is A; source constraint is V.
    }
    #[test]
    fn only_unsupported_uses_same_provider_dense_fallback() {
        struct Provider { unsupported:bool,dense_calls:std::sync::atomic::AtomicUsize }
        impl LinearSolver for Provider {
            fn name(&self)->&'static str{"test_selected_provider"}
            fn solve(&self,a:&Matrix,b:&[f64])->SimResult<Vec<f64>> {
                self.dense_calls.fetch_add(1,std::sync::atomic::Ordering::Relaxed);Ok(vec![b[0]/a.at(0,0)])
            }
            fn solve_csc(&self,_:&crate::sparse::CscMatrix,_:&[f64])->SimResult<Vec<f64>> {
                Err(SimError::new(if self.unsupported {ErrorCode::Unsupported}else{ErrorCode::NumericalFailure},"test failure"))
            }
        }
        let a=crate::sparse::CscMatrix::new(1,vec![0,1],vec![0],vec![2.]).unwrap();
        for unsupported in [false,true] {
            let provider=Provider{unsupported,dense_calls:std::sync::atomic::AtomicUsize::new(0)};
            let result=solve_newton_csc(&provider,&a,&[6.]);
            assert_eq!(provider.dense_calls.load(std::sync::atomic::Ordering::Relaxed),usize::from(unsupported));
            if unsupported{assert_eq!(result.unwrap(),vec![3.]);}
            else{assert_eq!(result.unwrap_err().code,ErrorCode::NumericalFailure);}
        }
    }
}

#[cfg(test)]
mod critical_forward_recovery_contracts {
    use super::*;
    #[test]
    fn subcritical_forward_prediction_does_not_throttle_voltage_constraint_recovery() {
        let p=crate::compile::compile(&crate::netlist::parse(
            "* PN startup\nV1 s 0 3\nR1 s x 1k\nD1 x 0 1e-16 25m\n.end").unwrap()).unwrap();
        let initial=[0.;3];let direction=[3.,0.6,-0.0024];
        // At 0.6 V this junction carries about 2.65 uA. Its critical voltage
        // is about 0.820 V; no exponential-growth limiter is needed yet.
        let (recovery,damped)=limited_candidate_with_profile(&p,&initial,&direction,1.,true,RecoveryProfile::PnCriticalToleranceBand);
        assert_eq!(recovery,direction);assert!(!damped);
        // Once voltage constraints are feasible, retain the earlier thermal
        // limiter; startup recovery must not silently change a latch basin.
        let (steady,damped)=limited_candidate_with_profile(&p,&initial,&direction,1.,false,RecoveryProfile::PnCriticalToleranceBand);
        assert!(damped);assert!((steady[1]-0.05).abs()<1e-15);
    }
    #[test]
    fn critical_voltage_is_finite_across_saturation_scales() {
        let profile=|saturation_amps,thermal_volts|crate::model::DiodeProfile::Shockley(
            crate::model::DiodeModel{saturation_amps,thermal_volts});
        let knee=profile(1e-16,0.025).forward_critical_volts().unwrap();
        assert!((0.820..0.821).contains(&knee));
        assert!((0.589..0.591).contains(&profile(1e-12,0.025).forward_critical_volts().unwrap()));
        assert!(profile(1e-300,0.025).forward_critical_volts().unwrap().is_finite());
        assert!(profile(1.,0.025).forward_critical_volts().is_none());
        assert!(profile(1e-300,f64::MAX).forward_critical_volts().is_none());
    }
    proptest::proptest! {
        #![proptest_config(proptest::test_runner::Config {
            cases:128,failure_persistence:None,..Default::default()
        })]
        #[test]
        fn startup_forward_steps_keep_direction_and_exponential_domain(
            old_units in -100_f64..100.,change_units in 0_f64..1000.,alpha in 0_f64..1.,
            vt in 0.01_f64..0.05,exponent in -300_i32..-10
        ) {
            let p=crate::compile::compile(&crate::circuit::Circuit {
                nodes:vec!["0".into(),"x".into()],elements:vec![crate::circuit::Element::Diode {
                    id:"D".into(),p:crate::ids::NodeId(1),n:crate::ids::NodeId(0),
                    saturation_amps:10_f64.powi(exponent),thermal_volts:vt,
                }],
            }).unwrap();
            let old=old_units*vt;let change=change_units*vt;
            let (x,_)=limited_candidate_with_profile(&p,&[old],&[change],alpha,true,RecoveryProfile::PnCriticalToleranceBand);
            proptest::prop_assert!(x[0].is_finite());
            proptest::prop_assert!(x[0]>=old-1e-14);
            proptest::prop_assert!(x[0]<=old+alpha*change+1e-14);
            proptest::prop_assert!(x[0]<=700.*vt+1e-14);
        }
    }
}

#[cfg(test)]
mod feasibility_band_contracts {
    use super::*;
    fn plan()->CompiledCircuit {
        crate::compile::compile(&crate::netlist::parse("* feasible SI bands\nV1 x 0 3\nR1 x 0 1k\n.end").unwrap()).unwrap()
    }
    #[test]
    fn acceptable_current_rows_must_not_block_improving_a_voltage_constraint() {
        // Both KCL values already meet the unchanged 1pA physical threshold.
        // The remaining linear voltage deficit is halved. Comparing raw
        // normalized currents (0.8 -> 0.9) incorrectly rejects that progress.
        let weights=[1e-12,3.];
        let p=plan();let options=NewtonOptions::default();
        let before=line_search_deficit_norm(&p,&[8e-13,1e-3],&p.rhs,&weights,options).unwrap();
        let after=line_search_deficit_norm(&p,&[9e-13,5e-4],&p.rhs,&weights,options).unwrap();
        assert!(after<before,"physically acceptable KCL must not require sub-tolerance progress");
        assert!((before-(1e-3-4e-9)/3.).abs()<1e-18);
        assert!((after-(5e-4-4e-9)/3.).abs()<1e-18);
    }
    #[test]
    fn deficit_keeps_dimensional_boundaries_signs_and_finite_failures() {
        let p=plan();let options=NewtonOptions{relative_tolerance:1e-300,
            current_absolute_tolerance:1e-12,voltage_absolute_tolerance:1e-3,..Default::default()};
        let weights=[1e-12,1e-3];let rhs=[0.,0.];
        for sign in [-1.,1.] {
            assert_eq!(line_search_deficit_norm(&p,&[sign*1e-12,sign*1e-3],&rhs,&weights,options).unwrap(),0.);
            assert!(line_search_deficit_norm(&p,&[sign*1e-12_f64.next_up(),0.],&rhs,&weights,options).unwrap()>0.);
            assert!(line_search_deficit_norm(&p,&[0.,sign*1e-3_f64.next_up()],&rhs,&weights,options).unwrap()>0.);
        }
        for bad in [f64::NAN,f64::INFINITY] {
            assert!(line_search_deficit_norm(&p,&[bad,0.],&rhs,&weights,options).is_err());
            assert!(line_search_deficit_norm(&p,&rhs,&[bad,0.],&weights,options).is_err());
            assert!(line_search_deficit_norm(&p,&rhs,&rhs,&[bad,1.],options).is_err());
        }
        assert!(line_search_deficit_norm(&p,&[],&rhs,&weights,options).is_err());
        assert!(line_search_deficit_norm(&p,&rhs,&[],&weights,options).is_err());
        assert!(line_search_deficit_norm(&p,&rhs,&rhs,&[],options).is_err());
    }
    #[test]
    fn recovery_profile_preserves_legacy_wire_and_requires_explicit_selection() {
        let p=plan();let conservative=NewtonOptions::default();
        let mut wire=serde_json::to_value(conservative).unwrap();
        assert!(wire.get("recovery_profile").is_none());
        let roundtrip:NewtonOptions=serde_json::from_value(wire.clone()).unwrap();
        assert_eq!(roundtrip.recovery_profile,RecoveryProfile::Conservative);
        let band=NewtonOptions{recovery_profile:RecoveryProfile::PnCriticalToleranceBand,..conservative};
        let weights=[1e-12,3.];let residual=[8e-13,1e-3];
        assert_eq!(recovery_merit(&p,&residual,&p.rhs,&weights,conservative).unwrap(),0.8);
        assert!(recovery_merit(&p,&residual,&p.rhs,&weights,band).unwrap()<0.001);
        assert_eq!(band.max_iterations,conservative.max_iterations);
        assert_eq!(band.current_absolute_tolerance,conservative.current_absolute_tolerance);
        for invalid in [serde_json::json!("unknown"),serde_json::json!(true),serde_json::json!(42)] {
            wire["recovery_profile"]=invalid;
            assert!(serde_json::from_value::<NewtonOptions>(wire.clone()).is_err());
        }
    }
}
