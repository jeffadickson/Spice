using System.Text.Json;
namespace Simulator.Client;
// Present new controller evidence is strict; absence on old results stays unknown.
internal static class IterationPolicyValidation
{
    internal static void Validate(ResultManifest manifest,JsonElement payload)
    {
        var integration=manifest.Integration;
        if(integration?.IterationPolicy is null&&integration?.TimeControl!="linear_iteration")return;
        if(integration?.IterationPolicy is not {} policy||integration.TimeControl!="linear_iteration")throw new InvalidDataException("Incomplete or contradictory iteration policy.");
        var record=payload.GetProperty("integration");ObservationProvenance.Fields(record,"time_control","iteration_policy");
        ObservationProvenance.Fields(record.GetProperty("iteration_policy"),"policy","nonlinear_iterations_per_step","growth_factor","minimum_steps_between_breakpoints","initial_span_factor","restart_saved_step_factor","minimum_step_policy","lte_evaluated","restart_rule");
        if(policy.Policy!=IterationControl.Xyce710Linear||policy.NonlinearIterationsPerStep!=0||policy.GrowthFactor!=2||policy.MinimumStepsBetweenBreakpoints!=10||policy.InitialSpanFactor!=0.005||policy.RestartSavedStepFactor!=0.1||policy.MinimumStepPolicy!="finite_representable_progress_or_refusal"||policy.LteEvaluated is not false||policy.RestartRule!="min(previous_actual_step,0.1*min(saved_proposal,next_event_span),authored_maximum,next_event_span/10)")throw new InvalidDataException("Unqualified iteration policy metadata.");
        if(integration.Method is not ("backward_euler" or "trapezoidal")||integration.Initialization!="operating_point"||integration.RetainedMidpoints is not 0)throw new InvalidDataException("Iteration policy contradicts integration profile.");
    }
}