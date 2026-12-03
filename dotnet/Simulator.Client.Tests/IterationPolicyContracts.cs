using System.Text.Json;
using Xunit;
namespace Simulator.Client.Tests;
public sealed class IterationPolicyContracts
{
    [Fact]
    public void NewControllerEvidenceSurvivesTypedReadWhileOldEvidenceStaysUnknown()
    {
        const string old="{\"method\":\"trapezoidal\",\"initialization\":\"operating_point\",\"accepted_steps\":2,\"rejected_steps\":0,\"attempts\":2,\"max_accepted_error\":0,\"linear_solves\":3,\"prepared_factors\":0,\"prepared_reuses\":0}";
        var legacy=JsonSerializer.Deserialize<IntegrationInfo>(old,WireFormat.Options)!;Assert.Null(legacy.TimeControl);Assert.Null(legacy.IterationPolicy);
        var current=old[..^1]+",\"time_control\":\"linear_iteration\",\"iteration_policy\":{\"policy\":\"xyce710_linear\",\"nonlinear_iterations_per_step\":0,\"growth_factor\":2,\"minimum_steps_between_breakpoints\":10,\"initial_span_factor\":0.005,\"restart_saved_step_factor\":0.1,\"minimum_step_policy\":\"finite_representable_progress_or_refusal\"}}";
        var decoded=JsonSerializer.Deserialize<IntegrationInfo>(current,WireFormat.Options)!;Assert.Equal("linear_iteration",decoded.TimeControl);Assert.Equal(10,decoded.IterationPolicy!.MinimumStepsBetweenBreakpoints);Assert.Equal(2,decoded.IterationPolicy.GrowthFactor);Assert.Equal(IterationControl.Xyce710Linear,decoded.IterationPolicy.Policy);
    }
    [Theory]
    [InlineData("\"unknown\"")][InlineData("\"XYCE710_LINEAR\"")][InlineData("1")][InlineData("0")]
    public void UnknownNamesAndNumericPolicyTokensCannotBecomeAQualifiedEnum(string token)
        =>Assert.Throws<JsonException>(()=>JsonSerializer.Deserialize<TransientConfiguration>("{\"stop_s\":1,\"max_step_s\":0.1,\"iteration_control\":"+token+"}",WireFormat.Options));
    [Fact]
    public void NewPolicyRoundtripsAndOldNullRequestsOmitTheField()
    {
        var old=new TransientConfiguration(1,.1);Assert.DoesNotContain("iteration_control",JsonSerializer.Serialize(old,WireFormat.Options));
        var current=old with{IterationControl=IterationControl.Xyce710Linear};var text=JsonSerializer.Serialize(current,WireFormat.Options);Assert.Contains("\"iteration_control\":\"xyce710_linear\"",text);Assert.Equal(current,JsonSerializer.Deserialize<TransientConfiguration>(text,WireFormat.Options));
    }}