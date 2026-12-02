using System.Collections.Immutable;
using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using Simulator.Frontend;
using Simulator.Syntax;
namespace Simulator.RequestedQualification;

/// <summary>Versioned oracle-only observation provenance; times are independently evaluated original seconds.</summary>
public sealed record OutputTimeObservationManifest(string Version,string ObserverName,ImmutableArray<double> TimesS,SourceRange SourceRange,string OriginalSourceSha256,string ObserverCard,string ProjectionBeforeSha256)
{
 /// <summary>The external reference simulator; compatibility mode is separately recorded by the operation.</summary>
 public string ReferenceSimulator => "ngspice";
 /// <summary>Observation scheduling alone does not verify the original source/device dialect, including Xyce EXP zero-delay rules.</summary>
 public string SourceDialectConformance => "not_verified";
}
/// <summary>Native source with optional bounded scheduling observation and its reproducible provenance.</summary>
public sealed record ObservedNativeProjection(string Text,OutputTimeObservationManifest? Manifest);
/// <summary>Adds a zero-ground independent current source whose original authored PWL knots schedule native observations.</summary>
public static class AuthoredOutputObserver
{
 /// <summary>Derives only explicit original root output times; never uses engine accepted times or request arguments as native inputs.</summary>
 public static ObservedNativeProjection Apply(string original,DeckSyntax syntax,RequestedOperation operation,string projected)
 {
  ArgumentNullException.ThrowIfNull(original);ArgumentNullException.ThrowIfNull(syntax);ArgumentNullException.ThrowIfNull(operation);ArgumentNullException.ThrowIfNull(projected);
  // Reparse the immutable source to bind all typed fields to the supplied source,
  // rather than trusting a caller's independently replaceable catalog metadata.
  var authored=DeckParser.Parse(original,collectDeclarations:true);
  if(authored.Status!="accepted_structure"||syntax.Status!=authored.Status||!syntax.Statements.SequenceEqual(authored.Statements)||authored.Declarations is not {} catalog)
   throw new InvalidDataException("observer_original_syntax_identity_gap");
  var cards=catalog.Cards.Where(c=>!c.OutputTimePoints.IsEmpty).ToArray();
  if(operation.Kind!="tran")return new(projected,null);
  var analyses=catalog.Analyses.Where(a=>a.Kind==operation.Kind&&a.ScopeId==0&&a.Range==operation.Range).ToArray();
  if(analyses.Length!=1)throw new InvalidDataException("observer_analysis_identity_gap");
  if(cards.Length==0){
   if(!operation.OutputTimePointsS.IsEmpty)throw new InvalidDataException("observer_output_metadata_gap");
   return new(projected,null);
  }
  if(cards.Length!=1||cards[0].ScopeId!=0||operation.ControlOrigin!=null||!catalog.ControlBlocks.IsEmpty||catalog.Analyses.Any(a=>a.ScopeId!=0||a.Kind!="tran"))
   throw new InvalidDataException("unsupported_observer_scope_or_control");
  var card=cards[0];if(card.OutputTimePoints.Length>1024)throw new InvalidDataException("observer_output_count_budget");
  // Temperature-dependent parameter frames are intentionally outside this adapter's
  // bounded profile; the default frame is evaluated independently from original syntax.
  if(catalog.Cards.Any(c=>c.OperatingTemperature!=null||!c.DevicePhysicalOptions.IsEmpty))throw new InvalidDataException("unsupported_observer_parameter_temperature");
  var environment=ParameterEvaluator.Evaluate(catalog);
  if(!environment.Success)throw new InvalidDataException("observer_original_parameter_failure");
  double Value(SourceSyntax source){var evaluated=ParameterEvaluator.EvaluateValue(catalog,environment,source);return evaluated.Value is {} value&&double.IsFinite(value)?value:throw new InvalidDataException("observer_original_numeric_failure");}
  var analysis=analyses[0];
  if(analysis.Values.Length is <2 or >4)throw new InvalidDataException("observer_original_transient_shape");
  var args=analysis.Values.Select(Value).ToArray();var start=args.Length>2?args[2]:0;var stop=args[1];
  if(args[0]<=0||stop<=0||start<0||start>stop||args.Length>3&&args[3]<=0)throw new InvalidDataException("observer_original_transient_window");
  var times=card.OutputTimePoints.Select(Value).ToImmutableArray();
  for(var i=0;i<times.Length;i++)if(times[i]<start||times[i]>stop||i>0&&times[i]<=times[i-1])throw new InvalidDataException("observer_original_output_times");
  if(!times.SequenceEqual(operation.OutputTimePointsS))throw new InvalidDataException("observer_output_metadata_gap");
  var native=DeckParser.Parse(projected,collectDeclarations:true);
  if(native.Status!="accepted_structure"||native.Declarations is not {} nativeCatalog||!nativeCatalog.ControlBlocks.IsEmpty)
   throw new InvalidDataException("observer_projection_structure_gap");
  var terminals=nativeCatalog.Cards.Where(c=>c.Kind=="endCard"&&c.ScopeId==0).ToArray();
  if(terminals.Length>1)throw new InvalidDataException("observer_projection_end_gap");
  var nativeAnalyses=nativeCatalog.Analyses.Where(a=>a.ScopeId==0&&a.Kind==analysis.Kind&&a.Range==analysis.Range).ToArray();
  if(nativeAnalyses.Length!=1||nativeCatalog.Analyses.Length!=1||!nativeAnalyses[0].Values.SequenceEqual(analysis.Values))throw new InvalidDataException("observer_projection_analysis_gap");
  var name="I__authored_output_observer";var suffix=0;
  var names=catalog.Cards.Select(c=>c.Name).Concat(nativeCatalog.Cards.Select(c=>c.Name)).ToHashSet(StringComparer.OrdinalIgnoreCase);
  while(names.Contains(name))name="I__authored_output_observer_"+(++suffix).ToString(CultureInfo.InvariantCulture);
  // Pinned native ISRCaccept schedules PWL coefficient times independently
  // of amplitude. Identically zero values and ground terminals preserve RHS.
  var pairs=times.Select(time=>time.ToString("R",CultureInfo.InvariantCulture)+" 0");
  var observer=name+" 0 0 PWL("+string.Join(' ',pairs)+")";
  var manifest=new OutputTimeObservationManifest("authored_output_observer_v1",name,times,card.Range,Hash(original),observer,Hash(projected));
  return new(terminals.Length==1?projected.Insert(terminals[0].Range.Start,observer+"\n"):projected+(projected.EndsWith('\n')?"":"\n")+observer+"\n",manifest);
 }
 private static string Hash(string text)=>Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(text))).ToLowerInvariant();
}
