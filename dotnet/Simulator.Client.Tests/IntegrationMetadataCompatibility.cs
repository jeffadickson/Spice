using System.Text.Json;
using Simulator.Client;
using Xunit;

/// <summary>Additional numerical evidence must preserve the existing DTO constructor and deconstruction ABI.</summary>
public sealed class IntegrationMetadataCompatibility
{
    [Fact]
    public void ExistingConstructorAndDeconstructionRemainFourteenArgumentContracts()
    {
        Assert.Equal(14,Assert.Single(typeof(IntegrationInfo).GetConstructors()).GetParameters().Length);
        Assert.Equal(14,typeof(IntegrationInfo).GetMethod("Deconstruct")!.GetParameters().Length);
    }

    [Fact]
    public void NewOptionalEvidenceSurvivesThePublicSerializer()
    {
        var original=new IntegrationInfo("backward_euler","operating_point",1,0,1,0,3,0,0)
            {EffectiveVoltageAbsoluteTolerance=1e-12,EffectiveRelativeTolerance=1e-12,MemorylessInterpolationControl=true,LinearRcInterpolationControl=true,LinearRcAbsoluteRecoveries=2};
        var copy=JsonSerializer.Deserialize<IntegrationInfo>(JsonSerializer.Serialize(original,WireFormat.Options),WireFormat.Options)!;
        Assert.Equal(1e-12,copy.EffectiveVoltageAbsoluteTolerance);
        Assert.Equal(1e-12,copy.EffectiveRelativeTolerance);
        Assert.True(copy.MemorylessInterpolationControl);
        Assert.True(copy.LinearRcInterpolationControl);
        Assert.Equal(2,copy.LinearRcAbsoluteRecoveries);
    }

    [Fact]
    public void OldPayloadDoesNotInventMissingNumericalEvidence()
    {
        var old=JsonSerializer.Deserialize<IntegrationInfo>("""{"method":"backward_euler","initialization":"operating_point","accepted_steps":1,"rejected_steps":0,"attempts":1,"max_accepted_error":0,"linear_solves":3,"prepared_factors":0,"prepared_reuses":0}""",WireFormat.Options)!;
        Assert.Null(old.EffectiveVoltageAbsoluteTolerance);
        Assert.Null(old.EffectiveRelativeTolerance);
        Assert.Null(old.MemorylessInterpolationControl);
        Assert.Null(old.LinearRcInterpolationControl);
        Assert.Null(old.LinearRcAbsoluteRecoveries);
    }
}
