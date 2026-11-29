//! Independent algebraic chain values at a singular but real square-root boundary.
use circuit_simulator::{circuit::{Circuit,Element},ids::NodeId,compile::compile,expression::Expr,
 backend::DenseLu,newton::{self,NewtonOptions}};
#[test]
fn grounded_sqrt_chain_can_leave_zero_without_a_residual_descent_direction() {
 for reverse in [false,true] { for inverted in [false,true] { for negated in [false,true] {
  let mut behaviors=vec![
   Element::BehavioralVoltage{id:"root".into(),p:NodeId(if negated {0}else{2}),n:NodeId(if negated {2}else{0}),cp:NodeId(1),cn:NodeId(0),expression:Expr::Sqrt(Box::new(Expr::Input))},
   Element::BehavioralVoltage{id:"square".into(),p:NodeId(3),n:NodeId(0),cp:NodeId(2),cn:NodeId(0),expression:Expr::Multiply(Box::new(Expr::Input),Box::new(Expr::Input))},
   Element::BehavioralVoltage{id:"echo".into(),p:NodeId(4),n:NodeId(0),cp:NodeId(2),cn:NodeId(0),expression:Expr::Input}];
  if reverse {behaviors.reverse();}
  let mut elements=vec![Element::Voltage{id:"V".into(),p:NodeId(if inverted {0}else{1}),n:NodeId(if inverted {1}else{0}),volts:0.}];
  elements.extend(behaviors);
  for node in 1..=4 {elements.push(Element::Resistor{id:format!("R{node}"),p:NodeId(node),n:NodeId(0),ohms:1.});}
  let plan=compile(&Circuit{nodes:vec!["0".into(),"in".into(),"root".into(),"squared".into(),"echo".into()],elements}).unwrap();
  let initial=vec![0.;plan.unknown_count()];
  let mut negative=plan.rhs().to_vec();negative[plan.branch_index("V").unwrap()]=if inverted {1e-12}else{-1e-12};
  let error=newton::solve_backward_euler_step(&plan,&DenseLu,NewtonOptions::default(),&initial,1.,&negative).unwrap_err();
  assert_eq!(error.code,circuit_simulator::error::ErrorCode::InvalidInput);
  for input in [1e-6,0.25,4.] {
   let mut rhs=plan.rhs().to_vec();rhs[plan.branch_index("V").unwrap()]=if inverted {-input}else{input};
   assert!(newton::solve_backward_euler_step(&plan,&DenseLu,NewtonOptions::default(),&initial,1.,&[]).is_err());
   let mut invalid=initial.clone();invalid[0]=f64::NAN;
   assert!(newton::solve_backward_euler_step(&plan,&DenseLu,NewtonOptions::default(),&invalid,1.,&rhs).is_err());
   let (result,report)=newton::solve_backward_euler_step(&plan,&DenseLu,NewtonOptions::default(),&initial,1.,&rhs).unwrap();
   assert!((result[0]-input).abs()<1e-13);assert!((result[1]-(if negated {-1.}else{1.})*input.sqrt()).abs()<1e-13);
   assert!((result[2]-input).abs()<1e-13);assert_eq!(report.linear_solves,1);assert_eq!(report.iterations,0);
   assert_eq!(result[3],result[1]);
   for (node,id) in [(0,"V"),(1,"root"),(2,"square"),(3,"echo")] {let sign=if (id=="root"&&negated)||(id=="V"&&inverted) {-1.}else{1.}; assert!((sign*result[plan.branch_index(id).unwrap()]+result[node]).abs()<1e-13);}
  }
 }
}
}
}

#[test]
fn cycle_seed_probe_child() {
 if std::env::var("SPICE_BEHAVIOR_CYCLE_PROBE").as_deref()!=Ok("1") {return;}
 let plan=compile(&Circuit{nodes:vec!["0".into(),"out".into()],elements:vec![
  Element::Resistor{id:"R".into(),p:NodeId(1),n:NodeId(0),ohms:1.},
  Element::BehavioralVoltage{id:"B".into(),p:NodeId(1),n:NodeId(0),cp:NodeId(1),cn:NodeId(0),
    expression:Expr::Multiply(Box::new(Expr::Constant(0.5)),Box::new(Expr::Input))}]}).unwrap();
 let (values,report)=newton::solve_backward_euler_step(&plan,&DenseLu,NewtonOptions::default(),&vec![0.;plan.unknown_count()],1.,plan.rhs()).unwrap();
 assert!(values.iter().all(|v|*v==0.));assert_eq!(report.linear_solves,0);println!("behavior-cycle-probe-completed");
}

// Bound this finite liveness fixture independently of cargo-mutants' timeout.
// The guard reaps only the child we created, including assertion failure paths.
#[test]
fn unresolved_self_cycle_keeps_the_existing_zero_solve_path() {
 use std::{process::{Child,Command,Stdio},time::{Duration,Instant},io::Read};
 struct OwnedProbe(Child);
 impl Drop for OwnedProbe {fn drop(&mut self){let _=self.0.kill();let _=self.0.wait();}}
 let prefix=module_path!().split_once("::").map(|(_,p)|format!("{p}::")).unwrap_or_default();
 let mut child=OwnedProbe(Command::new(std::env::current_exe().unwrap())
  .args(["--exact",&format!("{prefix}cycle_seed_probe_child"),"--nocapture"])
  .env("SPICE_BEHAVIOR_CYCLE_PROBE","1").stdout(Stdio::piped()).spawn().unwrap());
 let deadline=Instant::now()+Duration::from_secs(3);
 loop {
  if let Some(status)=child.0.try_wait().unwrap() {
   let mut text=String::new();child.0.stdout.take().unwrap().take(16384).read_to_string(&mut text).unwrap();
   assert!(status.success()&&text.contains("behavior-cycle-probe-completed"));break;
  }
  assert!(Instant::now()<deadline,"behavioral cycle seed failed its bounded liveness probe");
  std::thread::sleep(Duration::from_millis(5));
 }
}
