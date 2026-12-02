//! Model-only LTRA trial boundary. The caller alone owns accepted history.
//! Trials clone an explicitly owned accepted-prefix cache; rejection never
//! publishes trial state. Stateless replay remains available as a reference.
use std::{fmt, path::Path};
/// R/L/C/G per chosen length unit and length in that same unit. Only LC/RLC with G=0 are admitted.
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct Parameters {
    pub resistance: f64,
    pub inductance: f64,
    pub capacitance: f64,
    pub conductance: f64,
    pub length: f64,
    pub breakpoint_relative_tolerance: f64,
    pub breakpoint_absolute_tolerance: f64,
    pub compact_relative_tolerance: f64,
    pub compact_absolute_tolerance: f64,
    pub step_limit: u32,
    pub trunc_dont_cut: u32,
}
impl Default for Parameters {
    fn default() -> Self {
        Self {
            resistance: 0.,
            inductance: 2.5e-7,
            capacitance: 1e-10,
            conductance: 0.,
            length: 1.,
            breakpoint_relative_tolerance: 1.,
            breakpoint_absolute_tolerance: 1.,
            compact_relative_tolerance: 1e-3,
            compact_absolute_tolerance: 1e-12,
            step_limit: 1,
            trunc_dont_cut: 0,
        }
    }
}
const _: () = {
    assert!(std::mem::size_of::<Parameters>() == 80);
    assert!(std::mem::size_of::<Sample>() == 56);
    assert!(std::mem::size_of::<Trial>() == 360);
    assert!(std::mem::offset_of!(Trial, maximum_step) == 352);
};
/// Accepted time and [V1+,V1-,V2+,V2-,I1,I2], with currents entering positive ports.
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct Sample {
    pub time: f64,
    pub values: [f64; 6],
}
/// Local A*x=b, ordered as Sample::values. Infinity means no observed future breakpoint.
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct Trial {
    pub matrix: [[f64; 6]; 6],
    pub rhs: [f64; 6],
    pub breakpoint: f64,
    pub delay: f64,
    pub maximum_step: f64,
}
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct Limits {
    pub delay: f64,
    pub maximum_step: f64,
}
/// Exact requested native allocation bytes, excluding allocator overhead.
/// Peak includes retained prefixes and simultaneously live trial/scratch states.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct Allocation {
    pub retained_bytes: u64,
    pub peak_bytes: u64,
    pub retained_samples: u64,
}
/// Stable failure category for callers; native codes remain in diagnostic text.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ErrorKind {
    History,
    StepLimit,
    Model,
    Provider,
    Abi,
    Native,
}
/// Explicit validation, unavailable-provider or native model failure.
#[derive(Clone, Debug)]
pub struct Error(pub String);
impl Error {
    pub fn kind(&self) -> ErrorKind {
        let s = self.0.as_str();
        if s.contains("ABI") {
            ErrorKind::Abi
        } else if s.contains("(-1)") || s.contains("history") {
            ErrorKind::History
        } else if s.contains("(-2)") {
            ErrorKind::StepLimit
        } else if s.contains("(-3)") || s.contains("controls") || s.contains("requires finite") {
            ErrorKind::Model
        } else if s.contains("DLL") || s.contains("provider") || s.contains("exports") {
            ErrorKind::Provider
        } else {
            ErrorKind::Native
        }
    }
}
impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(&self.0)
    }
}
impl std::error::Error for Error {}
/// Trusted module remains loaded for the owner's lifetime. Native cache calls
/// are serialized, and the owned context is destroyed before unloading the DLL.
pub struct Model {
    parameters: Parameters,
    provider: platform::Provider,
}
impl Model {
    /// Loads an explicitly trusted absolute DLL and checks its ABI version.
    pub fn new(path: &Path, parameters: Parameters) -> Result<Self, Error> {
        let p = parameters;
        if ![
            p.resistance,
            p.inductance,
            p.capacitance,
            p.conductance,
            p.length,
        ]
        .iter()
        .all(|v| v.is_finite())
            || p.resistance < 0.
            || p.inductance <= 0.
            || p.capacitance <= 0.
            || p.conductance != 0.
            || p.length <= 0.
        {
            return Err(Error(
                "LTRA requires finite R>=0,L>0,C>0,G=0,length>0".into(),
            ));
        }
        if ![
            p.breakpoint_relative_tolerance,
            p.breakpoint_absolute_tolerance,
            p.compact_relative_tolerance,
            p.compact_absolute_tolerance,
        ]
        .iter()
        .all(|v| v.is_finite() && *v >= 0.)
            || p.compact_relative_tolerance == 0.
            || p.step_limit > 1
            || p.trunc_dont_cut > 1
        {
            return Err(Error("invalid LTRA controls".into()));
        }
        Ok(Self {
            parameters,
            provider: platform::Provider::new(path, &parameters)?,
        })
    }
    /// Pure native preprocessing, without history loads or acceptance.
    pub fn limits(&self) -> Result<Limits, Error> {
        self.provider.limits(&self.parameters)
    }
    /// Pure trial against immutable accepted records. Sample zero is the DC solution at t=0.
    /// No acceptance occurs here. The caller appends a converged result only after its own gates.
    pub fn evaluate(&self, accepted: &[Sample], time: f64) -> Result<Trial, Error> {
        self.validate_history(accepted, time)?;
        self.provider
            .evaluate(&self.parameters, accepted, time, true)
    }
    /// Independent full-prefix replay in the same trusted module, for cache
    /// differential qualification; production trials use `evaluate`.
    pub fn evaluate_reference(&self, accepted: &[Sample], time: f64) -> Result<Trial, Error> {
        self.validate_history(accepted, time)?;
        self.provider
            .evaluate(&self.parameters, accepted, time, false)
    }
    /// Current retained allocation and lifetime high-water requested bytes.
    pub fn allocation(&self) -> Result<Allocation, Error> {
        self.provider.allocation()
    }
    fn validate_history(&self, accepted: &[Sample], time: f64) -> Result<(), Error> {
        if accepted.is_empty()
            || accepted.len() > (i32::MAX - 100) as usize
            || accepted[0].time != 0.
            || !time.is_finite()
            || time <= accepted.last().unwrap().time
            || accepted
                .iter()
                .any(|s| !s.time.is_finite() || s.values.iter().any(|v| !v.is_finite()))
            || accepted.windows(2).any(|s| s[1].time <= s[0].time)
        {
            return Err(Error("finite ordered history (bounded by native i32 indexing) beginning at zero and a later trial required".into()));
        }
        Ok(())
    }
}
#[cfg(all(windows, target_pointer_width = "64"))]
mod platform {
    use super::*;
    use std::{ffi::c_void, os::windows::ffi::OsStrExt};
    type GetLimits = unsafe extern "C" fn(*const Parameters, *mut Limits) -> i32;
    type Eval = unsafe extern "C" fn(*const Parameters, *const Sample, i32, f64, *mut Trial) -> i32;
    type Create = unsafe extern "C" fn(*const Parameters) -> *mut c_void;
    type Destroy = unsafe extern "C" fn(*mut c_void);
    type CachedEval = unsafe extern "C" fn(*mut c_void, *const Sample, i32, f64, *mut Trial) -> i32;
    type GetAllocation = unsafe extern "C" fn(*mut c_void, *mut Allocation) -> i32;
    #[link(name = "kernel32")]
    unsafe extern "system" {
        fn LoadLibraryExW(path: *const u16, file: *mut c_void, flags: u32) -> *mut c_void;
        fn GetProcAddress(module: *mut c_void, name: *const u8) -> *mut c_void;
        fn FreeLibrary(module: *mut c_void) -> i32;
    }
    pub struct Provider {
        module: usize,
        eval: Eval,
        limits: GetLimits,
        context: std::sync::Mutex<usize>,
        cached_eval: CachedEval,
        destroy: Destroy,
        allocation: GetAllocation,
    }
    impl Provider {
        pub fn new(path: &Path, parameters: &Parameters) -> Result<Self, Error> {
            if !path.is_absolute() || !path.is_file() {
                return Err(Error("trusted absolute LTRA DLL path required".into()));
            }
            let wide: Vec<u16> = path.as_os_str().encode_wide().chain(Some(0)).collect();
            if wide[..wide.len() - 1].contains(&0) {
                return Err(Error("NUL in DLL path".into()));
            }
            // SAFETY: terminated path, restricted dependency search, module held until Drop.
            unsafe {
                let m = LoadLibraryExW(wide.as_ptr(), std::ptr::null_mut(), 0x100 | 0x1000);
                if m.is_null() {
                    return Err(Error("LTRA DLL load failed".into()));
                }
                let v = GetProcAddress(m, c"spice_ltra_abi_version".as_ptr().cast());
                let e = GetProcAddress(m, c"spice_ltra_evaluate".as_ptr().cast());
                let l = GetProcAddress(m, c"spice_ltra_limits".as_ptr().cast());
                if v.is_null() {
                    FreeLibrary(m);
                    return Err(Error("LTRA ABI export missing".into()));
                }
                let version: unsafe extern "C" fn() -> u32 = std::mem::transmute(v);
                if version() != 0x30000 {
                    FreeLibrary(m);
                    return Err(Error("LTRA ABI mismatch".into()));
                }
                let create = GetProcAddress(m, c"spice_ltra_context_create".as_ptr().cast());
                let destroy = GetProcAddress(m, c"spice_ltra_context_free".as_ptr().cast());
                let cached = GetProcAddress(m, c"spice_ltra_context_evaluate".as_ptr().cast());
                let allocation =
                    GetProcAddress(m, c"spice_ltra_context_allocation".as_ptr().cast());
                if e.is_null()
                    || l.is_null()
                    || create.is_null()
                    || destroy.is_null()
                    || cached.is_null()
                    || allocation.is_null()
                {
                    FreeLibrary(m);
                    return Err(Error("LTRA exports missing".into()));
                }
                let create: Create = std::mem::transmute(create);
                let context = create(parameters);
                if context.is_null() {
                    FreeLibrary(m);
                    return Err(Error("LTRA context creation refused".into()));
                }
                Ok(Self {
                    module: m as usize,
                    eval: std::mem::transmute(e),
                    limits: std::mem::transmute(l),
                    context: std::sync::Mutex::new(context as usize),
                    cached_eval: std::mem::transmute(cached),
                    destroy: std::mem::transmute(destroy),
                    allocation: std::mem::transmute(allocation),
                })
            }
        }
        pub fn limits(&self, p: &Parameters) -> Result<Limits, Error> {
            let mut out = Limits {
                delay: 0.,
                maximum_step: 0.,
            };
            let code = unsafe { (self.limits)(p, &mut out) };
            if code != 0
                || !out.delay.is_finite()
                || out.delay <= 0.
                || out.maximum_step.is_nan()
                || out.maximum_step <= 0.
            {
                return Err(Error(format!("LTRA limits refused ({code})")));
            }
            Ok(out)
        }
        pub fn allocation(&self) -> Result<Allocation, Error> {
            let context = self
                .context
                .lock()
                .map_err(|_| Error("LTRA context lock poisoned".into()))?;
            let mut out = Allocation::default();
            let code = unsafe { (self.allocation)(*context as *mut c_void, &mut out) };
            if code != 0 || out.peak_bytes < out.retained_bytes {
                return Err(Error(format!("LTRA allocation refused ({code})")));
            }
            Ok(out)
        }
        pub fn evaluate(
            &self,
            p: &Parameters,
            h: &[Sample],
            t: f64,
            cached: bool,
        ) -> Result<Trial, Error> {
            let mut out = Trial {
                matrix: [[0.; 6]; 6],
                rhs: [0.; 6],
                breakpoint: 0.,
                delay: 0.,
                maximum_step: 0.,
            };
            // SAFETY: matching repr(C), live immutable input, exclusive output.
            // The context copies accepted inputs, never retains caller pointers,
            // and is exclusively borrowed under this lock for each native call.
            let context = self
                .context
                .lock()
                .map_err(|_| Error("LTRA context lock poisoned".into()))?;
            let code = unsafe {
                if cached {
                    (self.cached_eval)(
                        *context as *mut c_void,
                        h.as_ptr(),
                        h.len() as i32,
                        t,
                        &mut out,
                    )
                } else {
                    (self.eval)(p, h.as_ptr(), h.len() as i32, t, &mut out)
                }
            };
            if code != 0 {
                return Err(Error(format!("LTRA trial refused ({code})")));
            }
            if out
                .matrix
                .iter()
                .flatten()
                .chain(out.rhs.iter())
                .any(|v| !v.is_finite())
                || !out.delay.is_finite()
                || out.delay <= 0.
                || out.maximum_step.is_nan()
                || out.maximum_step <= 0.
                || out.breakpoint.is_nan()
                || out.breakpoint == f64::NEG_INFINITY
                || out.breakpoint.is_finite() && out.breakpoint <= h.last().unwrap().time
            {
                return Err(Error("nonfinite LTRA stamp".into()));
            }
            Ok(out)
        }
    }
    impl Drop for Provider {
        fn drop(&mut self) {
            // SAFETY: exclusive owner during Drop. Recover a poisoned lock only
            // to release owned native memory, then unload its implementing code.
            unsafe {
                let context = self.context.get_mut().unwrap_or_else(|e| e.into_inner());
                (self.destroy)(*context as *mut c_void);
                FreeLibrary(self.module as *mut c_void);
            }
        }
    }
}
#[cfg(not(all(windows, target_pointer_width = "64")))]
mod platform {
    use super::*;
    pub struct Provider;
    impl Provider {
        pub fn new(_: &Path, _: &Parameters) -> Result<Self, Error> {
            Err(Error("LTRA provider currently Windows x64 only".into()))
        }
        pub fn limits(&self, _: &Parameters) -> Result<Limits, Error> {
            Err(Error("LTRA provider unavailable".into()))
        }
        pub fn evaluate(
            &self,
            _: &Parameters,
            _: &[Sample],
            _: f64,
            _: bool,
        ) -> Result<Trial, Error> {
            Err(Error("LTRA provider unavailable".into()))
        }
        pub fn allocation(&self) -> Result<Allocation, Error> {
            Err(Error("LTRA provider unavailable".into()))
        }
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    #[ignore = "requires trusted ABI3 SPICE_LTRA_HOST"]
    fn cached_trials_match_stateless_reference_and_account_allocations() {
        let path = std::env::var_os("SPICE_LTRA_HOST").unwrap();
        for resistance in [0., 10., 12.45] {
            let model = Model::new(
                Path::new(&path),
                Parameters {
                    resistance,
                    ..Parameters::default()
                },
            )
            .unwrap();
            let mut history = vec![Sample {
                time: 0.,
                values: [0.2, -0.1, 0.1, -0.2, 0., 0.],
            }];
            for index in 1..=12 {
                let time = index as f64 * 1e-12;
                let expected = model.evaluate_reference(&history, time).unwrap();
                let actual = model.evaluate(&history, time).unwrap();
                let bits = |t: Trial| {
                    t.matrix
                        .into_iter()
                        .flatten()
                        .chain(t.rhs)
                        .chain([t.breakpoint, t.delay, t.maximum_step])
                        .map(f64::to_bits)
                        .collect::<Vec<_>>()
                };
                assert_eq!(bits(actual), bits(expected));
                model.evaluate(&history, time + 0.25e-12).unwrap();
                assert_eq!(
                    bits(model.evaluate(&history, time).unwrap()),
                    bits(expected),
                    "rejected trial changed future stamp"
                );
                let before = model.allocation().unwrap();
                assert!(before.retained_bytes > 0 && before.peak_bytes >= before.retained_bytes);
                assert!(
                    before.retained_samples >= history.len() as u64
                        && before.retained_samples <= 2 * history.len() as u64
                );
                let mut malformed = history.clone();
                malformed[0].values[0] = f64::NAN;
                assert_eq!(
                    model.evaluate(&malformed, time).unwrap_err().kind(),
                    ErrorKind::History
                );
                let after = model.allocation().unwrap();
                assert_eq!(
                    (
                        before.retained_bytes,
                        before.peak_bytes,
                        before.retained_samples
                    ),
                    (
                        after.retained_bytes,
                        after.peak_bytes,
                        after.retained_samples
                    )
                );
                history.push(Sample {
                    time,
                    values: [
                        0.2 + 0.01 * index as f64,
                        -0.1,
                        0.1 + 0.003 * index as f64,
                        -0.2,
                        0.001 * index as f64,
                        -0.0002 * index as f64,
                    ],
                });
            }
        }
    }
    #[test]
    #[ignore = "requires explicitly trusted historical ABI2 SPICE_LTRA_ABI2_REFERENCE"]
    fn cached_contract_refuses_historical_abi2_module() {
        let path = std::env::var_os("SPICE_LTRA_ABI2_REFERENCE").unwrap();
        let error = Model::new(Path::new(&path), Parameters::default())
            .err()
            .expect("old major accepted");
        assert_eq!(error.kind(), ErrorKind::Abi);
    }
    #[test]
    #[ignore = "requires freshly built trusted SPICE_LTRA_HOST DLL"]
    fn crossed_delayed_corner_is_returned() {
        let path = std::env::var_os("SPICE_LTRA_HOST").unwrap();
        let m = Model::new(
            Path::new(&path),
            Parameters {
                resistance: 0.,
                inductance: 2.5e-7,
                capacitance: 1e-10,
                conductance: 0.,
                length: 1.,
                breakpoint_absolute_tolerance: 0.,
                ..Parameters::default()
            },
        )
        .unwrap();
        let h = [
            Sample {
                time: 0.,
                values: [0.; 6],
            },
            Sample {
                time: 1e-9,
                values: [0.5, 0., 0., 0., 0.01, 0.],
            },
            Sample {
                time: 2e-9,
                values: [0.5, 0., 0., 0., 0.01, 0.],
            },
        ];
        let trial = m.evaluate(&h, 7e-9).unwrap();
        assert_eq!(m.limits().unwrap().delay, 5e-9);
        assert!(
            (trial.breakpoint - 5e-9).abs() < 1e-23,
            "crossed corner: {}",
            trial.breakpoint
        );
        let mut after = h.to_vec();
        after.push(Sample {
            time: 5e-9,
            values: h[2].values,
        });
        let next = m.evaluate(&after, 7e-9).unwrap();
        assert!((next.breakpoint - 6e-9).abs() < 1e-23);
    }
    #[test]
    #[ignore = "requires freshly built trusted SPICE_LTRA_HOST DLL"]
    fn native_negative_controls_and_biased_equilibrium() {
        let path = std::env::var_os("SPICE_LTRA_HOST").unwrap();
        let path = Path::new(&path);
        let mut p = Parameters::default();
        p.resistance = 10.;
        for bad in [f64::NAN, -1., f64::INFINITY] {
            let mut q = p;
            q.compact_relative_tolerance = bad;
            assert_eq!(Model::new(path, q).err().unwrap().kind(), ErrorKind::Model);
        }
        let mut q = p;
        q.step_limit = 2;
        assert!(Model::new(path, q).is_err());
        assert_eq!(
            Model::new(Path::new("Z:/absent-ltra.dll"), p)
                .err()
                .unwrap()
                .kind(),
            ErrorKind::Provider
        );
        if let Some(old) = std::env::var_os("SPICE_LTRA_ABI1_CONTROL") {
            assert_eq!(
                Model::new(Path::new(&old), p).err().unwrap().kind(),
                ErrorKind::Abi
            );
        }
        let m = Model::new(path, p).unwrap();
        let limits = m.limits().unwrap();
        assert!(limits.maximum_step > 0. && limits.maximum_step <= limits.delay);
        let h = [Sample {
            time: 0.,
            values: [8., 3., 3., -2., 0., 0.],
        }];
        let a = m.evaluate(&h, limits.maximum_step * 0.25).unwrap();
        for row in 4..6 {
            let sum: f64 = a.matrix[row]
                .iter()
                .zip(h[0].values)
                .map(|(x, y)| x * y)
                .sum();
            assert!((sum - a.rhs[row]).abs() < 1e-12);
        }
        assert_eq!(
            m.evaluate(&h, limits.maximum_step * 1.01)
                .err()
                .unwrap()
                .kind(),
            ErrorKind::StepLimit
        );
        let mut bad = h;
        bad[0].values[1] = f64::NAN;
        assert_eq!(
            m.evaluate(&bad, 1e-12).err().unwrap().kind(),
            ErrorKind::History
        );
        assert!(m.evaluate(&[h[0], h[0]], 1e-12).is_err());
    }
    #[test]
    #[ignore = "requires freshly built trusted SPICE_LTRA_HOST DLL"]
    fn native_replay_preserves_rejected_trials() {
        let path = std::env::var_os("SPICE_LTRA_HOST").expect("SPICE_LTRA_HOST");
        let p = Parameters {
            resistance: 10.,
            inductance: 2.5e-7,
            capacitance: 1e-10,
            conductance: 0.,
            length: 1.,
            ..Parameters::default()
        };
        let m = Model::new(Path::new(&path), p).unwrap();
        let mut h = vec![Sample {
            time: 0.,
            values: [0.2, 0., 0.2, 0., 0., 0.],
        }];
        for n in 1..=300 {
            let t = n as f64 * 2.5e-10;
            let a = m.evaluate(&h, t).unwrap();
            let _rejected = m.evaluate(&h, t + 1e-10).unwrap();
            let b = m.evaluate(&h, t).unwrap();
            assert_eq!(a.matrix, b.matrix);
            assert_eq!(a.rhs, b.rhs);
            h.push(Sample {
                time: t,
                values: [
                    0.2 + 0.1 * (n as f64 * 0.11).sin(),
                    0.,
                    0.2,
                    0.,
                    0.001,
                    -0.001,
                ],
            });
        }
        assert!(m.evaluate(&h, h.last().unwrap().time).is_err());
        assert!(m.evaluate(&h, h.last().unwrap().time + 6e-9).is_err());
    }
}
