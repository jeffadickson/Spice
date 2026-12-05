//! Fixed-step discrete identities; accepted adaptive half-step history is absent.
use super::*;
use crate::{
    configured::{Method, TransientConfig},
    transient::Sample,
};

fn effective(
    circuit: &Circuit,
    config: &TransientConfig,
    before: f64,
    after: f64,
) -> SimResult<Circuit> {
    if config.sources.len() > 128 {
        return Err(SimError::invalid("audit source budget exceeded"));
    }
    let mut result = circuit.clone();
    let mut selected = std::collections::BTreeSet::new();
    for source in &config.sources {
        if !selected.insert(source.id.as_str()) {
            return Err(SimError::invalid("duplicate audit source"));
        }
        source.waveform.validate()?;
        let a = source.waveform.at(before)?;
        let b = source.waveform.at(after)?;
        let value = if config.method == Method::Trapezoidal {
            0.5 * a + 0.5 * b
        } else {
            b
        };
        let element = result
            .elements
            .iter_mut()
            .find(|e| e.id() == source.id)
            .ok_or_else(|| SimError::invalid("unknown audit source"))?;
        match element {
            Element::Voltage { volts, .. } => *volts = value,
            Element::Current { amps, .. } => *amps = value,
            _ => {
                return Err(SimError::invalid(
                    "audit override must target an independent source",
                ));
            }
        }
    }
    Ok(result)
}

/// Independently reconstruct flux-linkage change in volt-seconds.
/// All incident signed mutual terms contribute, regardless of partner order
/// or parallel nonlinear devices. No assembled charge matrix/residual is read.
fn winding_flux_change(
    circuit: &Circuit, previous: &[f64], state: &[f64], id: &str, henries: f64,
) -> SimResult<f64> {
    let mut flux_change = henries * (branch_current(circuit, state, id)?
        - branch_current(circuit, previous, id)?);
    for (first, second, mutual) in crate::mutual_inductance::pairs(circuit)? {
        let other = if first == id { second } else if second == id { first } else { continue };
        flux_change += mutual * (branch_current(circuit, state, other)?
            - branch_current(circuit, previous, other)?);
    }
    Ok(flux_change)
}

/// Audit one accepted configured interval. BE includes numerical dissipation;
/// linear trapezoidal uses midpoint voltage/current and exact quadratic storage
/// differences. Source overrides are sampled at the same endpoints as the
/// integrator, without reading its assembled equations or prepared factors.
pub fn configured_step(
    circuit: &Circuit,
    previous: &Sample,
    state: &Sample,
    config: &TransientConfig,
    options: AuditOptions,
) -> SimResult<AuditReport> {
    configured_step_with_lines(circuit,previous,state,config,options,None)
}
pub(crate) fn configured_step_with_lines(
    circuit: &Circuit,
    previous: &Sample,
    state: &Sample,
    config: &TransientConfig,
    options: AuditOptions,
    line_currents:Option<&[(String,[f64;2])]>,) -> SimResult<AuditReport> {
    options.validate()?;
    if line_currents.is_none()&&circuit.elements.iter().any(|e|matches!(e,Element::Ltra{..})){return Err(SimError::new(crate::error::ErrorCode::Unsupported,"LTRA transient audit history unavailable"));}
    config.validate()?;
    validate_state(circuit, &previous.values)?;
    validate_state(circuit, &state.values)?;
    if let Some(initial) = &config.initial_state {
        validate_state(circuit, initial)?;
    }
    let h = state.time_s - previous.time_s;
    if !previous.time_s.is_finite()
        || previous.time_s < 0.
        || !state.time_s.is_finite()
        || !h.is_finite()
        || h <= 0.
        || state.time_s > config.stop_s
    {
        return Err(SimError::invalid("invalid configured audit interval"));
    }
    let effective = effective(circuit, config, previous.time_s, state.time_s)?;
    if config.adaptive.is_some() {
        return Ok(AuditReport {
            checks: vec![Check::not_checked(
                "independent_physical_audit",
                "",
                "adaptive accepted midpoint/half-step history is not retained; endpoint energy alone is insufficient",
            )],
        });
    }
    if config.method == Method::BackwardEuler {
        return backward_euler_step_with_lines(&effective, &previous.values, &state.values, h, options,line_currents);
    }
    if circuit.elements.iter().any(|e| {
        matches!(
            e,
            Element::Vbic { .. } | Element::Bsim482 { .. } | Element::Bsim1 { .. } | Element::GummelPoon { .. } | Element::Bsim330 { .. }
                | Element::BsimSoiFdReference { .. }
                | Element::Mos1Channel { .. }
                | Element::Diode { .. }
                | Element::DiodeWithCapacitance { .. }
                | Element::SpiceDiode { .. }
                | Element::JunctionStorage { .. }
                | Element::PspiceSwitch { .. }
        )
    }) {
        return nonlinear_trapezoidal(circuit, previous, state, config, options,line_currents);
    }
    let mid: Vec<_> = previous
        .values
        .iter()
        .zip(&state.values)
        .map(|(a, b)| 0.5 * a + 0.5 * b)
        .collect();
    let mut currents = dc_currents(&effective, &mid)?;
    let mut checks = constraint_checks(&effective, &mid, options)?;
    let mut energy = 0.;
    let mut scale = 0.;
    for (e, current) in effective.elements.iter().zip(&mut currents) {
        let (p, n) = e.terminals();
        let v = voltage(&mid, p) - voltage(&mid, n);
        let delta = (voltage(&state.values, p) - voltage(&state.values, n))
            - (voltage(&previous.values, p) - voltage(&previous.values, n));
        let term = match e {
            Element::Capacitor { farads, .. } => {
                *current = farads * delta / h;
                farads * v * delta
            }
            Element::Inductor { henries, .. } => {
                let flux_change = winding_flux_change(&effective, &previous.values, &state.values, e.id(), *henries)?;
                let expected = flux_change / h;
                checks.retain(|c| c.id != format!("constraint:{}", e.id()));
                checks.push(Check::measured(
                    format!("constraint:{}", e.id()),
                    v - expected,
                    options.voltage_absolute_v + options.relative * (v.abs() + expected.abs()),
                    "V",
                ));
                *current * flux_change
            }
            _ => h * v * *current,
        };
        energy += term;
        scale += term.abs();
    }
    checks.extend(kcl_checks_with_lines(
        &effective, &mid, &currents, options, None, None, line_currents,
    )?);
    precision::apply(&effective,&previous.values,&state.values,&mid,h,true,&currents,&mut checks)?;
    if line_currents.is_some(){checks.push(Check::not_checked("trap_energy_balance","J","distributed line stored-energy audit unavailable; KCL and constitutive currents checked"));} else {checks.push(Check::measured(
        "trap_energy_balance",
        energy,
        options.energy_absolute_j + options.relative * scale,
        "J",
    ));}
    Ok(AuditReport { checks })
}

/// Reconstruct the integrated endpoint KCL without the production residual or
/// Jacobian. Nonlinear conduction is averaged at endpoints (evaluating it at
/// their midpoint is incorrect); junction charge uses the independent integral.
fn nonlinear_trapezoidal(
    circuit: &Circuit, previous: &Sample, state: &Sample,
    config: &TransientConfig, options: AuditOptions,line_currents:Option<&[(String,[f64;2])]>,
) -> SimResult<AuditReport> {
    if circuit.elements.iter().any(|e| matches!(e,
        Element::Bsim482{..}|Element::Bsim1{..}|Element::GummelPoon{..}|Element::Bsim330{..}|Element::BsimSoiFdReference{..})) {
        return Ok(AuditReport { checks: vec![Check::not_checked(
            "independent_physical_audit", "", "native nonlinear trapezoidal charge audit is unavailable")] });
    }
    let before = effective(circuit,config,previous.time_s,previous.time_s)?;
    let after = effective(circuit,config,state.time_s,state.time_s)?;
    let effective = effective(circuit,config,previous.time_s,state.time_s)?;
    let old_currents = dc_currents(&before,&previous.values)?;
    let new_currents = dc_currents(&after,&state.values)?;
    let mut currents: Vec<_> = old_currents.iter().zip(new_currents).map(|(a,b)|0.5*a+0.5*b).collect();
    let mid: Vec<_> = previous.values.iter().zip(&state.values).map(|(a,b)|0.5*a+0.5*b).collect();
    let h = state.time_s-previous.time_s;
    let mut checks = constraint_checks(&effective,&mid,options)?;
    for (element,current) in circuit.elements.iter().zip(&mut currents) {
        let (p,n)=element.terminals();
        let v=voltage(&state.values,p)-voltage(&state.values,n);
        let old=voltage(&previous.values,p)-voltage(&previous.values,n);
        match element {
            Element::Capacitor{farads,..} => *current=farads*(v-old)/h,
            Element::DiodeWithCapacitance{farads,..} => *current+=farads*(v-old)/h,
            Element::SpiceDiode{model,..}|Element::JunctionStorage{model,..} =>
                *current+=(independent_element_charge(element,*model,&state.values)?-independent_element_charge(element,*model,&previous.values)?)/h,
            Element::Inductor{henries,..} => {
                let expected=winding_flux_change(circuit,&previous.values,&state.values,element.id(),*henries)?/h;
                checks.retain(|c|c.id!=format!("constraint:{}",element.id()));
                let actual=0.5*v+0.5*old;
                checks.push(Check::measured(format!("constraint:{}",element.id()),actual-expected,
                    options.voltage_absolute_v+options.relative*(actual.abs()+expected.abs()),"V"));
            }
            _ => {}
        }
    }
    if currents.iter().any(|v|!v.is_finite()) { return Err(SimError::invalid("nonfinite trapezoidal audit current")); }
    // Conduction and algebraic constraints above use endpoint averages. Meyer
    // is a branch capacitance law, so its displacement uses BOTH actual endpoint
    // voltages/capacitances; evaluating charge at the midpoint halves a change.
    // kcl_checks assembles terminal currents independently, without a Jacobian.
    checks.extend(kcl_checks_with_native_rule(&effective,&state.values,&currents,options,None,
        Some((&previous.values,h)),line_currents,NativeChargeRule::Trapezoidal)?);
    checks.push(Check::not_checked("trap_energy_balance","J","nonlinear stored-energy audit is unavailable; endpoint KCL is checked"));
    Ok(AuditReport{checks})
}
