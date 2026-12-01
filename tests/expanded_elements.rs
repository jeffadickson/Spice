use circuit_simulator::{circuit::{Circuit,Element},ids::NodeId as N,compile::compile,error::ErrorCode};
fn elements(count:usize)->Circuit {let mut e=vec![Element::Voltage{id:"V".into(),p:N(1),n:N(0),volts:1.}];for i in 1..count {e.push(Element::Resistor{id:format!("R{i}"),p:N(1),n:N(0),ohms:1000.});}Circuit{nodes:vec!["0".into(),"in".into()],elements:e}}
#[test]
fn element_envelope_is_2048_independently_of_nodes_and_matrix_size(){
    for count in [1025,2047,2048]{assert!(elements(count).validate().is_ok());assert_eq!(compile(&elements(count)).unwrap().unknown_count(),2);}
    assert_eq!(elements(4097).validate().unwrap_err().code,ErrorCode::ResourceExhausted);
}
#[test]
fn more_elements_never_expand_the_independent_1535_unknown_envelope(){
    let mut c=elements(1535);c.elements=(0..1535).map(|i|Element::Voltage{id:format!("V{i}"),p:N(1),n:N(0),volts:1.}).collect();
    assert_eq!(compile(&c).unwrap_err().code,ErrorCode::ResourceExhausted);
}
