using System.Collections.Immutable;
using System.Text.Json;
using System.Text.Json.Nodes;
using Simulator.Client;
using Simulator.Syntax;
using Simulator.RequestedQualification;
using Xunit;
namespace Simulator.Frontend.Tests;
public sealed class OutputObservationQualificationTests
{
    private static RequestedOperation Operation()=>RequestedAnalysis.Prepare(DeckParser.Parse("constant RC\nV1 in 0 2\nR1 in out 1\nC1 out 0 1\n.tran 1 1\n.end\n",collectDeclarations:true),backend:"lu").Operations.Single();
    private static NativeRaw Native(double[]? times=null)=>new(false,[new("time","time"),new("v(in)","voltage"),new("v(out)","voltage"),new("i(V1)","current")],(times??[0,.5,1]).Select(t=>new[]{new ComplexValue(t,0),new ComplexValue(2,0),new ComplexValue(2,0),new ComplexValue(0,0)}).ToImmutableArray()){PlotName="Transient Analysis"};
    [Fact]
    public void QueryCreationChangesOnlyTheOutputVectorAndPreservesItsIndependentNativeBits()
    {
        var op=Operation();var before=JsonSerializer.Serialize(op.Requests[0],WireFormat.Options);var query=OutputObservationQualification.CreateRequest(op,Native());var options=Assert.IsType<TransientConfigured>(query.Analysis).Options;Assert.Equal(new[]{0d,.5,1},options.ObservationTimesS);Assert.Same(op.Requests[0].Circuit,query.Circuit);Assert.Equal(before,JsonSerializer.Serialize(op.Requests[0],WireFormat.Options));Assert.Null(Assert.IsType<TransientConfigured>(op.Requests[0].Analysis).Options.ObservationTimesS);
    }
    [Fact]
    public void AuthoredComputedEndpointsCannotBeReplacedByOutputQueries(){var op=Operation() with{OutputTimePointsS=[.5]};Assert.False(OutputObservationQualification.Eligible(op));Assert.Throws<InvalidDataException>(()=>OutputObservationQualification.CreateRequest(op,Native()));}
    [Theory]
    [InlineData("duplicate")][InlineData("reversed")][InlineData("outside")][InlineData("nonfinite")]
    public void InvalidNativeQueryCoordinatesAreNotRoundedOrOmitted(string fault)
    {
        var times=fault switch{"duplicate"=>new[]{0d,.5,.5,1},"reversed"=>new[]{0d,.7,.5,1},"outside"=>new[]{0d,.5,1.0001},_=>new[]{0d,double.NaN,1}};Assert.Throws<InvalidDataException>(()=>OutputObservationQualification.CreateRequest(Operation(),Native(times)));
    }
    [Fact]
    public void NativeCompletionAtOrBeyondAdmissionCannotLaunchTheAdditionalChild(){Assert.True(OutputObservationQualification.HasAdmission(double.BitDecrement(180d),180));Assert.False(OutputObservationQualification.HasAdmission(180,180));Assert.False(OutputObservationQualification.HasAdmission(double.BitIncrement(180d),180));Assert.False(OutputObservationQualification.HasAdmission(double.NaN,180));}    [Fact]
    public void ExplicitAcceptedGridAndReportingWindowAreNotReinterpreted(){var op=Operation();var request=op.Requests[0];var configured=Assert.IsType<TransientConfigured>(request.Analysis);var explicitGrid=op with{Requests=[request with{Analysis=new TransientConfigured(configured.Options with{AcceptedTimesS=[0,.5,1]})}]};Assert.False(OutputObservationQualification.Eligible(explicitGrid));Assert.False(OutputObservationQualification.Eligible(op with{OutputStartS=.5}));}    private static (RequestedOperation Operation,BridgeResult Circuit,SimulationResponse Before,JsonObject After) Pair()
    {
        var plan=RequestedAnalysis.Prepare(DeckParser.Parse("constant RC\nV1 in 0 2\nR1 in out 1\nC1 out 0 1\n.tran 1 1\n.end\n",collectDeclarations:true),backend:"lu");var op=plan.Operations.Single();
        var before=JsonNode.Parse("""
        {"schema_version":"1","case_id":"placeholder","status":"succeeded","complete":true,"request_sha256":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","backend":{"id":"nalgebra_dense_lu_reference","placement":"cpu","max_unknowns":1535,"sparse":false,"gpu":false,"complex":true,"prepared_real":true,"provider_version":"fixture"},"signals":[{"id":"v(n1)","quantity":"voltage","unit":"V"},{"id":"v(n2)","quantity":"voltage","unit":"V"},{"id":"i(e0)","quantity":"current","unit":"A"}],"samples":[{"time_s":0,"values":[2,2,0]},{"time_s":0.5,"values":[2,2,0]},{"time_s":1,"values":[2,2,0]}],"ac_samples":[],"measurements":[],"assertions":[],"integration":{"method":"trapezoidal","initialization":"operating_point"},"consistency":{"checks":[]}}
        """)!.AsObject();before["case_id"]=op.Requests[0].CaseId;var response=new SimulationResponse("1","succeeded",true,JsonSerializer.SerializeToElement(before));var manifest=response.ReadManifest();var after=before.DeepClone().AsObject();after["observations"]=JsonNode.Parse("""
        {"samples":[],"info":{"profile":"grounded_rc_algebraic_v1","audit_scope":"algebraic_observation_consistency","storage_interpolation":"piecewise_linear_accepted_storage_voltage","backend_id":"nalgebra_dense_lu_reference","storage_nodes":["n2"],"query_count":3,"endpoint_reuses":3,"reconstructed_samples":0,"linear_solves":0},"consistency":{"checks":[{"id":"observation_storage_derivative","status":"not_checked","discrepancy":null,"tolerance":null,"unit":"A","reason":"No derivative proof"},{"id":"observation_storage_energy","status":"not_checked","discrepancy":null,"tolerance":null,"unit":"J","reason":"No energy proof"}]}}
        """);after["observations"]!["samples"]=before["samples"]!.DeepClone();var info=after["observations"]!["info"]!;info["physical_request_sha256"]=manifest.RequestSha256;info["query_times_sha256"]=ObservationProvenance.TimesHash([0,.5,1]);info["accepted_public_trajectory_sha256"]=ObservationProvenance.TrajectoryHash(manifest.Samples);info["accepted_full_trajectory_sha256"]=ObservationProvenance.TrajectoryHash(manifest.Samples);return(op,plan.CircuitPreparation!,response,after);
    }
    [Fact]
    public void ExactSeparateRowsRetainOriginalAcceptedCountAndFixedBounds(){var p=Pair();var observed=new SimulationResponse("1","succeeded",true,JsonSerializer.SerializeToElement(p.After));var result=OutputObservationQualification.Compare(p.Operation,p.Circuit,[p.Before],observed,Native());Assert.True(result.Agreed,string.Join(";",result.Gaps));Assert.Equal(3,result.EngineSamplesRetained);Assert.Equal(3,result.ObservationSamplesRetained);Assert.Equal("native_accepted_times_exact_algebraic_observations_v1",result.CoordinatePolicy);Assert.All(result.Observables,o=>Assert.Equal(0,o.Failed));}
    [Theory]
    [InlineData("accepted_bit")][InlineData("controller")][InlineData("physical_audit")][InlineData("backend")][InlineData("query_time")]
    public void QueryAgreementCannotHideChangedPhysicalOrControllerEvidence(string fault){var p=Pair();switch(fault){case "accepted_bit":p.After["samples"]![1]!["values"]![0]=double.BitIncrement(2);break;case "controller":p.After["integration"]!["method"]="backward_euler";break;case "physical_audit":p.After["consistency"]!["unexpected"]=true;break;case "backend":p.After["backend"]!["id"]="faer";break;default:p.After["observations"]!["samples"]![1]!["time_s"]=.5001;break;}var result=OutputObservationQualification.Compare(p.Operation,p.Circuit,[p.Before],new("1","succeeded",true,JsonSerializer.SerializeToElement(p.After)),Native());Assert.False(result.Agreed);Assert.Equal("output_observation_refused",result.Status);}}