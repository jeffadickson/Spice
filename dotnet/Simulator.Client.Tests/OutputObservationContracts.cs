using System.Text.Json;
using System.Text.Json.Nodes;
using Xunit;
namespace Simulator.Client.Tests;
public sealed class OutputObservationContracts
{
    private static JsonObject Fixture()=>JsonNode.Parse("""
    {"schema_version":"1","case_id":"output","status":"succeeded","complete":true,"signals":[{"id":"v(out)","quantity":"voltage","unit":"V"}],"samples":[{"time_s":0,"values":[1]},{"time_s":1,"values":[2]}],"ac_samples":[],"measurements":[],"assertions":[],"request_sha256":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","backend":{"id":"lu","placement":"cpu","max_unknowns":1535,"sparse":false,"gpu":false,"complex":true,"prepared_real":true,"provider_version":"test"},"observations":{"samples":[{"time_s":0.5,"values":[1.5]}],"info":{"profile":"grounded_rc_algebraic_v1","audit_scope":"algebraic_observation_consistency","storage_interpolation":"piecewise_linear_accepted_storage_voltage","backend_id":"lu","storage_nodes":["out"],"query_count":1,"endpoint_reuses":0,"reconstructed_samples":1,"linear_solves":1,"physical_request_sha256":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","query_times_sha256":"7aef695f3090046f354f859ff1e319ca18f4c7c6f937f33bcad40ead8b8a9666","accepted_public_trajectory_sha256":"030715d0ea877f22ce1cb2fa92b83bf088bb37af04ce673a3d238c13a159632d","accepted_full_trajectory_sha256":"030715d0ea877f22ce1cb2fa92b83bf088bb37af04ce673a3d238c13a159632d"},"consistency":{"checks":[{"id":"observation_storage_derivative","status":"not_checked","discrepancy":null,"tolerance":null,"unit":"A","reason":"No continuous derivative proof"},{"id":"observation_storage_energy","status":"not_checked","discrepancy":null,"tolerance":null,"unit":"J","reason":"No continuous energy proof"}]}}}
    """)!.AsObject();
    private static ResultManifest Read(JsonObject value)=>new SimulationResponse("1","succeeded",true,JsonSerializer.SerializeToElement(value)).ReadManifest();
    [Fact]
    public void TypedOptionalResultRetainsScopeAndOldPayloadStaysAbsent(){var doc=Fixture();var result=Read(doc);Assert.Single(result.Observations!.Samples);Assert.Equal("algebraic_observation_consistency",result.Observations.Info.AuditScope);Assert.Equal("not_checked",result.Observations.Consistency.Checks[0].Status);doc.Remove("observations");Assert.Null(Read(doc).Observations);}
    [Theory]
    [InlineData("missing_count")][InlineData("wrong_backend")][InlineData("wrong_trace")][InlineData("wrong_queries")][InlineData("wrong_scope")][InlineData("unknown_profile")][InlineData("unknown_storage")][InlineData("missing_values")][InlineData("derivative_claimed_passed")]
    public void PartialOrForgedObservationMetadataCannotBecomeACompleteResult(string fault)
    {
        var doc=Fixture();var info=doc["observations"]!["info"]!.AsObject();
        switch(fault){case "missing_count":info.Remove("query_count");break;case "wrong_backend":info["backend_id"]="faer";break;case "wrong_trace":info["accepted_public_trajectory_sha256"]=new string('0',64);break;case "wrong_queries":info["query_times_sha256"]=new string('0',64);break;case "wrong_scope":info["audit_scope"]="physical_capacitor_proof";break;case "unknown_profile":info["profile"]="future_unknown";break;case "unknown_storage":info["storage_nodes"]=new JsonArray("ghost");break;case "missing_values":doc["observations"]!["samples"]![0]!.AsObject().Remove("values");break;case "derivative_claimed_passed":doc["observations"]!["consistency"]!["checks"]![0]!["status"]="passed";doc["observations"]!["consistency"]!["checks"]![0]!["discrepancy"]=0;doc["observations"]!["consistency"]!["checks"]![0]!["tolerance"]=1;break;}
        Assert.Throws<InvalidDataException>(()=>Read(doc));
    }
    [Theory]
    [InlineData("contradictory_mandatory")][InlineData("duplicate_other")][InlineData("derivative_units")][InlineData("energy_units")]
    public void NewAccountingCannotPublishContradictoryIdentitiesOrWrongMandatoryUnits(string fault)
    {
        var doc=Fixture();var checks=doc["observations"]!["consistency"]!["checks"]!.AsArray();
        if(fault=="contradictory_mandatory"){var extra=JsonNode.Parse(checks[0]!.ToJsonString())!;extra["status"]="passed";extra["discrepancy"]=0;extra["tolerance"]=1;checks.Add(extra);}
        else if(fault=="duplicate_other"){var extra=JsonNode.Parse("{\"id\":\"observation_algebraic:kcl:out\",\"status\":\"passed\",\"discrepancy\":0,\"tolerance\":1,\"unit\":\"A\",\"reason\":\"test\"}")!;checks.Add(extra);checks.Add(JsonNode.Parse(extra.ToJsonString()));}
        else checks[fault=="derivative_units"?0:1]!["unit"]=fault=="derivative_units"?"J":"A";
        Assert.Throws<InvalidDataException>(()=>Read(doc));
    }    [Theory]
    [InlineData("empty_policy")][InlineData("missing_policy")][InlineData("missing_lte")][InlineData("lte_true")][InlineData("wrong_growth")][InlineData("wrong_time_control")][InlineData("missing_count")]
    public void PresentIterationPolicyCannotManufactureControllerEvidence(string fault)
    {
        var doc=Fixture();doc.Remove("observations");doc["integration"]=JsonNode.Parse("""
        {"method":"trapezoidal","initialization":"operating_point","accepted_steps":1,"rejected_steps":0,"attempts":1,"max_accepted_error":0,"linear_solves":2,"prepared_factors":0,"prepared_reuses":0,"retained_midpoints":0,"time_control":"linear_iteration","iteration_policy":{"policy":"xyce710_linear","nonlinear_iterations_per_step":0,"growth_factor":2,"minimum_steps_between_breakpoints":10,"initial_span_factor":0.005,"restart_saved_step_factor":0.1,"minimum_step_policy":"finite_representable_progress_or_refusal","lte_evaluated":false,"restart_rule":"min(previous_actual_step,0.1*min(saved_proposal,next_event_span),authored_maximum,next_event_span/10)"}}
        """);var integration=doc["integration"]!.AsObject();var policy=integration["iteration_policy"]!.AsObject();
        switch(fault){case "empty_policy":integration["iteration_policy"]=new JsonObject();break;case "missing_policy":policy.Remove("policy");break;case "missing_lte":policy.Remove("lte_evaluated");break;case "lte_true":policy["lte_evaluated"]=true;break;case "wrong_growth":policy["growth_factor"]=8;break;case "wrong_time_control":integration["time_control"]="adaptive";break;case "missing_count":policy.Remove("nonlinear_iterations_per_step");break;}
        Assert.Throws<InvalidDataException>(()=>Read(doc));
    }}