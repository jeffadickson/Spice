using System.Collections.Immutable;
using System.Globalization;
using System.Text;
using Simulator.Client;
using Simulator.Frontend;
using Simulator.Syntax;
namespace Simulator.RequestedQualification;
/// <summary>One native ASCII RAW variable, retaining native identity and dimension spelling.</summary>
public sealed record RawVariable(string Name,string Dimension);
/// <summary>One independently evaluated original analysis; values retain column and point ordering.</summary>
public sealed record NativeRaw(bool Complex,ImmutableArray<RawVariable> Variables,ImmutableArray<ComplexValue[]> Points)
{
 /// <summary>Native plot identity, independently checked against the retained requested directive.</summary>
 public string PlotName { get; init; } = "";
}
/// <summary>Bounded ASCII RAW reader. Existing benchmark print-table readers cannot represent descending DC or full complex RAW columns.</summary>
public static class AsciiRaw
{
 /// <summary>Reads a bounded ordered ASCII plot bundle. Each constituent retains the strict single-plot validation.</summary>
 public static ImmutableArray<NativeRaw> ReadPlots(string text,int expectedPlots)
 {
  ArgumentNullException.ThrowIfNull(text);
  if(text.Length>64*1024*1024||expectedPlots is <1 or >128)throw new InvalidDataException("raw_bundle_budget");
  var plots=ImmutableArray.CreateBuilder<NativeRaw>();var current=new StringBuilder();
  using var lines=new StringReader(text);string? line;
  while((line=lines.ReadLine())!=null)
  {
   if(line.StartsWith("Title:",StringComparison.Ordinal)&&current.Length>0)
   {
    plots.Add(Read(current.ToString()));current.Clear();
    if(plots.Count>=expectedPlots)throw new InvalidDataException("unexpected_raw_plot_count");
   }
   current.AppendLine(line);
  }
  if(current.Length>0)plots.Add(Read(current.ToString()));
  if(plots.Count!=expectedPlots)throw new InvalidDataException("unexpected_raw_plot_count");
  return plots.ToImmutable();
 }
 /// <summary>Reads exactly one plot, refusing binary, non-finite data, duplicate columns, malformed shapes and extra plots.</summary>
 public static NativeRaw Read(string text)
 {
  ArgumentNullException.ThrowIfNull(text);if(text.Length>64*1024*1024)throw new InvalidDataException("raw_character_budget");
  using var reader=new StringReader(text);var count=-1;var variables=-1;bool? complex=null;string? line;string? plotName=null;
  while((line=reader.ReadLine())!="Variables:"){
   if(line==null)throw new InvalidDataException("missing_raw_variables");
   if(line.StartsWith("Plotname:",StringComparison.Ordinal)){if(plotName!=null)throw new InvalidDataException("duplicate_plot_identity");plotName=line[9..].Trim();}
   if(line.StartsWith("Flags:",StringComparison.Ordinal)){if(complex!=null)throw new InvalidDataException("duplicate_flags");complex=line[6..].Trim() switch{"real"=>false,"complex"=>true,_=>throw new InvalidDataException("unsupported_raw_flags")};}
   if(line.StartsWith("No. Variables:",StringComparison.Ordinal)){if(variables!=-1)throw new InvalidDataException("duplicate_variable_count");variables=Count(line[14..],2048);}
   if(line.StartsWith("No. Points:",StringComparison.Ordinal)){if(count!=-1)throw new InvalidDataException("duplicate_point_count");count=Count(line[11..],100000);}
   if(line.StartsWith("Binary:",StringComparison.Ordinal))throw new InvalidDataException("binary_raw_not_supported");
  }
  if(string.IsNullOrWhiteSpace(plotName)||count<1||variables<1||complex==null||(long)count*variables>4_000_000)throw new InvalidDataException("raw_shape_budget");
  var names=ImmutableArray.CreateBuilder<RawVariable>();var identities=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
  for(var i=0;i<variables;i++){
   var parts=Words(reader.ReadLine());
   // ngspice marks logarithmic frequency display scales with grid=3; it does not change numeric samples.
   var displayGrid=parts.Length==4&&parts[1]=="frequency"&&parts[2]=="frequency"&&parts[3]=="grid=3";
   if(parts.Length!=3&&!displayGrid||parts[0]!=i.ToString(CultureInfo.InvariantCulture)||!identities.Add(parts[1]))throw new InvalidDataException("invalid_raw_variable");
   names.Add(new(parts[1],parts[2]));
  }
  if(reader.ReadLine()!="Values:")throw new InvalidDataException("missing_ascii_values");
  var points=ImmutableArray.CreateBuilder<ComplexValue[]>();
  for(var i=0;i<count;i++){
   var values=new ComplexValue[variables];
   for(var v=0;v<variables;v++){
    var row=reader.ReadLine();if(v==0)while(row!=null&&string.IsNullOrWhiteSpace(row))row=reader.ReadLine();
    var words=Words(row);if(words.Length!=(v==0?2:1)||v==0&&words[0]!=i.ToString(CultureInfo.InvariantCulture))throw new InvalidDataException("invalid_raw_point_index_or_shape");
    var pair=words[^1].Split(',');
    // The pinned ngspice batch stream writes model capacitance as a real
    // bias scalar even in an AC plot. Its saved-plot writer may pad the same
    // scalar with an explicit zero imaginary component. Accept both only for
    // this known dimension; a missing voltage/current phasor remains invalid.
    var scalarCapacitance=complex.Value&&names[v].Dimension=="capacitance"&&pair.Length==1;
    if(pair.Length!=(complex.Value?2:1)&&!scalarCapacitance)throw new InvalidDataException("invalid_raw_complex_shape");
    values[v]=new(Number(pair[0]),complex.Value&&!scalarCapacitance?Number(pair[1]):0);
   }
   points.Add(values);
  }
  if(!string.IsNullOrWhiteSpace(reader.ReadToEnd()))throw new InvalidDataException("extra_raw_plot_or_data");
  return new(complex.Value,names.ToImmutable(),points.ToImmutable()){PlotName=plotName};
 }
 private static string[] Words(string? line)=>line?.Split((char[]?)null,StringSplitOptions.RemoveEmptyEntries)??throw new InvalidDataException("truncated_raw");
 private static int Count(string value,int maximum)=>int.TryParse(value.Trim(),NumberStyles.None,CultureInfo.InvariantCulture,out var n)&&n>=1&&n<=maximum?n:throw new InvalidDataException("invalid_raw_count");
 private static double Number(string text)=>double.TryParse(text,NumberStyles.Float,CultureInfo.InvariantCulture,out var value)&&double.IsFinite(value)?value:throw new InvalidDataException("nonfinite_or_invalid_raw_number");
}
/// <summary>Generated-range omission with its explicit oracle-only reason.</summary>
public sealed record ProjectionOmission(string Kind,string Reason,SourceRange Range);
/// <summary>Original physical source with exactly one retained original analysis; no evaluated argument is copied from the engine request.</summary>
public sealed record NativeProjection(string Text,ImmutableArray<ProjectionOmission> Omissions)
{
 /// <summary>Control jobs use a qualification-owned relative RAW write, rather than batch -r streaming.</summary>
 public bool RequiresControlWrite { get; init; }
 /// <summary>Exact inserted oracle-only output/exit instructions; original reporting and external IO never execute.</summary>
 public ImmutableArray<string> Instrumentation { get; init; } = [];
 /// <summary>Versioned oracle-only scheduling of independently parsed authored output times; no source-dialect conformance claim.</summary>
 public OutputTimeObservationManifest? OutputTimeObservation { get; init; }
}
/// <summary>Projects independent requested analyses using generated physical ranges only.</summary>
public static class OriginalProjection
{
 /// <summary>Masks other analyses and recorded reporting/observations; only validated finite control dispatch is eligible for an original-command oracle projection.</summary>
 public static NativeProjection Create(string expanded,DeckSyntax syntax,RequestedOperation operation,RequestedAnalysisPlan plan)
 {
  ArgumentNullException.ThrowIfNull(expanded);ArgumentNullException.ThrowIfNull(syntax);ArgumentNullException.ThrowIfNull(operation);ArgumentNullException.ThrowIfNull(plan);
  if(!plan.Success||syntax.Declarations is not {} catalog)throw new InvalidDataException("unsafe_or_unprepared_projection");
  NativeProjection Observe(NativeProjection projection){
   if(operation.Kind!="tran"||operation.OutputTimePointsS.IsEmpty&&!catalog.Cards.Any(c=>!c.OutputTimePoints.IsEmpty))return projection;
   var observed=AuthoredOutputObserver.Apply(expanded,syntax,operation,projection.Text);
   return projection with{Text=observed.Text,OutputTimeObservation=observed.Manifest,
    Instrumentation=observed.Manifest is {} manifest?projection.Instrumentation.Add(manifest.ObserverCard):projection.Instrumentation};
  }
  if(operation.Kind=="noise")
  {
   if(plan.Operations.Any(o=>o.Kind!="noise")||operation.ControlOrigin is not {} noiseOrigin||
      catalog.ControlBlocks is not [{ScopeId:0} noiseBlock]||noiseOrigin.BlockRange!=noiseBlock.Range)
    throw new InvalidDataException("noise_projection_identity_gap");
   var ordinal=plan.Operations.IndexOf(operation);
   if(ordinal<0||!noiseBlock.Commands.Any(c=>c.Analysis?.Kind=="noise"&&c.Range==noiseOrigin.CommandRange))
    throw new InvalidDataException("noise_projection_identity_gap");
   // Observation-only v1 captures both actual native plots. All original
   // analysis/reporting/conditional/quit instructions execute unchanged.
   ImmutableArray<string> capture=["setplot noise"+(2*ordinal+1),"write native.raw all","set appendwrite",
       "setplot noise"+(2*ordinal+2),"write native.raw all","unset appendwrite"];
   var at=noiseOrigin.CommandRange.Start+noiseOrigin.CommandRange.Length;
   return new(expanded.Insert(at,"\n"+string.Join('\n',capture)+"\n"),[])
       {RequiresControlWrite=true,Instrumentation=["noise_paired_plots_observer_v1",..capture]};
  }
  if(operation.ControlOrigin is {} controlOrigin)return Observe(Control(expanded,syntax,operation,plan,controlOrigin));
  var batch=plan.ControlProfile=="batchmode_root"&&catalog.ControlBlocks is [{ScopeId:0} block]
      ?new ProjectionOmission("control","batchmode_reporting_and_interactive_branch_not_executed",block.Range):null;
  if(catalog.Cards.Any(c=>c.Kind=="control")&&batch==null)throw new InvalidDataException("unsafe_or_unprepared_projection");
  if(!catalog.Analyses.Any(a=>a.ScopeId==0&&a.Range==operation.Range&&a.Kind==operation.Kind))throw new InvalidDataException("analysis_identity_gap");
  var omissions=catalog.Analyses.Where(a=>a.Range!=operation.Range).Select(a=>new ProjectionOmission(a.Kind,"other_requested_analysis_not_in_this_oracle_job",a.Range))
   .Concat(ReportingOmissions(plan)).Concat(batch==null?[]:[batch]).OrderBy(o=>o.Range.Start).ToImmutableArray();
  var chars=expanded.ToCharArray();var end=0;
  foreach(var omission in omissions){var range=omission.Range;if(range.Start<end||range.Start<0||range.Length<0||range.Start>chars.Length-range.Length)throw new InvalidDataException("invalid_projection_ranges");end=range.Start+range.Length;for(var i=range.Start;i<end;i++)if(chars[i] is not ('\r' or '\n'))chars[i]=' ';}
  var text=new string(chars);var parsed=DeckParser.Parse(text,collectDeclarations:true);
  if(parsed.Status!="accepted_structure"||parsed.Declarations?.ControlBlocks.IsEmpty!=true||parsed.Declarations.Analyses.Length!=1||parsed.Declarations.Analyses[0].Range!=operation.Range||parsed.Declarations.Analyses[0].Kind!=operation.Kind)throw new InvalidDataException("projected_analysis_identity_gap");
  // Observation-only instrumentation preserves the authored physical cards and
  // analysis controls. Insert before the generated root END range, never by
  // searching user text (which could contain comments or nested declarations).
  var capacitances=plan.CircuitPreparation!.Origins.Where(o=>o.InstancePath.IsEmpty&&o.NativeCapacitanceName!=null).Select(o=>o.NativeCapacitanceName!).Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
  if(operation.Kind=="tf")return new(text,omissions);
  if(capacitances.Length>0){
   var save=".save all "+string.Join(' ',capacitances)+"\n";
   var terminal=catalog.Cards.FirstOrDefault(c=>c.ScopeId==0&&c.Kind=="endCard");
   text=terminal==null?text+"\n"+save:text.Insert(terminal.Range.Start,save);
   return Observe(new(text,omissions){Instrumentation=[save.TrimEnd()]});
  }
  return Observe(new(text,omissions));
 }
 // Preserve physical source cards even when a particular analysis has no use
 // for them. The independent engine must see the original temperature and IC.
 private static IEnumerable<ProjectionOmission> ReportingOmissions(RequestedAnalysisPlan plan) =>
  plan.Observations.Where(o=>o.Reason is not ("fixed_default_temperature" or "initial_conditions_not_used_by_requested_analyses" or "raw_transient_infinity_residual_cap_with_physical_floors" or "diode_nbv_inactive_without_bv"))
      // Numerical RHSTOL disclosures remain in plan observations but never mask
      // the authored oracle control. Reporting-only masking is
      // still driven only by the original validated range, never by its label.
      .Select(o=>new ProjectionOmission(o.Kind,
          o.Reason=="transient_method_inactive_without_transient_analysis"||
          o.Reason.StartsWith("deck_klu_preference_overridden_by_selected_",StringComparison.Ordinal)
              ?o.Reason:"reporting_or_observation_not_executed",o.Range));

 private static NativeProjection Control(string expanded,DeckSyntax syntax,RequestedOperation operation,RequestedAnalysisPlan plan,RequestedControlOrigin origin){
  var catalog=syntax.Declarations!;var blocks=catalog.ControlBlocks.Where(b=>b.ScopeId==0&&b.Range==origin.BlockRange).ToArray();
  if(blocks.Length!=1||catalog.ControlBlocks.Length!=1||plan.ControlProfile is not ("direct_commands" or "finite_deck_run" or "ordered_direct_commands"))throw new InvalidDataException("control_projection_identity_gap");
  var block=blocks[0];var commands=block.Commands.Where(c=>c.Range==origin.CommandRange).ToArray();
  if(commands.Length!=1||origin.Kind=="direct"&&(commands[0].Analysis?.Kind!=operation.Kind||operation.Range!=commands[0].Range)||origin.Kind=="run"&&(commands[0].Kind!="run"||origin.DeclaredAnalysisRange!=operation.Range)||origin.Kind is not ("direct" or "run"))throw new InvalidDataException("control_analysis_identity_gap");
  var omissions=catalog.Analyses.Where(a=>origin.Kind=="direct"||a.Range!=operation.Range).Select(a=>new ProjectionOmission(a.Kind,"other_deck_analysis_not_in_this_control_oracle",a.Range))
   .Concat(block.Commands.Where(c=>c.Range!=origin.CommandRange).Select(c=>new ProjectionOmission("control_"+c.Kind,"other_control_instruction_not_in_this_individual_oracle",c.Range)))
   .Concat(ReportingOmissions(plan)).OrderBy(o=>o.Range.Start).ToImmutableArray();
  var characters=expanded.ToCharArray();var end=0;foreach(var omission in omissions){var range=omission.Range;if(range.Start<end||range.Start<0||range.Length<0||range.Start>characters.Length-range.Length)throw new InvalidDataException("invalid_projection_ranges");end=range.Start+range.Length;for(var i=range.Start;i<end;i++)if(characters[i] is not ('\r' or '\n'))characters[i]=' ';}
  if(operation.Kind=="pz")
  {
   // Interactive write introduces a spurious v(all) vector even with no
   // explicit vector arguments. Preserve the exact original port arguments,
   // lower only the control spelling to its equivalent root directive and
   // use the already-qualified batch RAW export. Never discard an extra root.
   foreach(var boundary in new[]{block.OpenRange,block.CloseRange})
    for(var i=boundary.Start;i<boundary.Start+boundary.Length;i++)
     if(characters[i] is not ('\r' or '\n'))characters[i]=' ';
   var rootText=new string(characters);
   var commandText=rootText.Substring(origin.CommandRange.Start,origin.CommandRange.Length);
   var leading=commandText.Length-commandText.TrimStart().Length;
   rootText=rootText.Insert(origin.CommandRange.Start+leading,".");
   var rootSyntax=DeckParser.Parse(rootText,collectDeclarations:true);
   if(rootSyntax.Status!="accepted_structure"||rootSyntax.Declarations?.ControlBlocks.IsEmpty!=true||
      rootSyntax.Declarations.Cards.Count(c=>c.Name.Equals(".pz",StringComparison.OrdinalIgnoreCase))!=1)
    throw new InvalidDataException("projected_pz_identity_gap");
   return new(rootText,omissions.Add(new("control_boundary","pz_control_to_root_oracle",block.OpenRange))
       .Add(new("control_boundary","pz_control_to_root_oracle",block.CloseRange)));
  }
  var projected=new string(characters);var checkedSyntax=DeckParser.Parse(projected,collectDeclarations:true);
  if(checkedSyntax.Status!="accepted_structure"||checkedSyntax.Declarations?.ControlBlocks.Length!=1||origin.Kind=="run"&&(checkedSyntax.Declarations.Analyses.Length!=1||checkedSyntax.Declarations.Analyses[0].Range!=operation.Range)||origin.Kind=="direct"&&checkedSyntax.Declarations.Analyses.Length!=0)throw new InvalidDataException("projected_control_identity_gap");
  // Constant relative output name avoids interpreting a user-supplied path or
  // original write/shell command. The native process works in its owned case folder.
  ImmutableArray<string> instrumentation=["write native.raw all","quit"];
  return new(projected.Insert(block.CloseRange.Start,string.Join('\n',instrumentation)+"\n"),omissions){RequiresControlWrite=true,Instrumentation=instrumentation};
 }
}
/// <summary>All values for one mapped root observable, with explicit SI tolerances and maximum discrepancy.</summary>
public sealed record ObservableComparison(string EngineSignal,string NativeSignal,string Unit,int Points,int Failed,double MaximumAbsoluteError,double AbsoluteTolerance,double RelativeTolerance);
/// <summary>Independent grid/shape validation outcome; unavailable observables and grid anomalies never count as agreement.</summary>
public sealed record ComparisonResult(string Status,ImmutableArray<ObservableComparison> Observables,ImmutableArray<string> Gaps)
{
 /// <summary>Engine zero samples without a native UIC counterpart; raw states remain retained and available for interpolation.</summary>
 public int ExcludedStartupSamples { get; init; }
 /// <summary>Versioned finite coordinate policy. This never establishes continuous/global waveform conformance.</summary>
 public string? CoordinatePolicy {get;init;}
 /// <summary>Complete raw engine trajectory retained for a transient comparison, including pre-window states.</summary>
 public int? EngineSamplesRetained {get;init;}
 /// <summary>Separate exact output-only query rows; never counted as integration steps.</summary>
 public int? ObservationSamplesRetained {get;init;}
 /// <summary>Supplementary own-grid agreement for an exact known circuit. Does not change Agreed.</summary>
 public MemorylessReferenceResult? AnalyticalReference { get; init; }
 /// <summary>Every required observable and compared point passed within the reported scope.</summary>
 public bool Agreed=>Status=="agreed"&&!Observables.IsEmpty&&Gaps.IsEmpty;
}
/// <summary>Compares complete root voltages and supported root branch currents on the original requested grids.</summary>
public static class RequestedComparison
{
 /// <summary>Rejects silent provider substitution, including CPU execution labelled as an Intel GPU request.</summary>
 public static bool BackendIdentityMatches(string requested,BackendInfo actual)=>actual is not null&&actual.MatchesRequested(requested);
 /// <summary>Validates identity, units, shapes, finiteness and complete grids. Transients check every native coordinate against bracketed engine states without extrapolation.</summary>
 public static ComparisonResult Compare(RequestedOperation operation,BridgeResult circuit,IReadOnlyList<SimulationResponse> responses,NativeRaw native,double voltageAbsolute=1e-6,double currentAbsolute=1e-9,double relative=1e-4)
  =>Compare(operation,circuit,responses,native,null,voltageAbsolute,currentAbsolute,relative);

 internal static ComparisonResult Compare(RequestedOperation operation,BridgeResult circuit,IReadOnlyList<SimulationResponse> responses,NativeRaw native,string? expandedSha256,double voltageAbsolute=1e-6,double currentAbsolute=1e-9,double relative=1e-4)
  =>CompareCore(operation,circuit,responses,native,expandedSha256,false,voltageAbsolute,currentAbsolute,relative);
 internal static ComparisonResult CompareObservationRows(RequestedOperation operation,BridgeResult circuit,IReadOnlyList<SimulationResponse> responses,NativeRaw native)
  =>CompareCore(operation,circuit,responses,native,null,true,1e-6,1e-9,1e-4);
 private static ComparisonResult CompareCore(RequestedOperation operation,BridgeResult circuit,IReadOnlyList<SimulationResponse> responses,NativeRaw native,string? expandedSha256,bool observationRows,double voltageAbsolute,double currentAbsolute,double relative)
 {
  if(!double.IsFinite(voltageAbsolute)||voltageAbsolute<=0||!double.IsFinite(currentAbsolute)||currentAbsolute<=0||!double.IsFinite(relative)||relative<0)throw new ArgumentOutOfRangeException(nameof(relative));
  try{
   if(responses.Count!=operation.Requests.Length||responses.Any(r=>!r.Succeeded))throw new InvalidDataException("incomplete_engine_operation");
   var manifests=responses.Select((response,i)=>{
    // A reporting window is a view, not permission to discard the state that
    // brackets its first native coordinate. Keep the complete engine trace.
    var m=operation.Kind=="tran"?response.ReadManifest():RequestedAnalysis.ReportedManifest(operation,response);var request=operation.Requests[i];
    if(m.CaseId!=request.CaseId||!BackendIdentityMatches(request.Backend,m.Backend)||m.Signals.Select(s=>s.Id).Distinct(StringComparer.Ordinal).Count()!=m.Signals.Length)throw new InvalidDataException("engine_identity_gap");
    if(m.Samples.Any(s=>s is null||s.Values is null||s.Values.Length!=m.Signals.Length)||m.AcSamples.Any(s=>s is null||s.Values is null||s.Values.Length!=m.Signals.Length))throw new InvalidDataException("engine_sample_shape_gap");
    if(m.Samples.Any(s=>!double.IsFinite(s.TimeS)||s.Values.Any(v=>!double.IsFinite(v)))||m.AcSamples.Any(s=>!double.IsFinite(s.FrequencyHz)||s.Values.Any(v=>!double.IsFinite(v.Real)||!double.IsFinite(v.Imag))))throw new InvalidDataException("nonfinite_engine_samples");
    if(operation.Kind=="tran"&&!operation.OutputTimePointsS.IsEmpty)
        RequestedAnalysis.ReportedManifest(operation,response); // independently require every exact authored endpoint after shape validation
    return m;
   }).ToArray();
   var transientSamples=operation.Kind=="tran"?(observationRows?manifests[0].Observations?.Samples??throw new InvalidDataException("missing_output_observation_rows"):manifests[0].Samples):Array.Empty<RealSample>();
   var expectedPlot=operation.Kind switch{"op"=>"Operating Point","dc"=>"DC transfer characteristic","ac"=>"AC Analysis","tran"=>"Transient Analysis",_=>""};
   if(native.PlotName!=expectedPlot)throw new InvalidDataException("native_plot_identity_gap");
   var isAc=operation.Kind=="ac";if(native.Complex!=isAc)throw new InvalidDataException("native_analysis_shape_gap");
   if(native.Variables.IsDefaultOrEmpty||native.Variables.Any(v=>v is null)||native.Points.IsDefaultOrEmpty||native.Points.Any(p=>p is null||p.Length!=native.Variables.Length||p.Any(v=>v is null)))throw new InvalidDataException("native_sample_shape_gap");
   if(native.Points.Any(p=>p.Any(v=>!double.IsFinite(v.Real)||!double.IsFinite(v.Imag))))throw new InvalidDataException("nonfinite_native_samples");
   if(!isAc&&native.Points.Any(p=>p.Any(v=>v.Imag!=0)))throw new InvalidDataException("native_analysis_shape_gap");
   var axis=native.Points.Select(p=>p[0].Real).ToArray();double[] actualAxis;var startupOffset=0;
   if(operation.Kind=="op"){
    if(native.Points.Length!=1||manifests.Length!=1||manifests[0].Samples.Length!=1||manifests[0].AcSamples.Length!=0)throw new InvalidDataException("op_shape_gap");actualAxis=[0];
   }else if(operation.Kind=="dc"){
    if(native.Variables[0].Dimension!=(operation.CoordinateUnit switch{"V"=>"voltage","degC"=>"temp-sweep",_=>"current"})||manifests.Any(m=>m.Samples.Length!=1||m.AcSamples.Length!=0))throw new InvalidDataException("dc_shape_or_unit_gap");actualAxis=operation.Coordinates.ToArray();Grid(actualAxis,axis,dcRoundoff:true);
    if(operation.NestedDc is {} secondary){
     int Terminal(string? signal){
      if(signal==null)return -1;
      var columns=Enumerable.Range(0,native.Variables.Length).Where(i=>native.Variables[i].Name.Equals(signal,StringComparison.OrdinalIgnoreCase)&&native.Variables[i].Dimension=="voltage").ToArray();
      if(columns.Length!=1)throw new InvalidDataException("missing_native_nested_dc_axis");
      return columns[0];
     }
     var positive=Terminal(secondary.NativeVoltageSignal);var negative=Terminal(secondary.NativeNegativeVoltageSignal);
     if(positive==negative)throw new InvalidDataException("missing_native_nested_dc_axis");
     Grid(secondary.Coordinates.ToArray(),native.Points.Select(p=>(positive<0?0:p[positive].Real)-(negative<0?0:p[negative].Real)).ToArray());
    }
   }else if(isAc){
    if(native.Variables[0].Dimension!="frequency"||manifests.Length!=1||manifests[0].Samples.Length!=0)throw new InvalidDataException("ac_shape_or_unit_gap");actualAxis=manifests[0].AcSamples.Select(s=>s.FrequencyHz).ToArray();Grid(operation.Coordinates.ToArray(),actualAxis);Grid(actualAxis,axis);StrictAxis(axis);
   }else if(operation.Kind=="tran"){
    if(native.Variables[0].Dimension!="time"||manifests.Length!=1||manifests[0].AcSamples.Length!=0)throw new InvalidDataException("transient_shape_or_unit_gap");actualAxis=transientSamples.Select(s=>s.TimeS).ToArray();StrictAxis(axis);StrictAxis(actualAxis);if(observationRows&&(actualAxis.Length!=axis.Length||actualAxis.Where((time,index)=>BitConverter.DoubleToInt64Bits(time)!=BitConverter.DoubleToInt64Bits(axis[index])).Any()))throw new InvalidDataException("missing_exact_output_observation_row");
    var stop=operation.Arguments[1];var start=operation.OutputStartS;
    // ngspice UIC may have no zero-time row. Its first actual positive
    // coordinate is still checked; the retained engine zero is not invented
    // oracle data and may serve as an interpolation bracket.
    if(operation.UsesUic&&start==0&&axis[0]>0)startupOffset=1;
    if(!Near(actualAxis[0],0)||(axis[0]<start&&!Near(axis[0],start))||start==0&&!operation.UsesUic&&!Near(axis[0],0)||!Near(actualAxis[^1],stop)||!Near(axis[^1],stop))throw new InvalidDataException("incomplete_transient_reporting_grid");
    // UIC and TSTART need not produce a row exactly at the reporting start,
    // but a late first row must not conceal an unverified initial window.
    // Bound that gap by the authored reporting interval, independently of
    // the engine's adaptive grid (which can be much finer than the oracle).
    var firstReportingLimit=Math.Min(stop,start+operation.Arguments[0]);
    if(axis[0]>firstReportingLimit&&!Near(axis[0],firstReportingLimit))throw new InvalidDataException("incomplete_transient_reporting_grid");
   }else throw new InvalidDataException("unsupported_comparison_analysis");
   var mappings=new List<(string Engine,string Native,string Unit)>();var gaps=ImmutableArray.CreateBuilder<string>();
   var internalFallback=circuit.RootNodes.IsEmpty;
   var observableNodes=internalFallback?circuit.InternalNodes:circuit.RootNodes;
   foreach(var node in observableNodes.OrderBy(n=>n.Key,StringComparer.OrdinalIgnoreCase))mappings.Add(("v("+node.Value+")","v("+node.Key+")","V"));
   foreach(var origin in circuit.Origins.Where(o=>(o.InstancePath.IsEmpty||internalFallback)&&o.NativeBranchName!=null)){
    var element=circuit.Request!.Circuit.Elements.Single(e=>e.Id==origin.WireId);
    if(element is Voltage or Inductor or Vcvs or Ccvs or BehavioralVoltage){
     var branch=origin.InstancePath.IsEmpty?origin.NativeBranchName:
        origin.NativeBranchName![0]+"."+string.Join('.',origin.InstancePath)+"."+origin.NativeBranchName;
     var name="i("+branch+")";var alternate=branch+"#branch";
     mappings.Add(("i("+origin.WireId+")",native.Variables.Any(v=>v.Name.Equals(name,StringComparison.OrdinalIgnoreCase))?name:alternate,"A"));
    }else gaps.Add("invalid_native_branch_metadata:"+origin.WireId);
   }
   foreach(var origin in circuit.Origins.Where(o=>o.InstancePath.IsEmpty&&o.NativeCapacitanceName!=null))
    mappings.Add(("c_junction("+origin.WireId+")",origin.NativeCapacitanceName!,"F"));
   // Check every reference coordinate. Interpolating a coarse oracle onto a
   // finer engine grid fabricates reference values across startup jumps and
   // can miss a native interior peak. Brackets are shared by all observables.
   var brackets=operation.Kind=="tran"?axis.Select(t=>Bracket(actualAxis,t)).ToArray():[];
   var comparedCount=operation.Kind=="tran"?axis.Length:actualAxis.Length;
   var comparisons=ImmutableArray.CreateBuilder<ObservableComparison>();
   foreach(var mapping in mappings){
    var column=Enumerable.Range(0,native.Variables.Length).Where(i=>native.Variables[i].Name.Equals(mapping.Native,StringComparison.OrdinalIgnoreCase)).ToArray();
    if(column.Length!=1||native.Variables[column[0]].Dimension!=(mapping.Unit switch{"V"=>"voltage","F"=>"capacitance",_=>"current"})){gaps.Add("missing_native_observable:"+mapping.Native);continue;}
    var columns=manifests.Select(m=>Array.FindIndex(m.Signals,s=>s.Id==mapping.Engine&&s.Unit==mapping.Unit&&s.Quantity==(mapping.Unit switch{"V"=>"voltage","F"=>"capacitance",_=>"current"}))).ToArray();
    if(columns.Any(c=>c<0)){gaps.Add("missing_engine_observable:"+mapping.Engine);continue;}
    var failed=0;var maximum=0d;var absolute=mapping.Unit switch{"V"=>voltageAbsolute,"F"=>1e-24,_=>currentAbsolute};var signalRelative=mapping.Unit=="F"?1e-6:relative;
    for(var i=0;i<comparedCount;i++){
     var expected=native.Points[i][column[0]];
     var actual=isAc?manifests[0].AcSamples[i].Values[columns[0]]:operation.Kind=="dc"?new ComplexValue(manifests[i].Samples[0].Values[columns[i]],0):operation.Kind=="tran"?new ComplexValue(Interpolate(transientSamples,brackets[i],columns[0]),0):new ComplexValue(manifests[0].Samples[0].Values[columns[0]],0);
     var error=System.Numerics.Complex.Abs(new(expected.Real-actual.Real,expected.Imag-actual.Imag));var scale=System.Numerics.Complex.Abs(new(expected.Real,expected.Imag));var bound=absolute+signalRelative*scale;
     if(!double.IsFinite(error)||!double.IsFinite(bound))throw new InvalidDataException("nonfinite_comparison");if(error>bound)failed++;maximum=Math.Max(maximum,error);
    }
    // Keep every historical native-coordinate check above, then additionally
    // qualify explicitly authored outputs. Both sides must contain real rows:
    // interpolating the oracle across a source corner fabricates an observation
    // that the original OUTPUTTIMEPOINTS contract requires computing directly.
    if(operation.Kind=="tran")foreach(var time in operation.OutputTimePointsS){
     var sample=transientSamples.Single(s=>s.TimeS==time);
     var index=Array.BinarySearch(axis,time);
     if(index<0)throw new InvalidDataException("requested_output_native_coordinate_missing");
     var expected=native.Points[index][column[0]].Real;
     var error=Math.Abs(expected-sample.Values[columns[0]]);var bound=absolute+signalRelative*Math.Abs(expected);
     if(!double.IsFinite(error)||!double.IsFinite(bound))throw new InvalidDataException("nonfinite_comparison");
     if(error>bound)failed++;maximum=Math.Max(maximum,error);
    }
    comparisons.Add(new(mapping.Engine,mapping.Native,mapping.Unit,comparedCount+(operation.Kind=="tran"?operation.OutputTimePointsS.Length:0),failed,maximum,absolute,signalRelative));
   }
   if(mappings.Count==0)gaps.Add("no_root_observables");
   var result=new ComparisonResult(gaps.Count>0?"observable_gap":comparisons.Any(c=>c.Failed>0)?"numerical_disagreement":"agreed",comparisons.ToImmutable(),gaps.ToImmutable()){
    ExcludedStartupSamples=startupOffset,CoordinatePolicy=observationRows?"native_accepted_times_exact_algebraic_observations_v1":operation.Kind=="tran"?operation.OutputTimePointsS.IsEmpty?"native_accepted_times_engine_linear_interpolation_v2":"native_accepted_and_exact_authored_outputs_v2":"original_requested_coordinates_v1",
    EngineSamplesRetained=operation.Kind=="tran"?manifests[0].Samples.Length:null,ObservationSamplesRetained=observationRows?transientSamples.Length:null};
   if(!observationRows&&expandedSha256!=null&&operation.Kind=="tran"&&!operation.UsesUic&&operation.OutputStartS==0&&operation.ControlOrigin==null)
    result=result with{AnalyticalReference=MemorylessReference.Compare(expandedSha256,result,manifests[0],native)};
   return result;
  }catch(InvalidDataException e){return new(e.Message,[],[e.Message]);}
 }
 private static void Grid(double[] requested,double[] actual,bool dcRoundoff=false){
  if(requested.Length==0||requested.Length!=actual.Length||requested.Any(v=>!double.IsFinite(v))||actual.Any(v=>!double.IsFinite(v)))throw new InvalidDataException("original_grid_discrepancy");
  // Account only for binary64 accumulation versus start+i*step at a zero
  // crossing. This is a coordinate identity bound, never a signal tolerance
  // or a permission to interpolate/drop requested DC points.
  var scale=requested.Max(v=>Math.Abs(v));
  var roundoff=dcRoundoff?4*(Math.BitIncrement(1d)-1d)*requested.Length*scale:0;
  if(!double.IsFinite(roundoff)||requested.Where((v,i)=>!Near(v,actual[i])&&Math.Abs(v-actual[i])>roundoff).Any())throw new InvalidDataException("original_grid_discrepancy");
 }
 private static bool Near(double a,double b)=>double.IsFinite(a)&&double.IsFinite(b)&&Math.Abs(a-b)<=Math.Max(double.Epsilon*16,Math.Max(Math.Abs(a),Math.Abs(b))*1e-12);
 private static void StrictAxis(double[] values){if(values.Length==0||values.Any(v=>!double.IsFinite(v)||v<0)||values.Zip(values.Skip(1)).Any(p=>p.First>=p.Second))throw new InvalidDataException("invalid_axis");}
 private readonly record struct InterpolationBracket(int Left,int Right,double Fraction);
 private static InterpolationBracket Bracket(double[] axis,double coordinate){
  if(coordinate<axis[0]&&!Near(coordinate,axis[0])||coordinate>axis[^1]&&!Near(coordinate,axis[^1]))throw new InvalidDataException("transient_extrapolation");
  if(coordinate<=axis[0])return new(0,0,0);if(coordinate>=axis[^1])return new(axis.Length-1,axis.Length-1,0);
  var index=Array.BinarySearch(axis,coordinate);if(index>=0)return new(index,index,0);
  var right=~index;var left=right-1;return new(left,right,(coordinate-axis[left])/(axis[right]-axis[left]));
 }
 private static double Interpolate(RealSample[] samples,InterpolationBracket bracket,int column)=>bracket.Left==bracket.Right
  ?samples[bracket.Left].Values[column]
  :double.Lerp(samples[bracket.Left].Values[column],samples[bracket.Right].Values[column],bracket.Fraction);
}
/// <summary>One stage's measured completions, known refusals/failures and unattempted or unavailable outcomes.</summary>
public sealed record StageCount(string Name,int Passed,int Refused,int Unknown);
/// <summary>Four-stage progress rendering; unknown outcomes are visibly distinct from zero completions.</summary>
public static class StageBurndown
{
 /// <summary>Counts observed tri-state values. A failed immutable-source gate invalidates all stage claims.</summary>
 public static StageCount Count(string name,IEnumerable<bool?> values,bool provenanceValid=true){var array=values.ToArray();return provenanceValid?new(name,array.Count(v=>v==true),array.Count(v=>v==false),array.Count(v=>v==null)):new(name,0,0,array.Length);}
 /// <summary>Produces a standalone four-stage SVG with numeric unknown counts and no fabricated historical points.</summary>
 public static string Svg(IReadOnlyList<StageCount> stages){
  if(stages.Count!=4||stages.Any(s=>s.Passed<0||s.Refused<0||s.Unknown<0)||stages.Select(s=>s.Passed+s.Refused+s.Unknown).Distinct().Count()!=1)throw new ArgumentException("Four equally scoped nonnegative stages required.",nameof(stages));
  var total=stages[0].Passed+stages[0].Refused+stages[0].Unknown;var svg=new StringBuilder("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 1000 350' role='img' aria-label='Four-stage requested analysis qualification'><rect width='1000' height='350' fill='#101827'/><g font-family='sans-serif' fill='#e5e7eb'><text x='24' y='30' font-size='21'>Requested analysis qualification — "+total+" inputs</text><text x='24' y='55' font-size='13'>green: measured completion · red: known refusal/failure · gray: unknown/unattempted</text>");
  for(var i=0;i<4;i++){var s=stages[i];var y=85+i*64;var divisor=Math.Max(1,total);var good=600d*s.Passed/divisor;var bad=600d*s.Refused/divisor;var unknown=600d*s.Unknown/divisor;string N(double n)=>n.ToString("0.###",CultureInfo.InvariantCulture);svg.Append($"<text x='24' y='{y}' font-size='14'>{System.Security.SecurityElement.Escape(s.Name)}</text><rect x='300' y='{y-17}' width='{N(good)}' height='22' fill='#22c55e'/><rect x='{N(300+good)}' y='{y-17}' width='{N(bad)}' height='22' fill='#ef4444'/><rect x='{N(300+good+bad)}' y='{y-17}' width='{N(unknown)}' height='22' fill='#64748b'/><text x='300' y='{y+23}' font-size='12'>{s.Passed} passed / {s.Refused} refused or failed / {s.Unknown} unknown</text>");}
  return svg.Append("</g></svg>").ToString();
 }
}
