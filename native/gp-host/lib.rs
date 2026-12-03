//! Safe ownership boundary for the trusted, DC-only exact Gummel-Poon device ABI.
use std::fmt;
/// Compiled model lineage, independently checked through the versioned C ABI.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Lineage {
    Ngspice47GummelPoon,
}
impl Lineage {
    /// Stable human-readable identity for reports; card VERSION is a separate input.
    pub fn name(self) -> &'static str {
        match self {
            Self::Ngspice47GummelPoon => "ngspice47+ classic Gummel-Poon DC",
        }
    }
}
/// Scalar parameter namespace in the upstream compact-model catalog.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Scope {
    Model,
    Instance,
}
/// Exact upstream scalar units are retained; integers are never float-cast silently.
#[derive(Debug, Clone)]
pub enum Value {
    Real(f64),
    Integer(i32),
    CatalogNumber(f64),
}
/// Typed model/instance input. This type cannot choose module or diagnostic paths.
#[derive(Debug, Clone)]
pub struct Parameter {
    pub scope: Scope,
    pub name: String,
    pub value: Value,
}
/// Actionable boundary failures; raw native failures retain their ABI status.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Error {
    InvalidInput(String),
    Unavailable(String),
    Native { code: i32, message: String },
}
impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{self:?}")
    }
}
impl std::error::Error for Error {}
/// Exact ABI profile: voltages V, rows A, Jacobian S; no charge capability.
#[repr(C)]
#[derive(Debug, Clone, Copy, Default, PartialEq)]
pub struct Profile {
    pub nodes: u32,
    pub states: u32,
    pub true_jacobian: u32,
    pub charge_available: u32,
    pub effective_rb_ohms: f64,
    pub effective_rbm_ohms: f64,
    /// Actual native instance TEMP in K; explicit TEMP wins, else ambient + DTEMP.
    pub temperature_kelvin: f64,
    pub nominal_kelvin: f64,
    pub gmin_siemens: f64,
}
/// Complete local current/Jacobian sample, with current entering each node.
#[derive(Debug, Clone)]
pub struct Trial {
    pub currents: Vec<f64>,
    pub jacobian: Vec<f64>,
}
/// Prepared, immutable DC model ownership. Dynamic analysis is intentionally absent.
#[derive(Debug, Clone)]
pub struct Model {
    inner: std::sync::Arc<Prepared>,
}
/// Clones share immutable configuration and serialize trial/recovery ownership.
#[derive(Debug)]
struct Prepared {
    instance: std::sync::Mutex<Option<platform::Instance>>,
    names: Vec<String>,
    profile: Profile,
    intrinsic: [u32; 4],
    lineage: Lineage,
    polarity: i32,
    parameters: Vec<Parameter>,
    temperature: f64,
    gmin: f64,
}
impl Model {
    /// Prepares one trusted native model; process configuration supplies code/log paths.
    pub fn new(
        polarity: i32,
        parameters: &[Parameter],
        temperature: f64,
        gmin: f64,
    ) -> Result<Self, Error> {
        validate(polarity, parameters, temperature, gmin)?;
        let instance = platform::Instance::new(polarity, parameters, temperature, gmin)?;
        let names = instance.names.clone();
        let profile = instance.profile;
        let intrinsic = instance.intrinsic;
        let lineage = instance.lineage();
        Ok(Self {
            inner: std::sync::Arc::new(Prepared {
                instance: std::sync::Mutex::new(Some(instance)),
                names,
                profile,
                intrinsic,
                lineage,
                polarity,
                parameters: parameters.to_vec(),
                temperature,
                gmin,
            }),
        })
    }
    /// Returns every ordered local node, including all internal voltage unknowns.
    pub fn nodes(&self) -> &[String] {
        &self.inner.names
    }
    /// Actual checked post-temperature physical profile.
    pub fn profile(&self) -> Profile {
        self.inner.profile
    }
    /// Native intrinsic C/B/E/substrate-reference aliases in the local vector.
    pub fn intrinsic_nodes(&self) -> [u32; 4] {
        self.inner.intrinsic
    }
    /// Actual compiled source lineage; never guessed from model parameters.
    pub fn lineage(&self) -> Lineage {
        self.inner.lineage
    }
    /// Evaluates a finite complete bias. A failed native trial is never retried or
    /// accepted; its one-shot handle is discarded, preserving later valid trials.
    pub fn evaluate(&self, bias: &[f64]) -> Result<Trial, Error> {
        if bias.len() != self.nodes().len() || bias.iter().any(|v| !v.is_finite()) {
            return Err(Error::InvalidInput(
                "complete finite local bias required".into(),
            ));
        }
        let mut slot = self
            .inner
            .instance
            .lock()
            .unwrap_or_else(std::sync::PoisonError::into_inner);
        if slot.is_none() {
            let instance = platform::Instance::new(
                self.inner.polarity,
                &self.inner.parameters,
                self.inner.temperature,
                self.inner.gmin,
            )?;
            if instance.names != self.inner.names
                || instance.profile != self.inner.profile
                || instance.intrinsic != self.inner.intrinsic
                || instance.lineage() != self.inner.lineage
            {
                return Err(Error::Unavailable(
                    "recreated native topology changed".into(),
                ));
            }
            *slot = Some(instance);
        }
        let result = slot.as_ref().expect("prepared above").evaluate(bias);
        if result.is_err() {
            *slot = None;
        }
        result
    }
}
fn validate(
    polarity: i32,
    parameters: &[Parameter],
    temperature: f64,
    gmin: f64,
) -> Result<(), Error> {
    if !matches!(polarity, -1 | 1)
        || !temperature.is_finite()
        || temperature <= -273.15
        || !gmin.is_finite()
        || gmin < 0.
    {
        return Err(Error::InvalidInput(
            "invalid polarity, Celsius temperature or Gmin".into(),
        ));
    }
    if parameters.len() > 2048 {
        return Err(Error::InvalidInput("too many scalar parameters".into()));
    }
    let mut keys = std::collections::BTreeSet::new();
    for p in parameters {
        if !keys.insert((
            matches!(p.scope, Scope::Instance),
            p.name.to_ascii_lowercase(),
        )) {
            return Err(Error::InvalidInput("duplicate GP parameter key".into()));
        }
        if p.scope == Scope::Model
            && p.name == "level"
            && !matches!(
                p.value,
                Value::Real(1.) | Value::CatalogNumber(1.) | Value::Integer(1)
            )
        {
            return Err(Error::Native {
                code: 4,
                message: "classic Gummel-Poon selector requires LEVEL=1".into(),
            });
        }
        if p.name.is_empty()
            || !p.name.is_ascii()
            || p.name.contains('\0')
            || matches!(p.name.to_ascii_lowercase().as_str(), "npn" | "pnp")
            || matches!(p.value,Value::Real(v)|Value::CatalogNumber(v) if !v.is_finite())
        {
            return Err(Error::InvalidInput("invalid scalar name/value".into()));
        }
    }
    Ok(())
}

#[cfg(all(windows, target_pointer_width = "64"))]
mod platform {
    use super::*;
    use std::{
        ffi::{CString, OsStr, c_void},
        os::windows::ffi::OsStrExt,
        path::PathBuf,
        sync::{Arc, Mutex, MutexGuard, OnceLock},
    };
    type Version = unsafe extern "C" fn() -> u32;
    type Create = unsafe extern "C" fn(i32, *mut *mut c_void) -> i32;
    type Destroy = unsafe extern "C" fn(*mut c_void);
    type Real = unsafe extern "C" fn(*mut c_void, i32, *const u8, f64) -> i32;
    type Integer = unsafe extern "C" fn(*mut c_void, i32, *const u8, i32) -> i32;
    type Prepare = unsafe extern "C" fn(*mut c_void, f64, f64, *mut u32) -> i32;
    type Node = unsafe extern "C" fn(*mut c_void, u32, *mut u8, u32) -> i32;
    type Evaluate =
        unsafe extern "C" fn(*mut c_void, *const f64, u32, *mut f64, u32, *mut f64, u32) -> i32;
    type LastError = unsafe extern "C" fn(*mut c_void, *mut u8, u32) -> i32;
    type Count = unsafe extern "C" fn(i32, *mut u32) -> i32;
    type Info = unsafe extern "C" fn(i32, u32, *mut u8, u32, *mut i32, *mut i32) -> i32;
    type Pin = unsafe extern "C" fn(*mut u8, u32) -> i32;
    type ProfileFn = unsafe extern "C" fn(*mut c_void, u32, *mut Profile) -> i32;
    type Intrinsic = unsafe extern "C" fn(*mut c_void, *mut u32, u32) -> i32;
    #[link(name = "kernel32")]
    unsafe extern "system" {
        fn LoadLibraryExW(path: *const u16, file: *mut c_void, flags: u32) -> *mut c_void;
        fn GetProcAddress(module: *mut c_void, name: *const u8) -> *mut c_void;
    }
    struct Library {
        _module: usize,
        lineage: Lineage,
        serial: Mutex<()>,
        create: Create,
        destroy: Destroy,
        real: Real,
        integer: Integer,
        prepare: Prepare,
        node: Node,
        evaluate: Evaluate,
        error: LastError,
        profile: ProfileFn,
        intrinsic: Intrinsic,
        kinds: [std::collections::BTreeMap<String, i32>; 2],
    }
    static LIBRARY: OnceLock<Result<Arc<Library>, Error>> = OnceLock::new();
    impl Library {
        fn get() -> Result<Arc<Self>, Error> {
            LIBRARY.get_or_init(Self::bind).clone()
        }
        fn lock(&self) -> MutexGuard<'_, ()> {
            self.serial
                .lock()
                .unwrap_or_else(std::sync::PoisonError::into_inner)
        }
        fn bind() -> Result<Arc<Self>, Error> {
            let path = PathBuf::from(std::env::var_os("SPICE_GP_HOST").ok_or_else(|| {
                Error::Unavailable("SPICE_GP_HOST must select a trusted absolute DLL".into())
            })?);
            if !path.is_absolute() || !path.is_file() {
                return Err(Error::Unavailable(
                    "trusted provider DLL unavailable".into(),
                ));
            }
            let mut wide: Vec<u16> = OsStr::new(&path).encode_wide().collect();
            if wide.contains(&0) {
                return Err(Error::InvalidInput("NUL in provider path".into()));
            }
            wide.push(0);
            // SAFETY: path is a terminated Windows string. Only process configuration
            // selects executable code. Keep this trusted module mapped for process
            // lifetime, including failed handshakes, so function pointers never dangle.
            unsafe {
                let module = LoadLibraryExW(wide.as_ptr(), std::ptr::null_mut(), 0x800);
                if module.is_null() {
                    return Err(Error::Unavailable(
                        "could not load Gummel-Poon provider".into(),
                    ));
                }
                macro_rules! bind {
                    ($name:literal,$kind:ty) => {{
                        let p = GetProcAddress(module, concat!("gp_", $name, "\0").as_ptr());
                        if p.is_null() {
                            return Err(Error::Unavailable(
                                concat!("missing Gummel-Poon symbol ", $name).into(),
                            ));
                        }
                        std::mem::transmute::<*mut c_void, $kind>(p)
                    }};
                }
                let version = bind!("abi_version", Version);
                if version() != 0x00010001 {
                    return Err(Error::Unavailable(
                        "Gummel-Poon DC ABI version mismatch".into(),
                    ));
                }
                let lineage = match bind!("source_lineage", Version)() {
                    0x00470110 => Lineage::Ngspice47GummelPoon,
                    _ => {
                        return Err(Error::Unavailable(
                            "unknown Gummel-Poon source lineage".into(),
                        ));
                    }
                };
                let pin = bind!("source_pin", Pin);
                let mut source = [0xff; 64];
                if pin(source.as_mut_ptr(), 64) != 0
                    || decode(&source)? != "e8285746c73a8229cf922487c8ccfcf6bea61bce"
                {
                    return Err(Error::Unavailable("GP source pin mismatch".into()));
                }
                let count = bind!("parameter_count", Count);
                let info = bind!("parameter_info", Info);
                let mut kinds = std::array::from_fn(|_| std::collections::BTreeMap::new());
                for scope in 0..2 {
                    let mut n = u32::MAX;
                    if count(scope, &mut n) != 0 || n > 4096 {
                        return Err(Error::Unavailable("invalid native scalar catalog".into()));
                    }
                    for index in 0..n {
                        let mut text = [0xff; 128];
                        let mut kind = i32::MIN;
                        let mut native_id = i32::MIN;
                        if info(
                            scope,
                            index,
                            text.as_mut_ptr(),
                            128,
                            &mut kind,
                            &mut native_id,
                        ) != 0
                            || !(0..2048).contains(&native_id)
                            || !(1..=3).contains(&kind)
                        {
                            return Err(Error::Unavailable(
                                "invalid native scalar metadata".into(),
                            ));
                        }
                        let name = decode(&text)?;
                        if name.is_empty() || kinds[scope as usize].insert(name, kind).is_some() {
                            return Err(Error::Unavailable(
                                "duplicate native scalar metadata".into(),
                            ));
                        }
                    }
                }
                Ok(Arc::new(Self {
                    _module: module as usize,
                    lineage,
                    serial: Mutex::new(()),
                    create: bind!("create", Create),
                    destroy: bind!("destroy", Destroy),
                    real: bind!("set_real", Real),
                    integer: bind!("set_integer", Integer),
                    prepare: bind!("prepare", Prepare),
                    node: bind!("node_name", Node),
                    evaluate: bind!("evaluate_dc", Evaluate),
                    error: bind!("last_error", LastError),
                    profile: bind!("profile", ProfileFn),
                    intrinsic: bind!("intrinsic_nodes", Intrinsic),
                    kinds,
                }))
            }
        }
        fn check(&self, handle: *mut c_void, code: i32) -> Result<(), Error> {
            if code == 0 {
                return Ok(());
            }
            let mut bytes = [0xff; 512];
            // SAFETY: called under serial lock with an allocated, not-yet-destroyed
            // context and writable capacity matching this bounded array.
            let status = unsafe { (self.error)(handle, bytes.as_mut_ptr(), 512) };
            let message = if status == 0 {
                decode(&bytes).unwrap_or_else(|_| "invalid native diagnostic".into())
            } else {
                "native diagnostic unavailable".into()
            };
            Err(Error::Native { code, message })
        }
    }
    fn decode(bytes: &[u8]) -> Result<String, Error> {
        let end = bytes
            .iter()
            .position(|b| *b == 0)
            .ok_or_else(|| Error::Unavailable("unterminated native text".into()))?;
        String::from_utf8(bytes[..end].to_vec())
            .map_err(|_| Error::Unavailable("invalid native UTF8".into()))
    }
    pub(super) struct Instance {
        library: Arc<Library>,
        handle: usize,
        pub(super) names: Vec<String>,
        pub(super) profile: Profile,
        pub(super) intrinsic: [u32; 4],
    }
    impl fmt::Debug for Instance {
        fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
            f.debug_struct("GummelPoonInstance")
                .field("nodes", &self.names)
                .finish_non_exhaustive()
        }
    }
    impl Instance {
        pub(super) fn lineage(&self) -> Lineage {
            self.library.lineage
        }
        pub(super) fn new(
            polarity: i32,
            parameters: &[Parameter],
            temperature: f64,
            gmin: f64,
        ) -> Result<Self, Error> {
            let library = Library::get()?;
            let mut handle = std::ptr::null_mut();
            let names;
            let mut profile = Profile::default();
            let mut intrinsic = [u32::MAX; 4];
            {
                let _lock = library.lock();
                // SAFETY: all symbols were bound and version-checked before create;
                // only this lock accesses any C context in the loaded module.
                let code = unsafe { (library.create)(polarity, &mut handle) };
                if code != 0 || handle.is_null() {
                    return Err(Error::Native {
                        code,
                        message: "native create failed".into(),
                    });
                }
                let prepared = (|| {
                    for parameter in parameters {
                        // LEVEL=1 selects this family; it is retained in immutable wire inputs,
                        // not a scalar accepted by the upstream BJT setter catalog.
                        if parameter.scope == Scope::Model && parameter.name == "level" {
                            continue;
                        }
                        let name = CString::new(parameter.name.as_str())
                            .map_err(|_| Error::InvalidInput("NUL in parameter".into()))?;
                        let scope = match parameter.scope {
                            Scope::Model => 0,
                            Scope::Instance => 1,
                        };
                        // SAFETY: name is terminated, scalar type matches its entry
                        // point; C performs catalog/type/version admission as well.
                        let value = match parameter.value {
                            Value::CatalogNumber(v) => {
                                match library.kinds[scope as usize].get(&parameter.name).copied() {
                                    Some(1) => Value::Real(v),
                                    Some(2 | 3)
                                        if v.fract() == 0.
                                            && v >= i32::MIN as f64
                                            && v <= i32::MAX as f64 =>
                                    {
                                        Value::Integer(v as i32)
                                    }
                                    Some(_) => {
                                        return Err(Error::InvalidInput(
                                            "nonintegral/out-of-range catalog selector".into(),
                                        ));
                                    }
                                    None => {
                                        return Err(Error::Native {
                                            code: 4,
                                            message: "unknown scalar catalog entry".into(),
                                        });
                                    }
                                }
                            }
                            ref value => value.clone(),
                        };
                        let code = unsafe {
                            match value {
                                Value::Real(v) => {
                                    (library.real)(handle, scope, name.as_ptr().cast(), v)
                                }
                                Value::Integer(v) => {
                                    (library.integer)(handle, scope, name.as_ptr().cast(), v)
                                }
                                Value::CatalogNumber(_) => unreachable!("resolved above"),
                            }
                        };
                        library.check(handle, code)?;
                    }
                    let mut count = u32::MAX;
                    // SAFETY: initialized writable scalar, live exclusive context.
                    library.check(handle, unsafe {
                        (library.prepare)(handle, temperature, gmin, &mut count)
                    })?;
                    if !(4..64).contains(&count) {
                        return Err(Error::Unavailable(
                            "invalid complete native node count".into(),
                        ));
                    }
                    let mut names = Vec::with_capacity(count as usize);
                    for index in 0..count {
                        let mut text = [0xff; 128];
                        // SAFETY: live handle and exact writable buffer capacity.
                        library.check(handle, unsafe {
                            (library.node)(handle, index, text.as_mut_ptr(), 128)
                        })?;
                        let name = decode(&text)?;
                        if name.is_empty() || names.contains(&name) {
                            return Err(Error::Unavailable("invalid native node identity".into()));
                        }
                        names.push(name);
                    }
                    if names[..4] != ["c", "b", "e", "s"] {
                        return Err(Error::Unavailable("native terminal order mismatch".into()));
                    }
                    library.check(handle, unsafe {
                        (library.profile)(
                            handle,
                            std::mem::size_of::<Profile>() as u32,
                            &mut profile,
                        )
                    })?;
                    if profile.nodes != count
                        || profile.states != 34
                        || profile.true_jacobian != 1
                        || profile.charge_available != 0
                        || profile.effective_rb_ohms != profile.effective_rbm_ohms
                    {
                        return Err(Error::Native{code:4,message:"GP requires qualified constant post-temperature base resistance and DC-only profile".into()});
                    }
                    if [
                        profile.effective_rb_ohms,
                        profile.effective_rbm_ohms,
                        profile.temperature_kelvin,
                        profile.nominal_kelvin,
                        profile.gmin_siemens,
                    ]
                    .iter()
                    .any(|v| !v.is_finite())
                        || profile.effective_rb_ohms < 0.
                        || profile.temperature_kelvin <= 0.
                        || profile.nominal_kelvin <= 0.
                        || profile.gmin_siemens != gmin
                    {
                        return Err(Error::Unavailable(
                            "invalid GP physical profile metadata".into(),
                        ));
                    }
                    library.check(handle, unsafe {
                        (library.intrinsic)(handle, intrinsic.as_mut_ptr(), 4)
                    })?;
                    if intrinsic.iter().any(|i| *i >= count) {
                        return Err(Error::Unavailable("invalid GP intrinsic-node map".into()));
                    }
                    Ok(names)
                })();
                names = match prepared {
                    Ok(names) => names,
                    Err(error) => {
                        // SAFETY: cleanup remains inside this lock, so error unwinding
                        // neither leaks the context nor recursively acquires its mutex.
                        unsafe { (library.destroy)(handle) };
                        return Err(error);
                    }
                };
            }
            Ok(Self {
                library,
                handle: handle as usize,
                names,
                profile,
                intrinsic,
            })
        }
        pub(super) fn evaluate(&self, bias: &[f64]) -> Result<Trial, Error> {
            let count = self.names.len();
            let mut currents = vec![f64::NAN; count];
            let mut jacobian = vec![f64::NAN; count * count];
            let _lock = self.library.lock();
            // SAFETY: public validation requires exactly count finite inputs. The
            // two owned output allocations are distinct, correctly sized, and do
            // not alias the input slice. Arc ownership keeps handle/module alive.
            self.library.check(self.handle as *mut c_void, unsafe {
                (self.library.evaluate)(
                    self.handle as *mut c_void,
                    bias.as_ptr(),
                    count as u32,
                    currents.as_mut_ptr(),
                    count as u32,
                    jacobian.as_mut_ptr(),
                    (count * count) as u32,
                )
            })?;
            if currents.iter().chain(&jacobian).any(|v| !v.is_finite()) {
                return Err(Error::Unavailable(
                    "native success omitted/nonfinite output".into(),
                ));
            }
            Ok(Trial { currents, jacobian })
        }
    }
    impl Drop for Instance {
        fn drop(&mut self) {
            let _lock = self.library.lock();
            // SAFETY: the last Arc owns the only destruction; all evaluations hold a
            // live Arc borrow and the same process-wide lock. No context is shared
            // with clients as a pointer, and the module stays mapped permanently.
            unsafe { (self.library.destroy)(self.handle as *mut c_void) };
        }
    }
}

#[cfg(not(all(windows, target_pointer_width = "64")))]
mod platform {
    use super::*;
    #[derive(Debug)]
    pub(super) struct Instance {
        pub(super) names: Vec<String>,
        pub(super) profile: Profile,
        pub(super) intrinsic: [u32; 4],
    }
    impl Instance {
        pub(super) fn lineage(&self) -> Lineage {
            Lineage::Ngspice47GummelPoon
        }
        pub(super) fn new(_: i32, _: &[Parameter], _: f64, _: f64) -> Result<Self, Error> {
            Err(Error::Unavailable(
                "Gummel-Poon Rust binding qualified only on Windows x64".into(),
            ))
        }
        pub(super) fn evaluate(&self, _: &[f64]) -> Result<Trial, Error> {
            Err(Error::Unavailable(
                "Gummel-Poon native platform unavailable".into(),
            ))
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn malformed_scalars_are_rejected_before_loading_code() {
        for name in ["", "a\0b"] {
            assert!(matches!(
                Model::new(
                    1,
                    &[Parameter {
                        scope: Scope::Model,
                        name: name.into(),
                        value: Value::Real(1.)
                    }],
                    27.,
                    1e-12
                ),
                Err(Error::InvalidInput(_))
            ));
        }
        assert!(matches!(
            Model::new(0, &[], 27., 1e-12),
            Err(Error::InvalidInput(_))
        ));
        assert!(matches!(
            Model::new(1, &[], f64::NAN, 1e-12),
            Err(Error::InvalidInput(_))
        ));
        assert!(matches!(
            Model::new(1, &[], 27., -1.),
            Err(Error::InvalidInput(_))
        ));
    }
}
