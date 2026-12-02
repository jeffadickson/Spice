using System.Collections.Immutable;
using System.Numerics;
using Simulator.Client;
using Simulator.RequestedQualification;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;

public sealed class SensitivityQualificationTests
{
    // Deliberately fabricated ones test the comparison contract, not physics.
    private static (LinearSensitivityPlan Plan,LinearSensitivityResult Result,NativeRaw Raw) Fixture()
    {
        var plan=LinearSensitivitySelection.Prepare(DeckParser.Parse("shape\nI1 0 out 1m\nR1 out 0 1k\n.end\n",collectDeclarations:true),"out");
        var vectors=plan.Parameters.Select(p=>new LinearSensitivityVector(p.Name,p.Unit,Complex.One,p.InactiveReason)).ToImmutableArray();
        var result=new LinearSensitivityResult(vectors,null){PlanFingerprint=plan.Fingerprint};
        var raw=new NativeRaw(false,vectors.Select(v=>new RawVariable("v("+v.Name+")","voltage")).ToImmutableArray(),[vectors.Select(_=>new ComplexValue(1,0)).ToArray()]){PlotName="Sensitivity Analysis"};
        return(plan,result,raw);
    }
    [Fact]
    public void Full_identity_map_is_compared_without_dropping_fields()
    {var (plan,result,raw)=Fixture();var comparison=SensitivityQualification.Compare(plan,result,raw);Assert.True(comparison.Agreed);Assert.Equal(26,comparison.Observables.Length);}
    [Theory]
    [InlineData("native_dimension")]
    [InlineData("result_unit")]
    public void Metadata_mismatch_never_becomes_agreement(string fault)
    {
        var (plan,result,raw)=Fixture();
        if(fault=="native_dimension")raw=raw with{Variables=raw.Variables.SetItem(0,raw.Variables[0] with{Dimension="current"})};
        else result=result with{Vectors=result.Vectors.SetItem(0,result.Vectors[0] with{Unit="wrong"})};
        Assert.False(SensitivityQualification.Compare(plan,result,raw).Agreed);
    }
    [Theory]
    [InlineData("missing")]
    [InlineData("duplicate")]
    [InlineData("stale")]
    [InlineData("nonfinite")]
    public void Incomplete_or_invalid_maps_do_not_pass(string fault)
    {
        var (plan,result,raw)=Fixture();
        if(fault=="missing")result=result with{Vectors=result.Vectors.RemoveAt(0)};
        if(fault=="duplicate")raw=raw with{Variables=raw.Variables.SetItem(1,raw.Variables[0])};
        if(fault=="stale")result=result with{PlanFingerprint="stale"};
        if(fault=="nonfinite")raw=raw with{Points=[raw.Points[0].Select((v,i)=>i==0?new ComplexValue(double.NaN,0):v).ToArray()]};
        Assert.False(SensitivityQualification.Compare(plan,result,raw).Agreed);
    }
}
