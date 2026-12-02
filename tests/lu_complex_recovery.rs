use circuit_simulator::{
    backend::DenseLu,
    linalg::{LinearSolver, Matrix},
    solver_contract::{SparseComplexSystem, verify_complex_solution},
    sparse::CscMatrix,
};
use num_complex::Complex64 as C;
fn system() -> (Matrix, Matrix, Vec<C>) {
    let raw: serde_json::Value =
        serde_json::from_str(include_str!("fixtures/vbic-lu-complex-system.json")).unwrap();
    let n = raw["n"].as_u64().unwrap() as usize;
    let mut re = Matrix::zeros(n).unwrap();
    let mut im = re.clone();
    for e in raw["entries"].as_array().unwrap() {
        let i = e[0].as_u64().unwrap() as usize * n + e[1].as_u64().unwrap() as usize;
        re.values[i] = e[2].as_f64().unwrap();
        im.values[i] = e[3].as_f64().unwrap();
    }
    let rhs = raw["rhs"]
        .as_array()
        .unwrap()
        .iter()
        .map(|v| C::new(v[0].as_f64().unwrap(), v[1].as_f64().unwrap()))
        .collect();
    (re, im, rhs)
}
#[test]
fn actual_original_zero_ac_source_constraint_must_survive_lu_roundoff() {
    let (re, im, rhs) = system();
    let values = DenseLu.solve_complex_rhs(&re, &im, &rhs).unwrap();
    let s = SparseComplexSystem::from_real_parts(
        &CscMatrix::from_dense(&re).unwrap(),
        &CscMatrix::from_dense(&im).unwrap(),
        1.,
    )
    .unwrap();
    assert!(
        verify_complex_solution(&s, &rhs, &values).is_ok(),
        "LU must satisfy every original componentwise row without loosening its bound"
    );
    assert_eq!(values[0], C::new(0., 0.));
}
#[test]
fn nonzero_source_and_exact_equality_rows_preserve_complex_physics() {
    let mut re = Matrix::zeros(2).unwrap();
    re.values = vec![1., -1., 0., 1.];
    let im = Matrix::zeros(2).unwrap();
    for amplitude in [1e-200, 1., 1e200] {
        let rhs = [C::new(0., 0.), C::new(amplitude, -amplitude)];
        let x = DenseLu.solve_complex_rhs(&re, &im, &rhs).unwrap();
        assert_eq!(x[0], rhs[1]);
        assert_eq!(x[1], rhs[1]);
    }
}
#[test]
fn singular_nonfinite_and_dimension_mismatches_refuse() {
    let re = Matrix::zeros(1).unwrap();
    let im = re.clone();
    assert!(
        DenseLu
            .solve_complex_rhs(&re, &im, &[C::new(1., 0.)])
            .is_err()
    );
    assert!(
        DenseLu
            .solve_complex_rhs(&re, &im, &[C::new(f64::NAN, 0.)])
            .is_err()
    );
    assert!(DenseLu.solve_complex_rhs(&re, &im, &[]).is_err());
}
