//! Safe ownership for legacy VBIC DC and an optional fixed-bias F/G/Q/C ABI.
use std::fmt;
/// Compiled model lineage, independently checked through the versioned C ABI.
#[derive(Debug,Clone,Copy,PartialEq,Eq)]
pub enum Lineage { Ngspice47Vbic12 }
impl Lineage {
    /// Stable human-readable identity for reports; card VERSION is a separate input.
    pub fn name(self)->&'static str {match self{Self::Ngspice47Vbic12=>"ngspice47+ VBIC1.2 DC"}}
}
/// Scalar parameter namespace in the upstream compact-model catalog.
#[derive(Debug,Clone,Copy,PartialEq,Eq)]
pub enum Scope { Model, Instance }
/// Exact upstream scalar units are retained; integers are never float-cast silently.
#[derive(Debug,Clone)]
pub enum Value { Real(f64), Integer(i32), CatalogNumber(f64) }
/// Typed model/instance input. This type cannot choose module or diagnostic paths.
#[derive(Debug,Clone)]
pub struct Parameter { pub scope:Scope,pub name:String,pub value:Value }
/// Actionable boundary failures; raw native failures retain their ABI status.
#[derive(Debug,Clone,PartialEq,Eq)]
pub enum Error { InvalidInput(String), Unavailable(String), Native { code:i32,message:String } }
impl fmt::Display for Error { fn fmt(&self,f:&mut fmt::Formatter<'_>)->fmt::Result {write!(f,"{self:?}")} }
impl std::error::Error for Error {}
/// Coordinate meaning, distinct from a physical port-voltage claim.
#[derive(Debug,Clone,Copy,PartialEq,Eq)]
pub enum CoordinateRole { ElectricalPotential, ExcessPhaseState }
/// Complete local DC residual and row-major Jacobian.
#[derive(Debug,Clone)]
pub struct Trial { pub currents:Vec<f64>,pub jacobian:Vec<f64> }
/// Complete immutable fixed-bias storage evaluation in public normalized units.
/// Electrical F/Q rows are A/C; auxiliary F/Q rows are dimensionless/seconds.
/// G and C are full row-major derivatives with respect to the public coordinates.
#[derive(Debug,Clone)]
pub struct DynamicTrial {
    /// Electrical residuals in amperes; normalized auxiliary residuals in 1.
    pub currents:Vec<f64>,
    /// Complete row-major dF/dx in the declared mixed row/coordinate units.
    pub jacobian:Vec<f64>,
    /// Electrical storage in coulombs; normalized auxiliary storage in seconds.
    pub charges:Vec<f64>,
    /// Complete row-major dQ/dx, including cross and auxiliary entries.
    pub capacitance:Vec<f64>,
}
/// Checked additive capability, independent of legacy DC ABI availability.
#[derive(Debug,Clone,Copy,PartialEq)]
pub struct DynamicCapability {
    /// Optional charge ABI version, distinct from the legacy DC ABI.
    pub version:u32,
    /// Complete ordered local coordinate count, including private states.
    pub coordinate_count:usize,
    /// Fixed one-ampere normalization; all other references are refused.
    pub reference_current_amperes:f64,
}
/// Fixed-width native layout. The facade owns proof-to-public normalization;
/// the host validates it and never applies a second unit transformation.
#[repr(C)]
#[derive(Debug,Clone,Copy)]
struct QcInfo {struct_bytes:u32,coordinate_count:u32,capability_bits:u32,coordinate_convention:u32,row_convention:u32,policy_flags:u32,reference_current_amperes:f64}
fn validate_qc_info(info:QcInfo,count:usize)->Result<DynamicCapability,Error>{
 if info.struct_bytes!=32||info.coordinate_count as usize!=count||info.capability_bits!=1||info.coordinate_convention!=1||info.row_convention!=1||info.policy_flags!=3||info.reference_current_amperes!=1. {
  return Err(Error::Unavailable("unsupported VBIC public-normalized charge metadata".into()));
 }
 Ok(DynamicCapability{version:0x00010000,coordinate_count:count,reference_current_amperes:1.})
}
/// Immutable model ownership; optional fixed-bias storage is distinct from an integrator.
#[derive(Debug,Clone)]
pub struct Model { inner:std::sync::Arc<Prepared> }
/// Clones share immutable configuration and serialize trial/recovery ownership.
#[derive(Debug)]
struct Prepared {
    instance:std::sync::Mutex<Option<platform::Instance>>,
    names:Vec<String>, roles:Vec<CoordinateRole>, lineage:Lineage, dynamic:Result<Option<DynamicCapability>,Error>, polarity:i32, parameters:Vec<Parameter>, temperature:f64, gmin:f64,
}
impl Model {
    /// Prepares one trusted native model; process configuration supplies code/log paths.
    pub fn new(polarity:i32,parameters:&[Parameter],temperature:f64,gmin:f64)->Result<Self,Error> {
        validate(polarity,parameters,temperature,gmin)?;
        let instance=platform::Instance::new(polarity,parameters,temperature,gmin)?;
        let names=instance.names.clone();let roles=instance.roles.clone();let lineage=instance.lineage();
        let dynamic=instance.dynamic_capability();
        Ok(Self{inner:std::sync::Arc::new(Prepared{instance:std::sync::Mutex::new(Some(instance)),names,roles,lineage,dynamic,polarity,parameters:parameters.to_vec(),temperature,gmin})})
    }
    /// Returns every ordered local node, including all internal voltage unknowns.
    pub fn nodes(&self)->&[String] { &self.inner.names }
    /// Ordered electrical-potential versus normalized excess-phase coordinates.
    pub fn roles(&self)->&[CoordinateRole] { &self.inner.roles }
    /// Actual compiled source lineage; never guessed from model parameters.
    pub fn lineage(&self)->Lineage {self.inner.lineage}
    /// Returns absent for an ABI1-only module; malformed advertised capability
    /// is an explicit dynamic error while the same model remains usable for DC.
    pub fn dynamic_capability(&self)->Result<Option<DynamicCapability>,Error>{self.inner.dynamic.clone()}
    /// Evaluates all F/G/Q/C at one bias without native integration or history.
    /// Failed native trials are not retried; accepted history belongs to callers.
    pub fn evaluate_dynamic(&self,bias:&[f64])->Result<DynamicTrial,Error>{
        if bias.len()!=self.nodes().len()||bias.iter().any(|v|!v.is_finite()){return Err(Error::InvalidInput("complete finite local bias required".into()));}
        self.dynamic_capability()?.ok_or_else(||Error::Unavailable("VBIC provider has no charge extension".into()))?;
        let mut slot=self.inner.instance.lock().unwrap_or_else(std::sync::PoisonError::into_inner);
        if slot.is_none(){
            let instance=platform::Instance::new(self.inner.polarity,&self.inner.parameters,self.inner.temperature,self.inner.gmin)?;
            if instance.names!=self.inner.names||instance.roles!=self.inner.roles||instance.lineage()!=self.inner.lineage||instance.dynamic_capability()!=self.inner.dynamic{return Err(Error::Unavailable("recreated native dynamic topology/capability changed".into()));}
            *slot=Some(instance);
        }
        // A prior DC-only recovery may have recreated the shared handle. Check
        // its complete dynamic identity without poisoning usable legacy DC.
        if slot.as_ref().expect("prepared above").dynamic_capability()!=self.inner.dynamic {
            return Err(Error::Unavailable("native dynamic capability changed".into()));
        }
        let result=slot.as_ref().expect("prepared above").evaluate_dynamic(bias);
        if result.is_err(){*slot=None;}
        result
    }
    /// Evaluates a finite complete coordinate vector. A failed native trial is never retried or
    /// accepted; its one-shot handle is discarded, preserving later valid trials.
    pub fn evaluate(&self,bias:&[f64])->Result<Trial,Error> {
        if bias.len()!=self.nodes().len()||bias.iter().any(|v|!v.is_finite()) {return Err(Error::InvalidInput("complete finite local bias required".into()));}
        let mut slot=self.inner.instance.lock().unwrap_or_else(std::sync::PoisonError::into_inner);
        if slot.is_none() {
            let instance=platform::Instance::new(self.inner.polarity,&self.inner.parameters,self.inner.temperature,self.inner.gmin)?;
            if instance.names!=self.inner.names||instance.roles!=self.inner.roles||instance.lineage()!=self.inner.lineage {return Err(Error::Unavailable("recreated native topology changed".into()));}
            *slot=Some(instance);
        }
        let result=slot.as_ref().expect("prepared above").evaluate(bias);
        if result.is_err(){*slot=None;}
        result
    }
}
fn validate(polarity:i32,parameters:&[Parameter],temperature:f64,gmin:f64)->Result<(),Error> {
    if !matches!(polarity,-1|1)||!temperature.is_finite()||temperature<=-273.15||!gmin.is_finite()||gmin<0. {return Err(Error::InvalidInput("invalid polarity, Celsius temperature or Gmin".into()));}
    if parameters.len()>2048{return Err(Error::InvalidInput("too many scalar parameters".into()));}
    for p in parameters {
        if p.name.is_empty()||!p.name.is_ascii()||p.name.contains('\0')||matches!(p.value,Value::Real(v)|Value::CatalogNumber(v) if !v.is_finite()){return Err(Error::InvalidInput("invalid scalar name/value".into()));}
    }
    Ok(())
}

#[cfg(all(windows,target_pointer_width="64"))]
mod platform {
    use super::*;
    use std::{ffi::{c_void,CString,OsStr},os::windows::ffi::OsStrExt,path::PathBuf,sync::{Arc,Mutex,MutexGuard,OnceLock},sync::atomic::{AtomicU64,Ordering}};
    type Version=unsafe extern "C" fn()->u32;
    type Create=unsafe extern "C" fn(i32,*const u8,*mut *mut c_void)->i32;
    type Destroy=unsafe extern "C" fn(*mut c_void);
    type Real=unsafe extern "C" fn(*mut c_void,i32,*const u8,f64)->i32;
    type Integer=unsafe extern "C" fn(*mut c_void,i32,*const u8,i32)->i32;
    type Prepare=unsafe extern "C" fn(*mut c_void,f64,f64,*mut u32)->i32;
    type Node=unsafe extern "C" fn(*mut c_void,u32,*mut u8,u32)->i32;
    type Evaluate=unsafe extern "C" fn(*mut c_void,*const f64,u32,*mut f64,u32,*mut f64,u32)->i32;
    type NodeRole=unsafe extern "C" fn(*mut c_void,u32,*mut i32)->i32;
    type LastError=unsafe extern "C" fn(*mut c_void,*mut u8,u32)->i32;
    type Count=unsafe extern "C" fn(i32,*mut u32)->i32;
    type Info=unsafe extern "C" fn(i32,u32,*mut u8,u32,*mut i32)->i32;
    type QcGetInfo=unsafe extern "C" fn(*mut c_void,u32,*mut QcInfo)->i32;
    type EvaluateDynamic=unsafe extern "C" fn(*mut c_void,*const f64,u32,*mut f64,u32,*mut f64,u32,*mut f64,u32,*mut f64,u32)->i32;
    #[derive(Clone,Copy)]
    struct QcApi {info:QcGetInfo,evaluate:EvaluateDynamic}
    #[link(name="kernel32")]
    unsafe extern "system" {
        fn LoadLibraryExW(path:*const u16,file:*mut c_void,flags:u32)->*mut c_void;
        fn GetProcAddress(module:*mut c_void,name:*const u8)->*mut c_void;
    }
    struct Library { _module:usize,lineage:Lineage,qc:Result<Option<QcApi>,Error>,serial:Mutex<()>,create:Create,destroy:Destroy,real:Real,integer:Integer,prepare:Prepare,node:Node,role:NodeRole,evaluate:Evaluate,error:LastError,kinds:[std::collections::BTreeMap<String,i32>;2] }
    static LIBRARY:OnceLock<Result<Arc<Library>,Error>>=OnceLock::new();
    static LOG_SEQUENCE:AtomicU64=AtomicU64::new(0);
    impl Library {
        fn get()->Result<Arc<Self>,Error>{LIBRARY.get_or_init(Self::bind).clone()}
        fn lock(&self)->MutexGuard<'_,()>{self.serial.lock().unwrap_or_else(std::sync::PoisonError::into_inner)}
        fn bind()->Result<Arc<Self>,Error>{
            let path=PathBuf::from(std::env::var_os("SPICE_VBIC_HOST").ok_or_else(||Error::Unavailable("SPICE_VBIC_HOST must select a trusted absolute DLL".into()))?);
            if !path.is_absolute()||!path.is_file(){return Err(Error::Unavailable("trusted provider DLL unavailable".into()));}
            let mut wide:Vec<u16>=OsStr::new(&path).encode_wide().collect();if wide.contains(&0){return Err(Error::InvalidInput("NUL in provider path".into()));}wide.push(0);
            // SAFETY: path is a terminated Windows string. Only process configuration
            // selects executable code. Keep this trusted module mapped for process
            // lifetime, including failed handshakes, so function pointers never dangle.
            unsafe {
                let module=LoadLibraryExW(wide.as_ptr(),std::ptr::null_mut(),0x800);
                if module.is_null(){return Err(Error::Unavailable("could not load VBIC provider".into()));}
                macro_rules! bind {($name:literal,$kind:ty)=>{{let p=GetProcAddress(module,concat!("vbic_",$name,"\0").as_ptr());if p.is_null(){return Err(Error::Unavailable(concat!("missing VBIC symbol ",$name).into()));}std::mem::transmute::<*mut c_void,$kind>(p)}};}
                let version=bind!("abi_version",Version);if version()!=0x00010000{return Err(Error::Unavailable("VBIC DC ABI version mismatch".into()));}
                let lineage=match bind!("source_lineage",Version)(){0x00470112=>Lineage::Ngspice47Vbic12,_=>return Err(Error::Unavailable("unknown VBIC source lineage".into()))};
                let count=bind!("parameter_count",Count);let info=bind!("parameter_info",Info);
                let mut kinds=std::array::from_fn(|_|std::collections::BTreeMap::new());
                for scope in 0..2 {let mut n=u32::MAX;if count(scope,&mut n)!=0||n>4096{return Err(Error::Unavailable("invalid native scalar catalog".into()));}
                    for index in 0..n {let mut text=[0xff;128];let mut kind=i32::MIN;if info(scope,index,text.as_mut_ptr(),128,&mut kind)!=0||!(1..=3).contains(&kind){return Err(Error::Unavailable("invalid native scalar metadata".into()));}let name=decode(&text)?;if name.is_empty()||kinds[scope as usize].insert(name,kind).is_some(){return Err(Error::Unavailable("duplicate native scalar metadata".into()));}}
                }
                // Optional symbols are one capability group. A broken extension
                // is retained as a dynamic error, never a legacy DC bind error.
                let qc=(||{
                    let symbols=[c"vbic_qc_abi_version",c"vbic_qc_capabilities",c"vbic_qc_get_info_v1",c"vbic_evaluate_fq_v1"]
                        .map(|name|GetProcAddress(module,name.as_ptr().cast()));
                    if symbols.iter().all(|p|p.is_null()){return Ok(None);}
                    if symbols.iter().any(|p|p.is_null()){return Err(Error::Unavailable("partial VBIC charge extension".into()));}
                    let version=std::mem::transmute::<*mut c_void,Version>(symbols[0]);
                    let capabilities=std::mem::transmute::<*mut c_void,Version>(symbols[1]);
                    if version()!=0x00010000||capabilities()!=1{return Err(Error::Unavailable("VBIC charge extension version/capability mismatch".into()));}
                    Ok(Some(QcApi{info:std::mem::transmute::<*mut c_void,QcGetInfo>(symbols[2]),evaluate:std::mem::transmute::<*mut c_void,EvaluateDynamic>(symbols[3])}))
                })();
                Ok(Arc::new(Self{_module:module as usize,lineage,qc,serial:Mutex::new(()),create:bind!("create",Create),destroy:bind!("destroy",Destroy),real:bind!("set_real",Real),integer:bind!("set_integer",Integer),prepare:bind!("prepare",Prepare),node:bind!("node_name",Node),role:bind!("node_role",NodeRole),evaluate:bind!("evaluate_dc",Evaluate),error:bind!("last_error",LastError),kinds}))
            }
        }
        fn check(&self,handle:*mut c_void,code:i32)->Result<(),Error>{
            if code==0{return Ok(());}
            let mut bytes=[0xff;512];
            // SAFETY: called under serial lock with an allocated, not-yet-destroyed
            // context and writable capacity matching this bounded array.
            let status=unsafe{(self.error)(handle,bytes.as_mut_ptr(),512)};
            let message=if status==0{decode(&bytes).unwrap_or_else(|_|"invalid native diagnostic".into())}else{"native diagnostic unavailable".into()};
            Err(Error::Native{code,message})
        }
    }
    fn decode(bytes:&[u8])->Result<String,Error>{
        let end=bytes.iter().position(|b|*b==0).ok_or_else(||Error::Unavailable("unterminated native text".into()))?;
        String::from_utf8(bytes[..end].to_vec()).map_err(|_|Error::Unavailable("invalid native UTF8".into()))
    }
    fn log_path()->Result<CString,Error>{
        let root=PathBuf::from(std::env::var_os("SPICE_VBIC_LOG_ROOT").ok_or_else(||Error::Unavailable("existing diagnostic artifact directory required".into()))?);
        let allowed=PathBuf::from(std::env::var_os("CODEX_ARTIFACT_ROOT").unwrap_or_else(||"E:/Artifacts".into()));
        if !root.is_absolute()||!root.is_dir()||!allowed.is_dir(){return Err(Error::Unavailable("diagnostic artifact root unavailable".into()));}
        let physical=root.canonicalize().map_err(|e|Error::Unavailable(e.to_string()))?;
        let allowed=allowed.canonicalize().map_err(|e|Error::Unavailable(e.to_string()))?;
        let p=physical.to_string_lossy().to_ascii_lowercase();let a=allowed.to_string_lossy().to_ascii_lowercase();
        if p!=a&&!p.starts_with(&(a.trim_end_matches('\\').to_owned()+"\\")){return Err(Error::InvalidInput("diagnostics must stay under artifact root".into()));}
        let base=physical.to_string_lossy();let base=base.strip_prefix("\\\\?\\").unwrap_or(&base);
        if !base.is_ascii(){return Err(Error::Unavailable("Unicode native diagnostic paths are not qualified".into()));}
        let epoch=std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_err(|e|Error::Unavailable(e.to_string()))?.as_nanos();
        let sequence=LOG_SEQUENCE.fetch_add(1,Ordering::Relaxed);
        CString::new(PathBuf::from(base).join(format!("bsim482-{}-{epoch}-{sequence}.log",std::process::id())).to_string_lossy().as_bytes()).map_err(|_|Error::InvalidInput("NUL in diagnostic path".into()))
    }
    pub(super) struct Instance { library:Arc<Library>,handle:usize,pub(super) names:Vec<String>,pub(super) roles:Vec<CoordinateRole> }
    impl fmt::Debug for Instance {fn fmt(&self,f:&mut fmt::Formatter<'_>)->fmt::Result{f.debug_struct("VbicInstance").field("nodes",&self.names).finish_non_exhaustive()}}
    impl Instance {
        pub(super) fn lineage(&self)->Lineage {self.library.lineage}
        pub(super) fn dynamic_capability(&self)->Result<Option<DynamicCapability>,Error>{
            let Some(qc)=self.library.qc.clone()? else{return Ok(None)};
            let mut info=QcInfo{struct_bytes:0,coordinate_count:0,capability_bits:0,coordinate_convention:0,row_convention:0,policy_flags:0,reference_current_amperes:f64::NAN};
            let _lock=self.library.lock();
            // SAFETY: a live prepared context and exact repr(C) writable layout;
            // query/evaluation/destruction share the same module-global lock.
            self.library.check(self.handle as *mut c_void,unsafe{(qc.info)(self.handle as *mut c_void,32,&mut info)})
                .map_err(|error|Error::Unavailable(format!("VBIC charge metadata query failed: {error}")))?;
            validate_qc_info(info,self.names.len()).map(Some)
        }
        pub(super) fn new(polarity:i32,parameters:&[Parameter],temperature:f64,gmin:f64)->Result<Self,Error>{
            let library=Library::get()?;let path=log_path()?;let mut handle=std::ptr::null_mut();let (names,roles);
            {
                let _lock=library.lock();
                // SAFETY: all symbols were bound and version-checked before create;
                // only this lock accesses any C context in the loaded module.
                let code=unsafe{(library.create)(polarity,path.as_ptr().cast(),&mut handle)};
                if code!=0||handle.is_null(){return Err(Error::Native{code,message:"native create failed".into()});}
                let prepared=(||{
                    for parameter in parameters {
                        let name=CString::new(parameter.name.as_str()).map_err(|_|Error::InvalidInput("NUL in parameter".into()))?;
                        let scope=match parameter.scope{Scope::Model=>0,Scope::Instance=>1};
                        // SAFETY: name is terminated, scalar type matches its entry
                        // point; C performs catalog/type/version admission as well.
                        let value=match parameter.value {Value::CatalogNumber(v)=>{
                            match library.kinds[scope as usize].get(&parameter.name).copied(){Some(1)=>Value::Real(v),Some(2|3) if v.fract()==0.&&v>=i32::MIN as f64&&v<=i32::MAX as f64=>Value::Integer(v as i32),Some(_)=>return Err(Error::InvalidInput("nonintegral/out-of-range catalog selector".into())),None=>return Err(Error::Native{code:4,message:"unknown scalar catalog entry".into()})}
                        },ref value=>value.clone()};
                        let code=unsafe{match value{Value::Real(v)=>(library.real)(handle,scope,name.as_ptr().cast(),v),Value::Integer(v)=>(library.integer)(handle,scope,name.as_ptr().cast(),v),Value::CatalogNumber(_)=>unreachable!("resolved above")}};
                        library.check(handle,code)?;
                    }
                    let mut count=u32::MAX;
                    // SAFETY: initialized writable scalar, live exclusive context.
                    library.check(handle,unsafe{(library.prepare)(handle,temperature,gmin,&mut count)})?;
                    if !(4..64).contains(&count){return Err(Error::Unavailable("invalid complete native node count".into()));}
                    let mut names=Vec::with_capacity(count as usize);
                    for index in 0..count {
                        let mut text=[0xff;128];
                        // SAFETY: live handle and exact writable buffer capacity.
                        library.check(handle,unsafe{(library.node)(handle,index,text.as_mut_ptr(),128)})?;
                        let name=decode(&text)?;if name.is_empty()||names.contains(&name){return Err(Error::Unavailable("invalid native node identity".into()));}names.push(name);
                    }
                    if names[..4]!=["c","b","e","s"]{return Err(Error::Unavailable("native terminal order mismatch".into()));}
                    let mut roles=Vec::with_capacity(count as usize);
                    for index in 0..count {let mut role=-1;
                        // SAFETY: ready live handle and writable integer under library lock.
                        library.check(handle,unsafe{(library.role)(handle,index,&mut role)})?;
                        roles.push(match role{0=>CoordinateRole::ElectricalPotential,1 if index>=4=>CoordinateRole::ExcessPhaseState,_=>return Err(Error::Unavailable("invalid native coordinate role".into()))});}
                    Ok((names,roles))
                })();
                (names,roles)=match prepared {Ok(names)=>names,Err(error)=>{
                    // SAFETY: cleanup remains inside this lock, so error unwinding
                    // neither leaks the context nor recursively acquires its mutex.
                    unsafe{(library.destroy)(handle)};return Err(error);
                }};
            }
            Ok(Self{library,handle:handle as usize,names,roles})
        }
        pub(super) fn evaluate(&self,bias:&[f64])->Result<Trial,Error>{
            let count=self.names.len();let mut currents=vec![f64::NAN;count];let mut jacobian=vec![f64::NAN;count*count];let _lock=self.library.lock();
            // SAFETY: public validation requires exactly count finite inputs. The
            // two owned output allocations are distinct, correctly sized, and do
            // not alias the input slice. Arc ownership keeps handle/module alive.
            self.library.check(self.handle as *mut c_void,unsafe{(self.library.evaluate)(self.handle as *mut c_void,bias.as_ptr(),count as u32,currents.as_mut_ptr(),count as u32,jacobian.as_mut_ptr(),(count*count) as u32)})?;
            if currents.iter().chain(&jacobian).any(|v|!v.is_finite()){return Err(Error::Unavailable("native success omitted/nonfinite output".into()));}
            Ok(Trial{currents,jacobian})
        }
        pub(super) fn evaluate_dynamic(&self,bias:&[f64])->Result<DynamicTrial,Error>{
            let qc=self.library.qc.clone()?.ok_or_else(||Error::Unavailable("VBIC charge extension absent".into()))?;
            let n=self.names.len();let mut currents=vec![f64::NAN;n];let mut jacobian=vec![f64::NAN;n*n];let mut charges=vec![f64::NAN;n];let mut capacitance=vec![f64::NAN;n*n];
            let _lock=self.library.lock();
            // SAFETY: exact complete validated input and four disjoint owned
            // buffers. Native metadata/ABI and normalized convention were checked.
            self.library.check(self.handle as *mut c_void,unsafe{(qc.evaluate)(self.handle as *mut c_void,bias.as_ptr(),n as u32,currents.as_mut_ptr(),n as u32,jacobian.as_mut_ptr(),(n*n) as u32,charges.as_mut_ptr(),n as u32,capacitance.as_mut_ptr(),(n*n) as u32)})?;
            if currents.iter().chain(&jacobian).chain(&charges).chain(&capacitance).any(|v|!v.is_finite()){return Err(Error::Unavailable("native charge success omitted/nonfinite output".into()));}
            Ok(DynamicTrial{currents,jacobian,charges,capacitance})
        }
    }
    impl Drop for Instance {fn drop(&mut self){let _lock=self.library.lock();
        // SAFETY: the last Arc owns the only destruction; all evaluations hold a
        // live Arc borrow and the same process-wide lock. No context is shared
        // with clients as a pointer, and the module stays mapped permanently.
        unsafe{(self.library.destroy)(self.handle as *mut c_void)};
    }}
}

#[cfg(not(all(windows,target_pointer_width="64")))]
mod platform {
    use super::*;
    #[derive(Debug)]pub(super) struct Instance{pub(super) names:Vec<String>,pub(super) roles:Vec<CoordinateRole>}
    impl Instance {
        pub(super) fn lineage(&self)->Lineage {Lineage::Ngspice47Vbic12}
        pub(super) fn new(_:i32,_:&[Parameter],_:f64,_:f64)->Result<Self,Error>{Err(Error::Unavailable("VBIC Rust binding qualified only on Windows x64".into()))}
        pub(super) fn evaluate(&self,_:&[f64])->Result<Trial,Error>{Err(Error::Unavailable("VBIC native platform unavailable".into()))}
        pub(super) fn dynamic_capability(&self)->Result<Option<DynamicCapability>,Error>{Err(Error::Unavailable("VBIC native platform unavailable".into()))}
        pub(super) fn evaluate_dynamic(&self,_:&[f64])->Result<DynamicTrial,Error>{Err(Error::Unavailable("VBIC native platform unavailable".into()))}
    }
}

#[cfg(test)]mod tests {
    use super::*;
    /// Exercises real complete-node ownership rather than an alternate solver.
    #[test]
    #[ignore = "requires an explicitly configured trusted VBIC DLL and E: diagnostic root"]
    fn native_topology_clones_and_failed_inputs_preserve_trials(){
        let parameters=[("rcx",10.),("rci",60.),("rbx",10.),("rbi",40.),("re",2.),("rs",20.),("rbp",40.),("td",2e-11)]
            .map(|(name,value)|Parameter{scope:Scope::Model,name:name.into(),value:Value::Real(value)});
        let model=Model::new(1,&parameters,27.,1e-12).expect("native model");
        assert_eq!(model.nodes().len(),13);
        assert_eq!(model.roles().iter().filter(|&&r|r==CoordinateRole::ExcessPhaseState).count(),2);
        let bias=vec![0.;model.nodes().len()];
        let before=model.evaluate(&bias).expect("complete trial");
        assert!(before.jacobian.iter().any(|v|v.abs()>0.));
        assert!(model.evaluate(&[0.;4]).is_err());
        let mut bad=bias.clone();bad[4]=f64::NAN;assert!(model.evaluate(&bad).is_err());
        let clone=model.clone();let other=std::thread::spawn(move||clone.evaluate(&bias).unwrap()).join().unwrap();
        assert_eq!(before.currents,other.currents);assert_eq!(before.jacobian,other.jacobian);
    }
    #[test]fn malformed_scalars_are_rejected_before_loading_code(){
        for name in ["","a\0b"] {assert!(matches!(Model::new(1,&[Parameter{scope:Scope::Model,name:name.into(),value:Value::Real(1.)}],27.,1e-12),Err(Error::InvalidInput(_))));}
        assert!(matches!(Model::new(0,&[],27.,1e-12),Err(Error::InvalidInput(_))));
        assert!(matches!(Model::new(1,&[],f64::NAN,1e-12),Err(Error::InvalidInput(_))));
        assert!(matches!(Model::new(1,&[],27.,-1.),Err(Error::InvalidInput(_))));
    }
}

#[cfg(test)]
mod qc_tests;
