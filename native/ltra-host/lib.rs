//! Model-only LTRA trial boundary. The caller alone owns accepted history.
//! Each trial rebuilds native history, so rejecting a trial needs no native undo.
use std::{fmt,path::Path};
/// R/L/C/G per chosen length unit and length in that same unit. Only LC/RLC with G=0 are admitted.
#[repr(C)]
#[derive(Clone,Copy,Debug)]
pub struct Parameters {pub resistance:f64,pub inductance:f64,pub capacitance:f64,pub conductance:f64,pub length:f64}
/// Accepted time and [V1+,V1-,V2+,V2-,I1,I2], with currents entering positive ports.
#[repr(C)]
#[derive(Clone,Copy,Debug)]
pub struct Sample {pub time:f64,pub values:[f64;6]}
/// Local A*x=b, ordered as Sample::values. Infinity means no observed future breakpoint.
#[repr(C)]
#[derive(Clone,Copy,Debug)]
pub struct Trial {pub matrix:[[f64;6];6],pub rhs:[f64;6],pub breakpoint:f64,pub delay:f64}
/// Explicit validation, unavailable-provider or native model failure.
#[derive(Clone,Debug)]
pub struct Error(pub String);
impl fmt::Display for Error{fn fmt(&self,f:&mut fmt::Formatter<'_>)->fmt::Result{f.write_str(&self.0)}}
impl std::error::Error for Error{}
/// Trusted module remains loaded for the owner's lifetime. No mutable model handle is shared.
pub struct Model {parameters:Parameters,provider:platform::Provider}
impl Model {
 /// Loads an explicitly trusted absolute DLL and checks its ABI version.
 pub fn new(path:&Path,parameters:Parameters)->Result<Self,Error>{
  let p=parameters;
  if ![p.resistance,p.inductance,p.capacitance,p.conductance,p.length].iter().all(|v|v.is_finite())||p.resistance<0.||p.inductance<=0.||p.capacitance<=0.||p.conductance!=0.||p.length<=0.{return Err(Error("LTRA requires finite R>=0,L>0,C>0,G=0,length>0".into()));}
  Ok(Self{parameters,provider:platform::Provider::new(path)?})
 }
 /// Pure trial against immutable accepted records. Sample zero is the DC solution at t=0.
 /// No acceptance occurs here. The caller appends a converged result only after its own gates.
 pub fn evaluate(&self,accepted:&[Sample],time:f64)->Result<Trial,Error>{
  if accepted.is_empty()||accepted.len()>(i32::MAX-100) as usize||accepted[0].time!=0.||!time.is_finite()||time<=accepted.last().unwrap().time||accepted.iter().any(|s|!s.time.is_finite()||s.values.iter().any(|v|!v.is_finite()))||accepted.windows(2).any(|s|s[1].time<=s[0].time){return Err(Error("finite ordered history (bounded by native i32 indexing) beginning at zero and a later trial required".into()));}
  self.provider.evaluate(&self.parameters,accepted,time)
 }
}
#[cfg(all(windows,target_pointer_width="64"))]
mod platform{
 use super::*;use std::{ffi::c_void,os::windows::ffi::OsStrExt};
 type Eval=unsafe extern "C" fn(*const Parameters,*const Sample,i32,f64,*mut Trial)->i32;
 #[link(name="kernel32")]
 unsafe extern "system"{fn LoadLibraryExW(path:*const u16,file:*mut c_void,flags:u32)->*mut c_void;fn GetProcAddress(module:*mut c_void,name:*const u8)->*mut c_void;fn FreeLibrary(module:*mut c_void)->i32;}
 pub struct Provider{module:usize,eval:Eval}
 impl Provider{
  pub fn new(path:&Path)->Result<Self,Error>{
   if !path.is_absolute()||!path.is_file(){return Err(Error("trusted absolute LTRA DLL path required".into()));}
   let wide:Vec<u16>=path.as_os_str().encode_wide().chain(Some(0)).collect();if wide[..wide.len()-1].contains(&0){return Err(Error("NUL in DLL path".into()));}
   // SAFETY: terminated path, restricted dependency search, module held until Drop.
   unsafe{let m=LoadLibraryExW(wide.as_ptr(),std::ptr::null_mut(),0x100|0x1000);if m.is_null(){return Err(Error("LTRA DLL load failed".into()));}
    let v=GetProcAddress(m,c"spice_ltra_abi_version".as_ptr().cast());let e=GetProcAddress(m,c"spice_ltra_evaluate".as_ptr().cast());
    if v.is_null()||e.is_null(){FreeLibrary(m);return Err(Error("LTRA exports missing".into()));}
    let version:unsafe extern "C" fn()->u32=std::mem::transmute(v);if version()!=0x10000{FreeLibrary(m);return Err(Error("LTRA ABI mismatch".into()));}
    Ok(Self{module:m as usize,eval:std::mem::transmute(e)})}
  }
  pub fn evaluate(&self,p:&Parameters,h:&[Sample],t:f64)->Result<Trial,Error>{
   let mut out=Trial{matrix:[[0.;6];6],rhs:[0.;6],breakpoint:0.,delay:0.};
   // SAFETY: matching repr(C) types, immutable live input slices, exclusive output;
   // provider allocates/discards its own local state and never retains pointers.
   let code=unsafe{(self.eval)(p,h.as_ptr(),h.len() as i32,t,&mut out)};
   if code!=0{return Err(Error(format!("LTRA trial refused ({code}); -1 history, -2 delay, -3 model")));}
   if out.matrix.iter().flatten().chain(out.rhs.iter()).any(|v|!v.is_finite())||!out.delay.is_finite()||out.delay<=0.||out.breakpoint.is_nan()||out.breakpoint==f64::NEG_INFINITY||out.breakpoint.is_finite()&&out.breakpoint<=t{return Err(Error("nonfinite LTRA stamp".into()));}Ok(out)
  }
 }
 impl Drop for Provider{fn drop(&mut self){// SAFETY: owner cannot be borrowed during Drop; no retained native handles.
 unsafe{FreeLibrary(self.module as *mut c_void);}}}
}
#[cfg(not(all(windows,target_pointer_width="64")))]
mod platform{use super::*;pub struct Provider;impl Provider{pub fn new(_: &Path)->Result<Self,Error>{Err(Error("LTRA provider currently Windows x64 only".into()))}pub fn evaluate(&self,_:&Parameters,_:&[Sample],_:f64)->Result<Trial,Error>{Err(Error("LTRA provider unavailable".into()))}}}
#[cfg(test)]
mod tests{
 use super::*;
 #[test]
 #[ignore="requires freshly built trusted SPICE_LTRA_HOST DLL"]
 fn native_replay_preserves_rejected_trials(){
  let path=std::env::var_os("SPICE_LTRA_HOST").expect("SPICE_LTRA_HOST");let p=Parameters{resistance:10.,inductance:2.5e-7,capacitance:1e-10,conductance:0.,length:1.};let m=Model::new(Path::new(&path),p).unwrap();
  let mut h=vec![Sample{time:0.,values:[0.2,0.,0.2,0.,0.,0.]}];
  for n in 1..=300{let t=n as f64*2.5e-10;let a=m.evaluate(&h,t).unwrap();let _rejected=m.evaluate(&h,t+1e-10).unwrap();let b=m.evaluate(&h,t).unwrap();assert_eq!(a.matrix,b.matrix);assert_eq!(a.rhs,b.rhs);h.push(Sample{time:t,values:[0.2+0.1*(n as f64*0.11).sin(),0.,0.2,0.,0.001,-0.001]});}
  assert!(m.evaluate(&h,h.last().unwrap().time).is_err());assert!(m.evaluate(&h,h.last().unwrap().time+6e-9).is_err());
 }
}
