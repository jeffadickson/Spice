//! Safe ownership boundary for the trusted, DC-only exact BSIM4 device ABI.
use std::fmt;
/// Compiled model lineage, independently checked through the versioned C ABI.
#[derive(Debug,Clone,Copy,PartialEq,Eq)]
pub enum Lineage { Berkeley482, Ngspice47Bsim483 }
impl Lineage {
    /// Stable human-readable identity for reports; card VERSION is a separate input.
    pub fn name(self)->&'static str {match self{Self::Berkeley482=>"Berkeley BSIM4 4.8.2",Self::Ngspice47Bsim483=>"ngspice47+ BSIM4 4.8.3 compatibility (VERSION=4.82)"}}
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
/// Complete local current/Jacobian sample, with current entering each node.
#[derive(Debug,Clone)]
pub struct Trial { pub currents:Vec<f64>,pub jacobian:Vec<f64> }
/// Prepared, immutable DC model ownership. Dynamic analysis is intentionally absent.
#[derive(Debug,Clone)]
pub struct Model { inner:std::sync::Arc<Prepared> }
/// Clones share immutable configuration and serialize trial/recovery ownership.
#[derive(Debug)]
struct Prepared {
    instance:std::sync::Mutex<Option<platform::Instance>>,
    names:Vec<String>, lineage:Lineage, polarity:i32, parameters:Vec<Parameter>, temperature:f64, gmin:f64,
}
impl Model {
    /// Prepares one trusted native model; process configuration supplies code/log paths.
    pub fn new(polarity:i32,parameters:&[Parameter],temperature:f64,gmin:f64)->Result<Self,Error> {
        validate(polarity,parameters,temperature,gmin)?;
        let instance=platform::Instance::new(polarity,parameters,temperature,gmin)?;
        let names=instance.names.clone();let lineage=instance.lineage();
        Ok(Self{inner:std::sync::Arc::new(Prepared{instance:std::sync::Mutex::new(Some(instance)),names,lineage,polarity,parameters:parameters.to_vec(),temperature,gmin})})
    }
    /// Returns every ordered local node, including all internal voltage unknowns.
    pub fn nodes(&self)->&[String] { &self.inner.names }
    /// Actual compiled source lineage; never guessed from model parameters.
    pub fn lineage(&self)->Lineage {self.inner.lineage}
    /// Evaluates a finite complete bias. A failed native trial is never retried or
    /// accepted; its one-shot handle is discarded, preserving later valid trials.
    pub fn evaluate(&self,bias:&[f64])->Result<Trial,Error> {
        if bias.len()!=self.nodes().len()||bias.iter().any(|v|!v.is_finite()) {return Err(Error::InvalidInput("complete finite local bias required".into()));}
        let mut slot=self.inner.instance.lock().unwrap_or_else(std::sync::PoisonError::into_inner);
        if slot.is_none() {
            let instance=platform::Instance::new(self.inner.polarity,&self.inner.parameters,self.inner.temperature,self.inner.gmin)?;
            if instance.names!=self.inner.names||instance.lineage()!=self.inner.lineage {return Err(Error::Unavailable("recreated native topology changed".into()));}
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
    type LastError=unsafe extern "C" fn(*mut c_void,*mut u8,u32)->i32;
    type Count=unsafe extern "C" fn(i32,*mut u32)->i32;
    type Info=unsafe extern "C" fn(i32,u32,*mut u8,u32,*mut i32)->i32;
    #[link(name="kernel32")]
    unsafe extern "system" {
        fn LoadLibraryExW(path:*const u16,file:*mut c_void,flags:u32)->*mut c_void;
        fn GetProcAddress(module:*mut c_void,name:*const u8)->*mut c_void;
    }
    struct Library { _module:usize,lineage:Lineage,serial:Mutex<()>,create:Create,destroy:Destroy,real:Real,integer:Integer,prepare:Prepare,node:Node,evaluate:Evaluate,error:LastError,kinds:[std::collections::BTreeMap<String,i32>;2] }
    static LIBRARY:OnceLock<Result<Arc<Library>,Error>>=OnceLock::new();
    static LOG_SEQUENCE:AtomicU64=AtomicU64::new(0);
    impl Library {
        fn get()->Result<Arc<Self>,Error>{LIBRARY.get_or_init(Self::bind).clone()}
        fn lock(&self)->MutexGuard<'_,()>{self.serial.lock().unwrap_or_else(std::sync::PoisonError::into_inner)}
        fn bind()->Result<Arc<Self>,Error>{
            let path=PathBuf::from(std::env::var_os("SPICE_BSIM482_HOST").ok_or_else(||Error::Unavailable("SPICE_BSIM482_HOST must select a trusted absolute DLL".into()))?);
            if !path.is_absolute()||!path.is_file(){return Err(Error::Unavailable("trusted provider DLL unavailable".into()));}
            let mut wide:Vec<u16>=OsStr::new(&path).encode_wide().collect();if wide.contains(&0){return Err(Error::InvalidInput("NUL in provider path".into()));}wide.push(0);
            // SAFETY: path is a terminated Windows string. Only process configuration
            // selects executable code. Keep this trusted module mapped for process
            // lifetime, including failed handshakes, so function pointers never dangle.
            unsafe {
                let module=LoadLibraryExW(wide.as_ptr(),std::ptr::null_mut(),0x800);
                if module.is_null(){return Err(Error::Unavailable("could not load BSIM4 provider".into()));}
                macro_rules! bind {($name:literal,$kind:ty)=>{{let p=GetProcAddress(module,concat!("bsim482_",$name,"\0").as_ptr());if p.is_null(){return Err(Error::Unavailable(concat!("missing BSIM4 symbol ",$name).into()));}std::mem::transmute::<*mut c_void,$kind>(p)}};}
                let version=bind!("abi_version",Version);if version()!=0x00010001{return Err(Error::Unavailable("BSIM4 DC ABI version mismatch".into()));}
                let lineage=match bind!("source_lineage",Version)(){0x00000482=>Lineage::Berkeley482,0x00470483=>Lineage::Ngspice47Bsim483,_=>return Err(Error::Unavailable("unknown BSIM4 source lineage".into()))};
                let count=bind!("parameter_count",Count);let info=bind!("parameter_info",Info);
                let mut kinds=std::array::from_fn(|_|std::collections::BTreeMap::new());
                for scope in 0..2 {let mut n=u32::MAX;if count(scope,&mut n)!=0||n>4096{return Err(Error::Unavailable("invalid native scalar catalog".into()));}
                    for index in 0..n {let mut text=[0xff;128];let mut kind=i32::MIN;if info(scope,index,text.as_mut_ptr(),128,&mut kind)!=0||!(1..=3).contains(&kind){return Err(Error::Unavailable("invalid native scalar metadata".into()));}let name=decode(&text)?;if name.is_empty()||kinds[scope as usize].insert(name,kind).is_some(){return Err(Error::Unavailable("duplicate native scalar metadata".into()));}}
                }
                Ok(Arc::new(Self{_module:module as usize,lineage,serial:Mutex::new(()),create:bind!("create",Create),destroy:bind!("destroy",Destroy),real:bind!("set_real",Real),integer:bind!("set_integer",Integer),prepare:bind!("prepare",Prepare),node:bind!("node_name",Node),evaluate:bind!("evaluate_dc",Evaluate),error:bind!("last_error",LastError),kinds}))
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
        let root=PathBuf::from(std::env::var_os("SPICE_BSIM482_LOG_ROOT").ok_or_else(||Error::Unavailable("existing diagnostic artifact directory required".into()))?);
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
    pub(super) struct Instance { library:Arc<Library>,handle:usize,pub(super) names:Vec<String> }
    impl fmt::Debug for Instance {fn fmt(&self,f:&mut fmt::Formatter<'_>)->fmt::Result{f.debug_struct("Bsim482Instance").field("nodes",&self.names).finish_non_exhaustive()}}
    impl Instance {
        pub(super) fn lineage(&self)->Lineage {self.library.lineage}
        pub(super) fn new(polarity:i32,parameters:&[Parameter],temperature:f64,gmin:f64)->Result<Self,Error>{
            let library=Library::get()?;let path=log_path()?;let mut handle=std::ptr::null_mut();let names;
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
                    if names[..4]!=["d","g","s","b"]{return Err(Error::Unavailable("native terminal order mismatch".into()));}Ok(names)
                })();
                names=match prepared {Ok(names)=>names,Err(error)=>{
                    // SAFETY: cleanup remains inside this lock, so error unwinding
                    // neither leaks the context nor recursively acquires its mutex.
                    unsafe{(library.destroy)(handle)};return Err(error);
                }};
            }
            Ok(Self{library,handle:handle as usize,names})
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
    #[derive(Debug)]pub(super) struct Instance{pub(super) names:Vec<String>}
    impl Instance {
        pub(super) fn lineage(&self)->Lineage {Lineage::Berkeley482}
        pub(super) fn new(_:i32,_:&[Parameter],_:f64,_:f64)->Result<Self,Error>{Err(Error::Unavailable("BSIM4 Rust binding qualified only on Windows x64".into()))}
        pub(super) fn evaluate(&self,_:&[f64])->Result<Trial,Error>{Err(Error::Unavailable("BSIM4 native platform unavailable".into()))}
    }
}

#[cfg(test)]mod tests {
    use super::*;
    #[test]fn malformed_scalars_are_rejected_before_loading_code(){
        for name in ["","a\0b"] {assert!(matches!(Model::new(1,&[Parameter{scope:Scope::Model,name:name.into(),value:Value::Real(1.)}],27.,1e-12),Err(Error::InvalidInput(_))));}
        assert!(matches!(Model::new(0,&[],27.,1e-12),Err(Error::InvalidInput(_))));
        assert!(matches!(Model::new(1,&[],f64::NAN,1e-12),Err(Error::InvalidInput(_))));
        assert!(matches!(Model::new(1,&[],27.,-1.),Err(Error::InvalidInput(_))));
    }
}
