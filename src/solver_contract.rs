//! Backend-neutral canonical systems and independent numerical acceptance.
//! Analyses and prepared providers share these checks without depending on DC policy.

use crate::{
    error::{ErrorCode, SimError, SimResult},
    linalg::BackendCapabilities,
    sparse::{CscMatrix, CscPattern},
};
use num_complex::Complex64;

/// Real values in the exact deterministic slot order of a CSC pattern.
#[derive(Debug, Clone)]
pub struct SparseRealSystem {
    pattern: CscPattern,
    values: Vec<f64>,
}
impl SparseRealSystem {
    /// Creates a finite real sparse system without exposing a vendor matrix type.
    pub fn new(pattern: CscPattern, values: Vec<f64>) -> SimResult<Self> {
        if values.len() != pattern.nnz() || values.iter().any(|value| !value.is_finite()) {
            return Err(SimError::invalid(
                "sparse real values do not match the pattern",
            ));
        }
        Ok(Self { pattern, values })
    }
    /// Canonical structural identity supplied to backend analysis.
    pub fn pattern(&self) -> &CscPattern {
        &self.pattern
    }
    /// Finite values ordered by `pattern().slots()`.
    pub fn values(&self) -> &[f64] {
        &self.values
    }
    /// Validates a right-hand side without allocating adapter-specific buffers.
    pub fn validate_rhs(&self, rhs: &[f64]) -> SimResult<()> {
        if rhs.len() != self.pattern.dimension() || rhs.iter().any(|value| !value.is_finite()) {
            return Err(SimError::invalid("invalid sparse real right-hand side"));
        }
        Ok(())
    }
}

/// Complex values in the exact deterministic slot order of a CSC pattern.
#[derive(Debug, Clone)]
pub struct SparseComplexSystem {
    pattern: CscPattern,
    values: Vec<Complex64>,
}
impl SparseComplexSystem {
    /// Assemble G+j*scale*Q directly over canonical compiler patterns. Signed
    /// flux rows are preserved; no dense matrix or vendor layout is involved.
    pub fn from_real_parts(real: &CscMatrix, imaginary: &CscMatrix, scale: f64) -> SimResult<Self> {
        if !scale.is_finite() {
            return Err(SimError::invalid("nonfinite sparse imaginary scale"));
        }
        let pattern = real.pattern().union(imaginary.pattern())?;
        let values = pattern
            .slots()
            .map(|(row, column)| {
                Complex64::new(
                    real.coefficient(row, column),
                    scale * imaginary.coefficient(row, column),
                )
            })
            .collect();
        Self::new(pattern, values)
    }
    /// Creates a finite complex sparse system with the same structural contract as real solves.
    pub fn new(pattern: CscPattern, values: Vec<Complex64>) -> SimResult<Self> {
        if values.len() != pattern.nnz()
            || values
                .iter()
                .any(|value| !value.re.is_finite() || !value.im.is_finite())
        {
            return Err(SimError::invalid(
                "sparse complex values do not match the pattern",
            ));
        }
        Ok(Self { pattern, values })
    }
    /// Canonical structural identity supplied to backend analysis.
    pub fn pattern(&self) -> &CscPattern {
        &self.pattern
    }
    /// Finite complex values ordered by `pattern().slots()`.
    pub fn values(&self) -> &[Complex64] {
        &self.values
    }
    /// Validates a real excitation vector for the current AC contract.
    pub fn validate_rhs(&self, rhs: &[f64]) -> SimResult<()> {
        if rhs.len() != self.pattern.dimension() || rhs.iter().any(|value| !value.is_finite()) {
            return Err(SimError::invalid("invalid sparse complex right-hand side"));
        }
        Ok(())
    }

    /// Validate a genuine complex excitation before any adapter indexing.
    pub fn validate_complex_rhs(&self, rhs: &[Complex64]) -> SimResult<()> {
        if rhs.len() != self.pattern.dimension()
            || rhs
                .iter()
                .any(|value| !value.re.is_finite() || !value.im.is_finite())
        {
            return Err(SimError::invalid("invalid sparse complex excitation"));
        }
        Ok(())
    }
}

/// Narrow adapter contract shared by sparse CPU, SIMD and accelerator experiments.
///
/// Implementations own all layout conversion, factor lifetime, device placement
/// and vendor/native handles. Unsupported operations must return `Unsupported`
/// rather than silently routing through a different provider.
pub trait SparseLinearBackend {
    /// Declares placement, precision and operation support without exposing handles.
    fn sparse_capabilities(&self) -> BackendCapabilities;
    /// Solves one validated real sparse system.
    fn solve_sparse_real(&self, system: &SparseRealSystem, rhs: &[f64]) -> SimResult<Vec<f64>>;
    /// Solves one validated complex sparse system with a real excitation vector.
    fn solve_sparse_complex(
        &self,
        system: &SparseComplexSystem,
        rhs: &[f64],
    ) -> SimResult<Vec<Complex64>>;
    /// Genuine complex RHS, retaining a validated compatibility implementation
    /// for adapters that only implement the historical real-excitation method.
    fn solve_sparse_complex_rhs(
        &self,
        system: &SparseComplexSystem,
        rhs: &[Complex64],
    ) -> SimResult<Vec<Complex64>> {
        system.validate_complex_rhs(rhs)?;
        crate::linalg::complex_rhs_via_real(system.pattern().dimension(), rhs, |part| {
            self.solve_sparse_complex(system, part)
        })
    }
}

/// Componentwise CSC backward error, independent of factorization or analysis.
/// Reject nonfinite accumulation and errors above the shared 1e-10 policy.
pub fn verify_csc_solution(
    matrix: &crate::sparse::CscMatrix,
    rhs: &[f64],
    values: &[f64],
) -> SimResult<f64> {
    if rhs.len() != matrix.dimension() || rhs.iter().any(|value| !value.is_finite()) {
        return Err(SimError::invalid("invalid sparse real excitation"));
    }
    if values.len() != matrix.dimension() || values.iter().any(|value| !value.is_finite()) {
        return Err(SimError::new(
            ErrorCode::NumericalFailure,
            "invalid sparse real solution",
        ));
    }
    let mut sums = vec![0.; matrix.dimension()];
    let mut scales: Vec<_> = rhs.iter().map(|value| value.abs()).collect();
    for (row, column, coefficient) in matrix.entries() {
        let product = coefficient * values[column];
        sums[row] += product;
        scales[row] += product.abs();
    }
    let mut worst = 0_f64;
    for row in 0..matrix.dimension() {
        let error = (sums[row] - rhs[row]).abs() / scales[row].max(f64::MIN_POSITIVE);
        if !scales[row].is_finite() || !error.is_finite() || error > 1e-10 {
            return Err(SimError::new(
                ErrorCode::NumericalFailure,
                "sparse real residual failed",
            ));
        }
        worst = worst.max(error);
    }
    Ok(worst)
}

/// Componentwise complex CSC backward error, before applying an acceptance
/// threshold. Finite scores greater than the policy limit remain visible for
/// bounded factor-internal refinement; this is not an acceptance verdict.
pub fn complex_backward_error(
    system: &SparseComplexSystem,
    rhs: &[Complex64],
    values: &[Complex64],
) -> SimResult<f64> {
    system.validate_complex_rhs(rhs)?;
    let n = system.pattern().dimension();
    crate::linalg::validate_complex_solution(n, values)?;
    let mut sums = vec![Complex64::new(0., 0.); n];
    let mut scales: Vec<_> = rhs.iter().map(|v| v.norm()).collect();
    for ((row, column), coefficient) in system.pattern().slots().zip(system.values()) {
        let term = *coefficient * values[column];
        sums[row] += term;
        scales[row] += term.norm();
    }
    let mut worst = 0_f64;
    for row in 0..n {
        let relative = (sums[row] - rhs[row]).norm() / scales[row].max(f64::MIN_POSITIVE);
        if !scales[row].is_finite() || !relative.is_finite() {
            return Err(SimError::new(
                ErrorCode::NumericalFailure,
                "AC residual failed",
            ));
        }
        if relative>1e-10 {
            tracing::debug!(row,relative,scale=scales[row],residual_real=(sums[row]-rhs[row]).re,
                residual_imag=(sums[row]-rhs[row]).im,"complex_componentwise_residual_exceeded");
        }
        worst = worst.max(relative);
    }
    Ok(worst)
}

/// Independently accept complex CSC solutions under the unchanged 1e-10
/// componentwise policy. The AC public entry point forwards here for compatibility.
pub fn verify_complex_solution(
    system: &SparseComplexSystem,
    rhs: &[Complex64],
    values: &[Complex64],
) -> SimResult<f64> {
    let error = complex_backward_error(system, rhs, values)?;
    if error > 1e-10 {
        return Err(SimError::new(
            ErrorCode::NumericalFailure,
            "AC residual failed",
        ));
    }
    Ok(error)
}

const MAX_COMPLEX_CORRECTIONS: usize = 3;
/// The sparse factor is reused for a bounded number of same-precision corrections.
/// Very small branch currents can lose relative accuracy beside large currents;
/// correct their actual residuals rather than relaxing componentwise acceptance.
/// These are provider-internal factor solves, not new logical AC point solves.
pub(crate) fn refine_complex_solution(
    system: &SparseComplexSystem,
    rhs: &[num_complex::Complex64],
    mut values: Vec<num_complex::Complex64>,
    mut solve_correction: impl FnMut(
        &[num_complex::Complex64],
    ) -> SimResult<Vec<num_complex::Complex64>>,
) -> SimResult<Vec<num_complex::Complex64>> {
    polish_homogeneous_rows(system,rhs,&mut values)?;
    let mut best_error = crate::solver_contract::complex_backward_error(system, rhs, &values)?;
    for attempt in 0..MAX_COMPLEX_CORRECTIONS {
        if best_error <= 1e-10 {
            return Ok(values);
        }
        let mut residual = rhs.to_vec();
        for ((row, column), coefficient) in system.pattern().slots().zip(system.values()) {
            residual[row] -= *coefficient * values[column];
        }
        let correction = solve_correction(&residual)?;
        crate::linalg::validate_complex_solution(system.pattern().dimension(), &correction)?;
        let mut candidate: Vec<_> = values
            .iter()
            .zip(correction)
            .map(|(value, delta)| *value + delta)
            .collect();
        polish_homogeneous_rows(system,rhs,&mut candidate)?;
        let error = match crate::solver_contract::complex_backward_error(system, rhs, &candidate) {
            Ok(error) => error,
            Err(_) => break,
        };
        tracing::debug!(attempt,error,previous_error=best_error,"complex_factor_refinement");
        if error > best_error {
            break;
        }
        values = candidate;
        best_error = error;
    }
    crate::solver_contract::verify_complex_solution(system, rhs, &values)?;
    Ok(values)
}

/// Re-evaluate a homogeneous row for its dominant unknown when every other
/// coefficient is at most one epsilon of that coefficient. Reverse-junction
/// current sensors can have unit branch coefficients beside 1e-200 conductance;
/// factor corrections then stagnate above the actual tiny current. ALL other
/// products are retained, never treated as zero. This is one bounded row sweep,
/// followed by unchanged independent verification of EVERY equation. For a
/// true singleton the same algebraic consequence sets its unknown to exact zero.
pub(crate) fn polish_homogeneous_rows(system:&SparseComplexSystem,rhs:&[num_complex::Complex64],values:&mut [num_complex::Complex64])->SimResult<()> {
    system.validate_complex_rhs(rhs)?;
    let n=system.pattern().dimension();
    crate::linalg::validate_complex_solution(n,values)?;
    let zero=num_complex::Complex64::new(0.,0.);
    let magnitude=|c:num_complex::Complex64|c.re.abs().max(c.im.abs());
    let mut dominant:Vec<Option<(usize,num_complex::Complex64)>>=vec![None;n];
    for ((row,column),coefficient) in system.pattern().slots().zip(system.values()) {
        if *coefficient!=zero && dominant[row].is_none_or(|(_,previous)|magnitude(*coefficient)>magnitude(previous)) {
            dominant[row]=Some((column,*coefficient));
        }
    }
    let mut other_max=vec![0_f64;n];
    for ((row,column),coefficient) in system.pattern().slots().zip(system.values()) {
        if dominant[row].is_some_and(|(target,_)|target!=column){other_max[row]=other_max[row].max(magnitude(*coefficient));}
    }
    let eligible:Vec<_>=(0..n).map(|row|rhs[row]==zero && dominant[row].is_some_and(|(_,a)|other_max[row]<=magnitude(a)*f64::EPSILON)).collect();
    let mut rest=vec![zero;n];
    for ((row,column),coefficient) in system.pattern().slots().zip(system.values()) {
        if eligible[row] && dominant[row].is_some_and(|(target,_)|target!=column){rest[row]+=*coefficient*values[column];}
    }
    for row in 0..n {
        if eligible[row] {
            if let Some((column,a))=dominant[row] {
                // Generic Complex division squares the divisor. Normalize it
                // first so a finite tiny/huge coefficient cannot create 0/0
                // or an infinite denominator. A singleton needs no division.
                let scale=magnitude(a);
                let corrected=if rest[row]==zero {zero}else{(-rest[row]/scale)/(a/scale)};
                if !corrected.re.is_finite() || !corrected.im.is_finite(){
                    tracing::debug!(row,column,"homogeneous_row_polish_unavailable");
                    continue; // Optional correction; unchanged full verification remains authoritative.
                }
                if values[column]!=corrected {
                    tracing::debug!(row,column,real=values[column].re,imag=values[column].im,
                        corrected_real=corrected.re,corrected_imag=corrected.im,"complex_homogeneous_row_polished");
                    values[column]=corrected;
                }
            }
        }
    }
    Ok(())
}

#[cfg(test)]
mod complex_recovery_contracts {
    use super::*;
    fn system(n:usize, entries:&[(usize,usize,Complex64)])->SparseComplexSystem{
        let mut re=crate::linalg::Matrix::zeros(n).unwrap();let mut im=re.clone();
        for &(r,c,v) in entries {re.values[r*n+c]=v.re;im.values[r*n+c]=v.im;}
        SparseComplexSystem::from_real_parts(&CscMatrix::from_dense(&re).unwrap(),&CscMatrix::from_dense(&im).unwrap(),1.).unwrap()
    }
    #[test]
    fn homogeneous_polish_retains_weak_terms_and_scaled_complex_coefficients(){
        for scale in [1e-300,1.,1e300] {
            let s=system(2,&[(0,0,Complex64::new(scale,scale)),(1,1,Complex64::new(1.,0.))]);
            let mut values=vec![Complex64::new(0.25,-0.5),Complex64::new(2.,0.)];
            polish_homogeneous_rows(&s,&[Complex64::new(0.,0.),Complex64::new(2.,0.)],&mut values).unwrap();
            assert_eq!(values[0],Complex64::new(0.,0.));
        }
        // Nonzero weak products exercise normalized complex division at scales
        // where squaring the raw divisor would overflow or underflow.
        for scale in [1e-200,1e200] {
            let s=system(2,&[(0,0,Complex64::new(scale,scale)),(0,1,Complex64::new(scale*1e-20,0.)),(1,1,Complex64::new(1.,0.))]);
            let rhs=[Complex64::new(0.,0.),Complex64::new(1.,0.)];
            let mut values=vec![Complex64::new(0.,0.),Complex64::new(1.,0.)];
            polish_homogeneous_rows(&s,&rhs,&mut values).unwrap();
            assert!((values[0].re+5e-21).abs()<1e-35);
            assert!((values[0].im-5e-21).abs()<1e-35);
            assert!(verify_complex_solution(&s,&rhs,&values).is_ok());
        }
        let s=system(2,&[(0,0,Complex64::new(1.,1.)),(0,1,Complex64::new(1e-200,0.)),(1,1,Complex64::new(1.,0.))]);
        let rhs=[Complex64::new(0.,0.),Complex64::new(1.,0.)];let mut values=vec![Complex64::new(0.,0.),Complex64::new(1.,0.)];
        polish_homogeneous_rows(&s,&rhs,&mut values).unwrap();
        assert_eq!(values[0],Complex64::new(-5e-201,5e-201));
        assert!(verify_complex_solution(&s,&rhs,&values).is_ok());
    }
    #[test]
    fn nonzero_rhs_is_never_polished_to_zero_and_bad_corrections_are_bounded(){
        let s=system(1,&[(0,0,Complex64::new(1.,0.))]);let rhs=[Complex64::new(1e-200,-2e-200)];
        let mut values=vec![Complex64::new(0.,0.)];polish_homogeneous_rows(&s,&rhs,&mut values).unwrap();
        assert_eq!(values[0],Complex64::new(0.,0.));assert!(verify_complex_solution(&s,&rhs,&values).is_err());
        let mut calls=0;let result=refine_complex_solution(&s,&rhs,values,|_|{calls+=1;Ok(vec![Complex64::new(0.,0.)])});
        assert!(result.is_err());assert_eq!(calls,3);
        let mut calls=0;assert!(refine_complex_solution(&s,&rhs,vec![Complex64::new(0.,0.)],|_|{calls+=1;Ok(vec![Complex64::new(f64::NAN,0.)])}).is_err());assert_eq!(calls,1);
        assert!(refine_complex_solution(&s,&rhs,vec![],|_|panic!("invalid input must not reach factor")).is_err());
    }
    proptest::proptest! {
        #![proptest_config(proptest::test_runner::Config::with_cases(64))]
        #[test]
        fn weak_coefficients_remain_observable(exponent in -250i32..-20){
            let weak=10f64.powi(exponent);let s=system(2,&[(0,0,Complex64::new(1.,0.)),(0,1,Complex64::new(weak,0.)),(1,1,Complex64::new(1.,0.))]);let rhs=[Complex64::new(0.,0.),Complex64::new(1.,0.)];let mut v=vec![Complex64::new(0.,0.),Complex64::new(1.,0.)];polish_homogeneous_rows(&s,&rhs,&mut v).unwrap();proptest::prop_assert_eq!(v[0].re,-weak);proptest::prop_assert!(verify_complex_solution(&s,&rhs,&v).is_ok());
        }
    }
}
