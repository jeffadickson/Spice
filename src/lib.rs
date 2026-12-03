//! Bounded circuit engine with finite sparse CPU and nonlinear evidence.
//! Full SPICE, GPU, global convergence and production qualification are not claimed.
pub mod ac;
pub mod adaptive;
pub mod api;
pub mod artifact;
pub mod assertion;
pub mod audit;
pub mod backend;
pub mod backend_faer;
#[cfg(feature = "intel-opencl")]
pub mod backend_intel;
pub mod behavioral_resistor;
pub mod bsim330;
pub mod bsim482;
pub mod bsim1;
pub mod gp;
pub mod vbic;
pub mod ltra;
pub(crate) mod ltra_history;
pub mod campaign;
pub mod charge;
pub mod circuit;
pub mod compile;
pub mod configured;
pub mod dc;
pub mod error;
pub mod experiment;
pub mod expression;
pub mod grid;
pub mod ids;
pub(crate) mod integrator;
mod junction_observation;
pub mod linalg;
pub mod linear_dynamic;
pub mod measurement;
pub mod model;
pub mod mos1;
pub mod netlist;
pub mod newton;
mod ngspice_resistor;
pub mod power;
pub mod provenance;
pub mod pspice_switch;
pub mod quantity;
pub mod registry;
pub mod sampling;
pub mod solver_contract;
pub mod sources;
pub mod sparse;
pub mod spice_diode;
pub mod sweep;
pub mod topology;
pub mod transient;
pub mod variation;
pub mod voltage_scaled_cccs;
pub mod waveform;
pub mod mutual_inductance;

/// Resistor-only independent thermal/flicker noise analysis.
pub mod noise;

mod linear_iteration;

pub mod observation;
