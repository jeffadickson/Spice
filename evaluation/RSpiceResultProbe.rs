//! Evaluation glue for the pinned external core, not product model code.
//! Output-only snapshots retain full analog maps; numerical cards are untouched.
use rspice_core::{Engine, Netlist};
use rspice_core::engine::{SimulationConfig, SpiceDialect};
use rspice_core::netlist::AnalysisCommand;
use serde_json::{json, Value};
use std::{fs, io::{BufWriter, Write}, path::Path, time::Instant};

fn main() { if let Err(error)=run(){eprintln!("{error}");std::process::exit(2)} }
// serde_json's generic Value conversion maps nonfinite floats to null. Refuse
// them before constructing a successful export instead of losing that evidence.
fn finite(values:impl IntoIterator<Item=f64>)->Result<(),String>{
    if values.into_iter().any(|v|!v.is_finite()){Err("Nonfinite external result; export unavailable".into())}else{Ok(())}
}
#[cfg(test)]
mod contracts {
    use super::*;
    #[test]
    fn nonfinite_results_are_rejected_before_json_can_replace_them_with_null(){
        assert!(finite([0.,-0.,f64::MIN_POSITIVE,f64::MAX]).is_ok());
        for bad in [f64::NAN,f64::INFINITY,f64::NEG_INFINITY]{
            assert!(json!(bad).is_null());assert!(finite([1.,bad]).is_err());
        }
    }
}
fn run()->Result<(),String>{
    let args:Vec<_>=std::env::args().skip(1).collect();
    if args.len()!=2{return Err("Expected original deck and fresh existing E: output directory".into())}
    let path=Path::new(&args[0]);let output=Path::new(&args[1]);
    if !path.is_file()||!output.is_dir()||!output.is_absolute(){return Err("Missing input/output".into())}
    let source=fs::read_to_string(path).map_err(|e|e.to_string())?;
    let started=Instant::now();
    let mut netlist=Netlist::parse_with_path(&source,path).map_err(|e|e.to_string())?;
    // This changes retention only, like the ngspice oracle's save-all observer.
    // Never fill an omitted or unavailable waveform with zeros.
    netlist.options.output_snapshots=Some(true);
    let config=SimulationConfig{temperature:300.15,spice_dialect:SpiceDialect::Ngspice,
        integration_method:rspice_core::numerics::integration::IntegrationMethod::Trapezoidal,
        min_timestep:1e-12,..Default::default()};
    let engine=Engine::new(config);let mut operations=Vec::new();
    for (index,analysis) in netlist.analyses.iter().enumerate(){
        let clock=Instant::now();
        let data:Value=match analysis {
            AnalysisCommand::Op=>{
                let r=engine.run_dc_op(&netlist).map_err(|e|e.to_string())?;
                let mut names:Vec<_>=r.node_names.iter().map(|n|format!("v({n})")).collect();
                names.extend(r.branch_names.iter().map(|n|format!("i({n})")));
                let mut values=r.node_voltages;values.extend(r.branch_currents);
                if names.len()!=values.len(){return Err("Incomplete OP signal map".into())}
                finite(values.iter().copied())?;
                json!({"kind":"op","signals":names,"coordinates":[0.],"values":[values]})
            },
            AnalysisCommand::Tran{step,stop,start,max_step,uic}=>{
                if *uic||start.is_some_and(|v|v!=0.){return Err("UIC/nonzero output start outside this probe scope".into())}
                let ceiling=max_step.unwrap_or(step.min(*stop/50.));
                let r=engine.run_tran(&netlist,*stop,ceiling).map_err(|e|e.to_string())?;
                let mut names:Vec<_>=r.node_names.iter().map(|n|format!("v({n})")).collect();
                names.extend(r.branch_names.iter().map(|n|format!("i({n})")));
                let waves:Vec<_>=r.voltages.iter().chain(&r.branch_currents).collect();
                if names.len()!=waves.len()||waves.iter().any(|v|v.len()!=r.time.len()){
                    return Err("Incomplete retained transient map; no zero substitution".into())
                }
                finite(r.time.iter().copied())?;finite(waves.iter().flat_map(|v|v.iter().copied()))?;
                if r.time.is_empty()||r.time.windows(2).any(|w|w[0]>=w[1])||r.time[0]!=0.||r.time.last()!=Some(stop){return Err("Incomplete original transient window".into())}
                let values:Vec<Vec<f64>>=(0..r.time.len()).map(|i|waves.iter().map(|v|v[i]).collect()).collect();
                json!({"kind":"tran","signals":names,"coordinates":r.time,"values":values})
            },
            AnalysisCommand::Ac{variation,points,start_freq,stop_freq}=>{
                let grid=rspice_core::analysis::ac::ac_sweep_frequencies(*variation,*points,*start_freq,*stop_freq);
                let rows=engine.run_ac(&netlist,&grid).map_err(|e|e.to_string())?;
                let first=rows.first().ok_or("Empty AC result")?;
                let mut names:Vec<_>=first.node_names.iter().map(|n|format!("v({n})")).collect();
                names.extend(first.branch_names.iter().map(|n|format!("i({n})")));
                if rows.len()!=grid.len()||rows.iter().any(|r|r.node_names!=first.node_names||r.branch_names!=first.branch_names||r.voltages.len()+r.currents.len()!=names.len()){
                    return Err("Incomplete or unstable AC signal map".into())
                }
                finite(grid.iter().copied())?;
                if grid.iter().any(|f|*f<=0.)||grid.windows(2).any(|w|w[0]>=w[1])||rows.iter().zip(&grid).any(|(r,f)|r.frequency!=*f){return Err("Incomplete AC grid".into())}
                finite(rows.iter().flat_map(|r|r.voltages.iter().chain(&r.currents).flat_map(|v|[v.re,v.im])))?;
                let values:Vec<Vec<[f64;2]>>=rows.iter().map(|r|r.voltages.iter().chain(&r.currents).map(|v|[v.re,v.im]).collect()).collect();
                json!({"kind":"ac","signals":names,"coordinates":grid,"complex_values":values})
            },
            _=>return Err("Unsupported analysis: no partial success".into()),
        };
        let analysis_ms=clock.elapsed().as_secs_f64()*1000.;
        let file=output.join(format!("{index:04}.json"));
        if file.exists(){return Err("Preserve existing export".into())}
        let mut writer=BufWriter::new(fs::File::create_new(&file).map_err(|e|e.to_string())?);
        serde_json::to_writer(&mut writer,&data).map_err(|e|e.to_string())?;writer.flush().map_err(|e|e.to_string())?;
        operations.push(json!({"index":index,"kind":data["kind"],"points":data["coordinates"].as_array().unwrap().len(),"signals":data["signals"].as_array().unwrap().len(),"analysis_ms":analysis_ms,"file":file}));
    }
    if operations.is_empty(){return Err("No requested analyses".into())}
    println!("{}",json!({"state":"completed","operations":operations,"elapsed_ms":started.elapsed().as_secs_f64()*1000.,"profile":"cached debug core;27C;Ngspice dialect;TR;1ps minimum;output-only snapshots"}));
    Ok(())
}
