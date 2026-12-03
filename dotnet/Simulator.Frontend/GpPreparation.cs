using Simulator.Client;
using Simulator.Syntax;
namespace Simulator.Frontend;

/// <summary>Advanced classic GP admission; existing bounded BJT composition remains the default.</summary>
internal static class GpPreparation
{
 private static readonly HashSet<string> Advanced=new("ise isc ne nc ikf ikr var nk nkf rbm irb xtb eg xti iss ns rco vo gamma qco".Split(' '),StringComparer.OrdinalIgnoreCase);
 internal static bool IsSelector(BoundInstance call)=>!VbicPreparation.IsSelector(call)&&call.Target is {ModelFamily:"npn" or "pnp"} model&&(model.Parameters.Any(p=>p.Name is {} name&&Advanced.Contains(name))||call.Header.Parameters.Any(p=>p.Name is {} name&&name.ToLowerInvariant() is "area" or "m" or "areab" or "areac" or "temp" or "dtemp"));
 internal static GummelPoonModel Bind(DeclarationCatalog catalog,ParameterEvaluation environment,BoundInstance call,double temperature,double gmin,out GummelPoonPreparationInfo metadata)
 {
  if(call.Status!=BindingStatus.Bound||call.Target is not {} model||model.HasOpaqueModelTerms||call.Ports.Length is not (3 or 4))throw new InvalidDataException("unsupported_gummel_poon_profile");
  var models=new Dictionary<string,double>(StringComparer.OrdinalIgnoreCase);var instances=new Dictionary<string,double>(StringComparer.OrdinalIgnoreCase);
  foreach(var item in model.Parameters){if(item.Name is not {} name||ParameterEvaluator.EvaluateValue(catalog,environment,item.Value,model.ScopeId).Value is not {} value||!double.IsFinite(value)||!models.TryAdd(name.ToLowerInvariant(),value))throw new InvalidDataException("invalid_gummel_poon_model_parameter");}
  foreach(var item in call.Header.Parameters){if(item.Name is not {} name||ParameterEvaluator.EvaluateValue(catalog,environment,item.Value,call.Header.ScopeId).Value is not {} value||!double.IsFinite(value)||!instances.TryAdd(name.ToLowerInvariant(),value))throw new InvalidDataException("invalid_gummel_poon_instance_parameter");}
  var result=new GummelPoonModel(model.ModelFamily=="pnp"?-1:1,temperature,gmin,models,instances,[]);
  metadata=GpNativeMetadata.Inspect(result);return result with{InternalNodeNames=metadata.NodeNames.Skip(4).ToArray()};
 }
}
