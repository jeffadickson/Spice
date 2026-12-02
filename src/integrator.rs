use crate::{
    compile::CompiledCircuit,
    configured::Method,
    dc::{solve_csc_verified, verify_csc_solution},
    error::{ErrorCode, SimError, SimResult},
    linalg::{LinearSolver, PreparedReal, PreparedSparseReal},
};
use std::collections::VecDeque;
pub(crate) struct RhsPair<'a> {
    pub previous: &'a [f64],
    pub current: &'a [f64],
}
enum Factors {
    Sparse(PreparedSparseReal),
    Reference(PreparedReal),
}
impl Factors {
    fn solve(&self, rhs: &[f64]) -> SimResult<Vec<f64>> {
        match self {
            Self::Sparse(session) => session.solve(rhs),
            Self::Reference(session) => session.solve(rhs),
        }
    }
}
/// Cache scope is one immutable plan/method; keys are exact step-size bits.
/// Two owned numeric systems are retained; a changing excitation never changes factors.
pub(crate) struct Stepper<'a> {
    plan: &'a CompiledCircuit,
    solver: &'a dyn LinearSolver,
    method: Method,
    cache: VecDeque<(u64, Factors)>,
    pub prepared_factors: usize,
    pub prepared_reuses: usize,
    pub solve_calls: usize,
    // Qualified adapters opt into a bounded same-provider recovery. Count
    // attempts across rejected trials through the caller-owned request cell.
    absolute_recovery_count: Option<&'a std::cell::Cell<usize>>,
    // RC also rechecks the recovered candidate in increment coordinates.
    verify_recovered_increment: bool,
}
impl<'a> Stepper<'a> {
    pub fn new(plan: &'a CompiledCircuit, solver: &'a dyn LinearSolver, method: Method) -> Self {
        Self {
            plan,
            solver,
            method,
            cache: VecDeque::new(),
            prepared_factors: 0,
            prepared_reuses: 0,
            solve_calls: 0,
            absolute_recovery_count: None,
            verify_recovered_increment: false,
        }
    }
    pub(crate) fn with_absolute_recovery(mut self,count:&'a std::cell::Cell<usize>)->Self {
        self.absolute_recovery_count=Some(count);
        self.verify_recovered_increment=false;
        self
    }
    /// Enable only for the configured OP-initialized linear RC topology.
    /// A retry must satisfy the original equations AND reconstructed increments.
    pub(crate) fn with_rc_absolute_recovery(mut self,count:&'a std::cell::Cell<usize>)->Self {
        self.absolute_recovery_count=Some(count);
        self.verify_recovered_increment=true;
        self
    }
    pub fn advance(&mut self, old: &[f64], h: f64, rhs: RhsPair<'_>) -> SimResult<Vec<f64>> {
        let system = crate::linear_dynamic::assemble(
            self.plan,
            self.method,
            old,
            h,
            rhs.previous,
            rhs.current,
        )?;
        let matrix = &system.matrix;
        // Solving for dx avoids manufacturing capacitor current by rounding a
        // large DC voltage through alpha*Q history at a tiny startup step.
        // Keep both increment and original absolute equation verification;
        // the independent element audit remains the final physical gate.
        // Capacitive bias cancellation is qualified here. Flux/coupled-winding
        // profiles retain their existing absolute solve; a tiny increment RHS
        // can otherwise demand a different residual scale for those rows.
        let use_increment=self.plan.circuit.elements.iter().any(|e|matches!(e,crate::circuit::Element::Capacitor{..}))
            && !self.plan.circuit.elements.iter().any(|e|matches!(e,crate::circuit::Element::Inductor{..}|crate::circuit::Element::MutualInductance{..}));
        let increment=if use_increment{crate::linear_dynamic::increment_rhs(self.plan,self.method,old,rhs.previous,rhs.current)?}else{system.rhs.clone()};
        let b = &increment;
        let recovery_count=self.absolute_recovery_count;
        let recovery_solver=self.solver;
        let verify_recovered_increment=self.verify_recovered_increment;
        let finish=|delta:Vec<f64>|->SimResult<(Vec<f64>,f64)>{
            verify_csc_solution(matrix,b,&delta)?;
            let values:Vec<_>=if use_increment{old.iter().zip(delta).map(|(before,change)|before+change).collect()}else{delta};
            match verify_csc_solution(matrix,&system.rhs,&values) {
                Ok(error)=>Ok((values,error)),
                Err(original_error) if use_increment&&recovery_count.is_some()=>{
                    // Near a small nonzero imposed voltage, old+dx can lose
                    // relative bits although the increment solve is verified.
                    // Retry the ORIGINAL absolute equations once on the SAME
                    // provider. Corrupt increments fail the preceding guard;
                    // every original row and the independent physics still apply.
                    let count=recovery_count.unwrap();count.set(count.get()+1);
                    if verify_recovered_increment {
                        tracing::debug!(step_s=h,reason=%original_error,"linear_rc_absolute_equation_recovery");
                    } else {
                        tracing::debug!(step_s=h,reason=%original_error,"line_absolute_equation_recovery");
                    }
                    let recovered=solve_csc_verified(matrix,&system.rhs,recovery_solver)?;
                    if verify_recovered_increment {
                        let change:Vec<_>=recovered.0.iter().zip(old).map(|(after,before)|after-before).collect();
                        // An absolute row can have a much larger history scale
                        // than its increment. Do not let that hide a bad retry.
                        // Unrepresentable recovered increments refuse honestly.
                        verify_csc_solution(matrix,b,&change)?;
                    }
                    Ok(recovered)
                }
                Err(error)=>Err(error),
            }
        };
        self.solve_calls += 1;
        let key = h.to_bits();
        if let Some(index) = self.cache.iter().position(|(k, _)| *k == key) {
            self.prepared_reuses += 1;
            let (values,backward_error) = finish(self.cache[index].1.solve(b)?)?;
            tracing::debug!(
                step_s = h,
                backward_error,
                prepared_reuses = self.prepared_reuses,
                "linear_transient_factor_reused"
            );
            return Ok(values);
        }
        let factors = match self.solver.prepare_csc(matrix) {
            Ok(Some(session)) => {
                if session.matrix().pattern() != matrix.pattern()
                    || session.matrix().values() != matrix.values()
                {
                    return Err(SimError::new(
                        ErrorCode::NumericalFailure,
                        "prepared CSC identity mismatch",
                    ));
                }
                Factors::Sparse(session)
            }
            Ok(None) => return Ok(finish(solve_csc_verified(matrix, b, self.solver)?.0)?.0),
            Err(error) if error.code == ErrorCode::Unsupported => {
                // Preparation can be unavailable while direct uncached CSC is
                // supported. Only its explicit Unsupported permits dense reference work.
                match self.solver.solve_csc(matrix, b) {
                    Ok(values) => {
                        return Ok(finish(values)?.0);
                    }
                    Err(error) if error.code == ErrorCode::Unsupported => {}
                    Err(error) => return Err(error),
                }
                let dense = matrix.to_dense()?;
                let Some(session) = self.solver.prepare(&dense)? else {
                    let values = self.solver.solve(&dense, b)?;
                    return Ok(finish(values)?.0);
                };
                if session.matrix().n != dense.n || session.matrix().values != dense.values {
                    return Err(SimError::new(
                        ErrorCode::NumericalFailure,
                        "prepared reference identity mismatch",
                    ));
                }
                Factors::Reference(session)
            }
            Err(error) => return Err(error),
        };
        self.prepared_factors += 1;
        let (values,backward_error) = finish(factors.solve(b)?)?;
        self.cache.push_front((key, factors));
        if self.cache.len() > 2 {
            if let Some((evicted, _)) = self.cache.pop_back() {
                tracing::debug!(
                    step_s = f64::from_bits(evicted),
                    "linear_transient_factor_evicted"
                );
            }
        }
        tracing::debug!(
            step_s = h,
            backward_error,
            prepared_factors = self.prepared_factors,
            "linear_transient_factor_prepared"
        );
        Ok(values)
    }
}

#[cfg(test)]
mod cache_contracts {
    use super::*;

    #[test]
    fn bounded_cache_reuses_exact_keys_and_refactors_after_eviction() {
        let plan = crate::compile::compile(
            &crate::netlist::parse("title\nR1 out 0 2\nC1 out 0 3\n.end").unwrap(),
        )
        .unwrap();
        let mut stepper = Stepper::new(
            &plan,
            &crate::backend_faer::FaerSparseLu,
            Method::BackwardEuler,
        );
        let mut state = vec![1.];
        let mut expected = 1.;
        for h in [0.25, 0.5, 0.25, 1., 0.5, 0.25] {
            state = stepper
                .advance(
                    &state,
                    h,
                    RhsPair {
                        previous: &[0.],
                        current: &[0.],
                    },
                )
                .unwrap();
            expected /= 1. + h / 6.;
            assert!((state[0] - expected).abs() < 1e-12);
            assert!(stepper.cache.len() <= 2);
        }
        assert_eq!(stepper.prepared_factors, 4);
        assert_eq!(stepper.prepared_reuses, 2);
        assert_eq!(stepper.solve_calls, 6);
    }

    #[test]
    fn adjacent_step_values_are_distinct_cache_identities() {
        let plan = crate::compile::compile(
            &crate::netlist::parse("title\nR1 out 0 2\nC1 out 0 3\n.end").unwrap(),
        )
        .unwrap();
        let mut stepper = Stepper::new(
            &plan,
            &crate::backend_faer::FaerSparseLu,
            Method::BackwardEuler,
        );
        let adjacent = f64::from_bits(0.25_f64.to_bits() + 1);
        for h in [0.25, adjacent, 0.25, adjacent] {
            stepper
                .advance(
                    &[1.],
                    h,
                    RhsPair {
                        previous: &[0.],
                        current: &[0.],
                    },
                )
                .unwrap();
        }
        assert_eq!(stepper.prepared_factors, 2);
        assert_eq!(stepper.prepared_reuses, 2);
    }
}

#[cfg(test)]
mod line_recovery_contracts {
 use super::*;
 struct Corrupt(std::sync::atomic::AtomicUsize);
 impl LinearSolver for Corrupt {
  fn name(&self)->&'static str {"corrupt_increment"}
  fn solve(&self,a:&crate::linalg::Matrix,_:&[f64])->SimResult<Vec<f64>> {self.0.fetch_add(1,std::sync::atomic::Ordering::Relaxed);Ok(vec![0.;a.n])}
 }
 #[test]
 fn corrupt_increment_fails_before_absolute_recovery() {
  let plan=crate::compile::compile(&crate::netlist::parse("title\nV1 in 0 1\nR1 in out 1000\nC1 out 0 1u\n.end").unwrap()).unwrap();
  let solver=Corrupt(std::sync::atomic::AtomicUsize::new(0));let recovered=std::cell::Cell::new(0);
  let mut stepper=Stepper::new(&plan,&solver,Method::BackwardEuler).with_absolute_recovery(&recovered);
  assert!(stepper.advance(&vec![0.;plan.unknown_count()],1e-3,RhsPair{previous:plan.rhs(),current:plan.rhs()}).is_err());
  assert_eq!(recovered.get(),0);assert_eq!(solver.0.load(std::sync::atomic::Ordering::Relaxed),1);
 }
 struct CorruptRecovery(std::sync::atomic::AtomicUsize);
 impl LinearSolver for CorruptRecovery {
  fn name(&self)->&'static str {"corrupt_absolute_recovery"}
  fn solve(&self,a:&crate::linalg::Matrix,b:&[f64])->SimResult<Vec<f64>> {
   if self.0.fetch_add(1,std::sync::atomic::Ordering::Relaxed)==0 {crate::backend::DenseLu.solve(a,b)}else{Ok(vec![0.;a.n])}
  }
 }
 #[test]
 fn corrupt_absolute_recovery_fails_original_equations_once() {
  let tiny=1.2246467991473532e-16;
  let plan=crate::compile::compile(&crate::netlist::parse(&format!("title\nV1 in 0 {tiny:.17e}\nR1 in out 1000\nC1 out 0 1u\n.end")).unwrap()).unwrap();
  let old_v=3.3041946175870094e-6;let old=[old_v,old_v/2.,-old_v/2000.];
  let bad=CorruptRecovery(std::sync::atomic::AtomicUsize::new(0));let count=std::cell::Cell::new(0);
  let mut stepper=Stepper::new(&plan,&bad,Method::BackwardEuler).with_absolute_recovery(&count);
  assert!(stepper.advance(&old,1e-6,RhsPair{previous:plan.rhs(),current:plan.rhs()}).is_err());
  assert_eq!(count.get(),1);assert_eq!(bad.0.load(std::sync::atomic::Ordering::Relaxed),2);
  let count=std::cell::Cell::new(0);let mut good=Stepper::new(&plan,&crate::backend::DenseLu,Method::BackwardEuler).with_absolute_recovery(&count);
  let actual=good.advance(&old,1e-6,RhsPair{previous:plan.rhs(),current:plan.rhs()}).unwrap();
  assert_eq!(count.get(),1);assert!(actual[0]>0.);assert!((actual[0]-tiny).abs()<=tiny*1e-10);
 }}

#[cfg(test)]
mod rc_recovery_increment_contract {
    use super::*;
    use std::sync::atomic::{AtomicBool,AtomicUsize,Ordering};
    struct PlausibleAbsolute {calls:AtomicUsize,absolute_passed:AtomicBool}
    impl LinearSolver for PlausibleAbsolute {
        fn name(&self)->&'static str {"absolute_passes_increment_fails"}
        fn solve(&self,a:&crate::linalg::Matrix,b:&[f64])->SimResult<Vec<f64>> {
            let mut x=crate::backend::DenseLu.solve(a,b)?;
            if self.calls.fetch_add(1,Ordering::Relaxed)==1 {
                // This perturbation satisfies the history-scaled absolute
                // backward-error bound but violates the smaller increment
                // equation. A valid original-row check cannot replace both.
                x[1]+=1e-13;x[2]+=1e-13;
                crate::dc::verify_solution(a,b,&x)?;
                self.absolute_passed.store(true,Ordering::Relaxed);
            }
            Ok(x)
        }
    }
    #[test]
    fn rc_retry_cannot_hide_a_bad_increment_behind_large_absolute_history() {
        let tiny=-2.4492935982947064e-16;
        let plan=crate::compile::compile(&crate::netlist::parse(&format!("title: recovered increment\nV1 in 0 {tiny:.17e}\nR1 in out 1\nC1 out 0 1\n.end\n")).unwrap()).unwrap();
        let old_v=-0.004429928335524895;let old=[old_v,old_v,0.];
        let solver=PlausibleAbsolute{calls:AtomicUsize::new(0),absolute_passed:AtomicBool::new(false)};
        let attempts=std::cell::Cell::new(0);
        let mut stepper=Stepper::new(&plan,&solver,Method::BackwardEuler).with_rc_absolute_recovery(&attempts);
        assert!(stepper.advance(&old,0.0007050472981602329,RhsPair{previous:plan.rhs(),current:plan.rhs()}).is_err());
        assert!(solver.absolute_passed.load(Ordering::Relaxed));
        assert_eq!(solver.calls.load(Ordering::Relaxed),2);assert_eq!(attempts.get(),1);
    }
}
