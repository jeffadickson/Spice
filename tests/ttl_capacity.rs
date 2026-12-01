//! Measured TTL expansion fits the unchanged matrix envelope but exceeds prior node/element caps.
use circuit_simulator::{circuit::{Circuit,Element},ids::NodeId as N,error::ErrorCode,compile::compile};
#[test]
fn node_and_element_capacity_expand_without_expanding_matrix_capacity(){
    let c=Circuit{nodes:(0..1024).map(|i|i.to_string()).collect(),elements:(1..1024).map(|i|Element::Resistor{id:format!("R{i}"),p:N(i),n:N(0),ohms:1000.}).collect()};
    assert!(c.validate().is_ok());assert_eq!(compile(&c).unwrap().unknown_count(),1023);
    let mut over=c.clone();over.nodes.push("overflow".into());assert_eq!(over.validate().unwrap_err().code,ErrorCode::ResourceExhausted);
    let mut many=Circuit{nodes:vec!["0".into(),"in".into()],elements:vec![]};
    for i in 0..4096{many.elements.push(Element::Resistor{id:format!("R{i}"),p:N(1),n:N(0),ohms:1000.});}
    assert!(many.validate().is_ok());assert_eq!(compile(&many).unwrap().unknown_count(),1);
    many.elements.push(Element::Resistor{id:"overflow".into(),p:N(1),n:N(0),ohms:1000.});assert_eq!(many.validate().unwrap_err().code,ErrorCode::ResourceExhausted);
}

#[test]
fn text_element_boundary_is_independent_of_node_count(){
    // Parallel shunts isolate element admission from node and matrix budgets.
    let mut text=String::from("title: element boundary\n");
    for i in 0..4096{text.push_str(&format!("R{i} n 0 1k\n"));}
    let admitted=circuit_simulator::netlist::parse(&text).unwrap();
    assert_eq!(admitted.nodes.len(),2);assert_eq!(admitted.elements.len(),4096);
    text.push_str("Roverflow n 0 1k\n");
    assert_eq!(circuit_simulator::netlist::parse(&text).unwrap_err().code,ErrorCode::ResourceExhausted);
}
