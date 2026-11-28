//! Reporting must select the requested identity and account for every point.
//! Seed manifests come from a real divider solve; inserted records deliberately
//! exercise reporting independently of measurement/numerical algorithms.
use circuit_simulator::{api, assertion::Outcome, experiment::{AssertionResult,MeasurementResult},
    sweep::{SweepPoint,assertion_summary,measurement_rows}, variation::{ScalarKind,ScalarSelection}};
use proptest::prelude::*;

fn point(index:usize,outcome:Option<Outcome>)->SweepPoint {
    let request=serde_json::from_str(include_str!("../examples/divider.json")).unwrap();
    let mut result=api::run(&request).unwrap();
    result.measurements=vec![
        MeasurementResult{id:"other".into(),signal:"v(other)".into(),unit:"V".into(),status:"available",value:Some(99.),reason:None},
        MeasurementResult{id:"wanted".into(),signal:"i(source)".into(),unit:"A".into(),status:"available",value:Some(-2.5),reason:None}];
    result.assertions=outcome.into_iter().map(|outcome|AssertionResult{
        id:"wanted".into(),measurement:"wanted".into(),outcome,reason:None}).collect();
    SweepPoint{index,selection:ScalarSelection{element_id:"R1".into(),kind:ScalarKind::Resistance,unit:"ohm",value:1000.+index as f64},
        execution:"succeeded",result:Some(result),error:None}
}

#[test]
fn measurement_identity_preserves_value_units_order_and_explicit_absence() {
    let mut points=vec![point(9,Some(Outcome::Pass)),point(4,None)];
    points[1].result=None;points[1].execution="failed";
    let rows=measurement_rows(&points,"wanted");
    assert_eq!(rows.len(),2);assert_eq!(rows[0].index,9);
    assert_eq!(rows[0].value,Some(-2.5));assert_eq!(rows[0].unit.as_deref(),Some("A"));
    assert!(rows[0].reason.is_none());
    assert_eq!(rows[1].index,4);assert!(rows[1].value.is_none());assert!(rows[1].unit.is_none());
    assert!(rows[1].reason.is_some());
    let absent=measurement_rows(&points,"absent");
    assert!(absent.iter().all(|r|r.value.is_none()&&r.unit.is_none()&&r.reason.is_some()));
}

proptest! {
    #![proptest_config(ProptestConfig::with_cases(64))]
    #[test]
    fn assertion_counts_partition_points_without_promoting_unknowns(
        passed in 1usize..9,failed in 0usize..5,unknown in 0usize..5,missing in 0usize..5) {
        let mut points=Vec::new();
        for _ in 0..passed {points.push(point(points.len(),Some(Outcome::Pass)));}
        for _ in 0..failed {points.push(point(points.len(),Some(Outcome::Fail)));}
        for _ in 0..unknown {points.push(point(points.len(),Some(Outcome::Indeterminate)));}
        for _ in 0..missing {points.push(point(points.len(),None));}
        let summary=assertion_summary(&points,"wanted");
        prop_assert_eq!((summary.pass,summary.fail,summary.indeterminate,summary.missing),(passed,failed,unknown,missing));
        prop_assert_eq!(summary.pass+summary.fail+summary.indeterminate+summary.missing,points.len());
        let absent=assertion_summary(&points,"absent");prop_assert_eq!(absent.missing,points.len());
        prop_assert_eq!(absent.pass+absent.fail+absent.indeterminate,0);
    }
}
