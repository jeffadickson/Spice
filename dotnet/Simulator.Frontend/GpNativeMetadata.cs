using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using Simulator.Client;
namespace Simulator.Frontend;

// Preparation uses the exact same selected trusted DLL as the Rust owner. No
// handle or caller pointer escapes this serialized metadata transaction.
internal static class GpNativeMetadata
{
 private static readonly object Gate=new();
 [StructLayout(LayoutKind.Sequential)] private struct Info { public uint Nodes,States,TrueJacobian,ChargeAvailable; public double Rb,Rbm,Temperature,Nominal,Gmin; }
 [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate uint Version();
 [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Pin(StringBuilder text,uint capacity);
 [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(int polarity,out nint context);
 [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void Destroy(nint context);
 [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(int scope,out uint count);
 [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Descriptor(int scope,uint index,StringBuilder name,uint capacity,out int kind,out int id);
 [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Real(nint context,int scope,[MarshalAs(UnmanagedType.LPStr)]string name,double value);
 [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Integer(nint context,int scope,[MarshalAs(UnmanagedType.LPStr)]string name,int value);
 [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Prepare(nint context,double temperature,double gmin,out uint nodes);
 [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Profile(nint context,uint size,out Info info);
 [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NodeName(nint context,uint index,StringBuilder text,uint capacity);
 [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Intrinsic(nint context,[Out]uint[] nodes,uint capacity);
 internal static GummelPoonPreparationInfo Inspect(GummelPoonModel model)
 {
  if(model.Polarity is not (1 or -1)||!double.IsFinite(model.TemperatureCelsius)||model.TemperatureCelsius<=-273.15||!double.IsFinite(model.GminSiemens)||model.GminSiemens<0||model.ModelParameters is null||model.InstanceParameters is null)throw new InvalidDataException("invalid_gummel_poon_model");
  var path=Environment.GetEnvironmentVariable("SPICE_GP_HOST");if(string.IsNullOrEmpty(path)||!Path.IsPathFullyQualified(path)||!File.Exists(path))throw new InvalidDataException("gummel_poon_module_unavailable");
  lock(Gate){nint module=0,context=0;Destroy? destroy=null;
   try{
    module=NativeLibrary.Load(path);T Bind<T>(string name)where T:Delegate=>Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(module,name));
    // ABI1.1 guarantees temperature_kelvin is the actual instance temperature.
    var abi=Bind<Version>("gp_abi_version")();
    if(abi!=0x10001||Bind<Version>("gp_source_lineage")()!=0x00470110)throw new InvalidDataException("gummel_poon_module_identity");
    var pin=new StringBuilder(64);Ok(Bind<Pin>("gp_source_pin")(pin,64));if(pin.ToString()!="e8285746c73a8229cf922487c8ccfcf6bea61bce")throw new InvalidDataException("gummel_poon_source_pin");
    destroy=Bind<Destroy>("gp_destroy");Ok(Bind<Create>("gp_create")(model.Polarity,out context));
    var count=Bind<Count>("gp_parameter_count");var descriptor=Bind<Descriptor>("gp_parameter_info");var real=Bind<Real>("gp_set_real");var integer=Bind<Integer>("gp_set_integer");
    for(var scope=0;scope<2;scope++){
     Ok(count(scope,out var length));if(length is <1 or >2048)throw new InvalidDataException("gummel_poon_catalog_budget");
     var catalog=new Dictionary<string,(string Name,int Kind,int Id)>(StringComparer.OrdinalIgnoreCase);
     for(uint i=0;i<length;i++){var name=new StringBuilder(256);Ok(descriptor(scope,i,name,256,out var kind,out var id));var key=name.ToString();if(key.Length==0||kind is <1 or >3||id is <0 or >=2048||!catalog.TryAdd(key,(key,kind,id)))throw new InvalidDataException("gummel_poon_catalog_identity");}
     var seen=new HashSet<int>();var names=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
     foreach(var pair in scope==0?model.ModelParameters:model.InstanceParameters){
      if(scope==0&&(pair.Key.Equals("npn",StringComparison.OrdinalIgnoreCase)||pair.Key.Equals("pnp",StringComparison.OrdinalIgnoreCase)))throw new InvalidDataException("unsupported_gummel_poon_polarity_map_flag");
      if(!names.Add(pair.Key)||!double.IsFinite(pair.Value))throw new InvalidDataException("gummel_poon_duplicate_or_nonfinite_parameter");
      // LEVEL is a frontend selector, never an invented native catalog ID.
      if(scope==0&&pair.Key.Equals("level",StringComparison.OrdinalIgnoreCase)){if(pair.Value!=1)throw new InvalidDataException("unsupported_gummel_poon_level");continue;}
      if(!catalog.TryGetValue(pair.Key,out var field)||!seen.Add(field.Id))throw new InvalidDataException("unsupported_or_aliased_gummel_poon_parameter");
      if(field.Kind==1)Ok(real(context,scope,field.Name,pair.Value));
      else{if(pair.Value<int.MinValue||pair.Value>int.MaxValue||Math.Truncate(pair.Value)!=pair.Value||field.Kind==3&&pair.Value is not (0 or 1))throw new InvalidDataException("invalid_gummel_poon_integer_parameter");Ok(integer(context,scope,field.Name,(int)pair.Value));}
     }
    }
    Ok(Bind<Prepare>("gp_prepare")(context,model.TemperatureCelsius,model.GminSiemens,out var nodes));Ok(Bind<Profile>("gp_profile")(context,56,out var info));
    if(nodes is <4 or >63||info.Nodes!=nodes||info.States!=34||info.TrueJacobian!=1||info.ChargeAvailable!=0||!double.IsFinite(info.Rb)||info.Rb<0||info.Rb!=info.Rbm||!double.IsFinite(info.Temperature)||info.Temperature<=0||!double.IsFinite(info.Nominal)||info.Nominal<=0||info.Gmin!=model.GminSiemens)throw new InvalidDataException("unsupported_gummel_poon_native_profile");
    var getName=Bind<NodeName>("gp_node_name");var all=new List<string>();
    for(uint i=0;i<nodes;i++){var text=new StringBuilder(64);Ok(getName(context,i,text,64));var name=text.ToString();if(string.IsNullOrWhiteSpace(name)||!all.All(n=>n!=name))throw new InvalidDataException("gummel_poon_node_identity");all.Add(name);}
    if(!all.Take(4).SequenceEqual(new[]{"c","b","e","s"}))throw new InvalidDataException("gummel_poon_external_order");
    var aliases=new uint[4];Ok(Bind<Intrinsic>("gp_intrinsic_nodes")(context,aliases,4));if(aliases.Any(i=>i>=nodes))throw new InvalidDataException("gummel_poon_intrinsic_alias");
    return new(path,Convert.ToHexStringLower(SHA256.HashData(File.ReadAllBytes(path))),abi,0x00470110,"e8285746c73a8229cf922487c8ccfcf6bea61bce",all.ToArray(),aliases,info.States,info.Rb,info.Rbm,info.Temperature,info.Nominal,info.Gmin,model.ModelParameters.Keys.Any(k=>k.Equals("level",StringComparison.OrdinalIgnoreCase))?"authored_level_1":"default_classic_gp");
   }catch(Exception e)when(e is DllNotFoundException or EntryPointNotFoundException or BadImageFormatException){throw new InvalidDataException("gummel_poon_module_unavailable",e);}
   finally{if(context!=0)destroy!(context);if(module!=0)NativeLibrary.Free(module);}
  }
 }
 private static void Ok(int status){if(status!=0)throw new InvalidDataException("gummel_poon_native_status_"+status);}
}
