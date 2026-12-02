using Simulator.Client;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;

/// <summary>Model preprocessing must reach the shared physical channel and charge model.</summary>
public sealed class Mos1ProcessTests
{
    private static BridgeResult Prepare(string model,string instance="L=2u W=6u",string family="NMOS",int level=1) =>
        OperatingPointSelection.Select(DeckParser.Parse($"Process\nVd d 0 1\nVg g 0 2\nM1 d g 0 0 mm {instance}\n.model mm {family}(LEVEL={level} {model})\n.end\n",collectDeclarations:true)).Prepared;

    [Theory][InlineData("NMOS",.8,48e-6,.30,.55,.9e-6,18e-6,.00096)][InlineData("PMOS",-.8,21e-6,.45,.61,1e-6,36e-6,.000756)]
    public void Original_line_driver_zero_junction_densities_retain_channel_body_and_oxide_physics(string family,double threshold,double kp,double gamma,double phi,double length,double width,double beta)
    {
        var result=Prepare(FormattableString.Invariant($"VTO={threshold:R} KP={kp:R} GAMMA={gamma:R} PHI={phi:R} LAMBDA=0 CGSO=0 CGDO=0 CJ=0 CJSW=0 TOX=18000N LD=0"),instance:FormattableString.Invariant($"L={length:R} W={width:R}"),family:family);
        Assert.True(result.Success,string.Join(',',result.Diagnostics.Select(d=>d.Code)));
        var channel=Assert.Single(result.Request!.Circuit.Elements.OfType<Mos1Channel>()).Model;
        Assert.Equal(threshold,channel.ThresholdVolts);Assert.Equal(beta,channel.BetaAmpsPerVoltSquared,14);
        Assert.Equal(gamma,channel.BodyEffectSqrtVolts);Assert.Equal(phi,channel.SurfacePotentialVolts);
        Assert.InRange(Math.Abs(channel.OxideFarads-(3.9*8.854214871e-12/18e-6)*width*length),0,1e-32);
        var body=Assert.Single(result.Request.Circuit.Elements.OfType<SpiceDiode>());
        Assert.Equal(1e-14,body.Model.SaturationAmps);Assert.Equal(0,body.Model.JunctionFarads);
        Assert.Empty(result.Request.Circuit.Elements.OfType<Capacitor>());
    }
    [Fact]
    public void Zero_densities_preserve_explicit_bulk_and_overlap_charge_companions()
    {
        var result=OperatingPointSelection.Select(DeckParser.Parse("Bulk charge\nVd d 0 1\nVg g 0 2\nVs s 0 0\nVb b 0 -.2\nM1 d g s b mm L=2u W=6u\n.model mm nmos(CJ=0 CJSW=0 CBD=2p CBS=3p CGSO=2e-7 CGDO=3e-7 TOX=10n)\n.end\n",collectDeclarations:true)).Prepared;
        Assert.True(result.Success,string.Join(',',result.Diagnostics.Select(d=>d.Code)));
        Assert.Equal(new[]{2e-12,3e-12},result.Request!.Circuit.Elements.OfType<SpiceDiode>().Select(d=>d.Model.JunctionFarads).Order().ToArray());
        var capacitances=result.Request.Circuit.Elements.OfType<Capacitor>().Select(c=>c.Farads).Order().ToArray();
        Assert.Equal(2,capacitances.Length);
        Assert.InRange(Math.Abs(capacitances[0]-1.2e-12),0,1e-27);Assert.InRange(Math.Abs(capacitances[1]-1.8e-12),0,1e-27);
        Assert.True(Assert.Single(result.Request.Circuit.Elements.OfType<Mos1Channel>()).Model.OxideFarads>0);
    }
    [Theory][InlineData("CJ=1p")][InlineData("CJSW=1p")][InlineData("CJ=-1p")][InlineData("CJSW=-1p")]
    [InlineData("CJ=0 CJ=0")][InlineData("CJSW=0 CJSW=0")][InlineData("CJ=1e999")]
    public void Unimplemented_area_and_sidewall_density_profiles_are_refused_atomically(string terms)
    {var result=Prepare("VTO=.7 KP=20u "+terms);Assert.False(result.Success);Assert.Null(result.Request);}
    [Fact]
    public void MobilityControlsMissingKpButNeverOverridesExplicitKp()
    {
        var low=Channel("TOX=10n UO=300");var high=Channel("TOX=10n UO=900");
        Assert.InRange(Math.Abs(high.BetaAmpsPerVoltSquared/low.BetaAmpsPerVoltSquared-3),0,1e-14);
        Assert.Equal(60e-6,Channel("TOX=10n UO=900 KP=20u").BetaAmpsPerVoltSquared,14);
        Assert.Equal(60e-6,Channel("TOX=0 UO=900").BetaAmpsPerVoltSquared,14);
    }
    [Theory]
    [InlineData("NMOS")]
    [InlineData("PMOS")]
    public void DopingDefaultsAreElectricalUnlessExplicitlyOverridden(string family)
    {
        var p=Prepare("TOX=10n NSUB=1e16 UO=600",family:family);
        Assert.True(p.Success,string.Join(',',p.Diagnostics.Select(d=>d.Code)));
        var m=Assert.Single(p.Request!.Circuit.Elements.OfType<Mos1Channel>()).Model;
        Assert.InRange(m.SurfacePotentialVolts,.69,.71);
        Assert.InRange(m.BodyEffectSqrtVolts,.16,.18);
        Assert.True(double.IsFinite(m.ThresholdVolts));
        var explicitModel=Channel("TOX=10n NSUB=1e16 UO=600 PHI=.8 GAMMA=.4 VTO=.7");
        Assert.Equal(.8,explicitModel.SurfacePotentialVolts);Assert.Equal(.4,explicitModel.BodyEffectSqrtVolts);Assert.Equal(.7,explicitModel.ThresholdVolts);
    }
    [Fact]
    public void LateralDiffusionChangesAllEffectiveLengthConsumersTogether()
    {
        var p=Prepare("TOX=10n KP=20u LD=.25u CGBO=1e-6");
        Assert.True(p.Success,string.Join(',',p.Diagnostics.Select(d=>d.Code)));
        var m=Assert.Single(p.Request!.Circuit.Elements.OfType<Mos1Channel>()).Model;
        Assert.InRange(Math.Abs(m.BetaAmpsPerVoltSquared-80e-6),0,1e-17);
        Assert.InRange(Math.Abs(m.OxideFarads-3.107829419721e-14),0,1e-25);
        Assert.Contains(p.Request.Circuit.Elements.OfType<Capacitor>(),c=>Math.Abs(c.Farads-1.5e-12)<1e-25);
    }
    [Fact]
    public void InactiveLevelThreeFieldsDoNotEnableLevelThreePhysics()
    {
        Assert.True(Prepare("TOX=10n VTO=.7 UO=966.5 NSUB=1.379e16 RSH=0 NFS=1e11 VMAX=4e5 XJ=5u DELTA=0 THETA=.05 ETA=.1 KAPPA=2").Success);
        Assert.False(Prepare("THETA=.05",level:3).Success);
        Assert.False(Prepare("TOX=10n mystery=1").Success);
    }
    [Theory]
    [InlineData("TOX=10n UO=0")][InlineData("TOX=10n UO=-1")]
    [InlineData("TOX=10n NSUB=1e10")][InlineData("TOX=10n NSUB=1.45e10")][InlineData("TOX=10n NSUB=1e16 PHI=1e308 GAMMA=1e308")][InlineData("TOX=10n NSUB=1e308")]
    [InlineData("TOX=10n NSS=-1")][InlineData("TOX=10n TPG=2")]
    [InlineData("LD=1u")][InlineData("LD=-1u")][InlineData("RSH=1")]
    public void InvalidOrUnqualifiedProcessRefusesAtomically(string terms)
    {
        var p=Prepare(terms);Assert.False(p.Success);Assert.Null(p.Request);Assert.Empty(p.Origins);
    }
    [FsCheck.Xunit.Property(MaxTest=32,Replay="3841,2026113007")]
    public void ExplicitKpIsIndependentOfPositiveMobility(FsCheck.PositiveInt input)
    {
        var mobility=1+input.Get%2000;var m=Channel($"TOX=10n UO={mobility} KP=20u");
        Assert.InRange(Math.Abs(m.BetaAmpsPerVoltSquared-60e-6),0,1e-17);
    }
    [Fact]
    public void NominalProcessDefaultsMatchIndependentlyQueriedNativeModels()
    {
        using var stream=typeof(Mos1ProcessTests).Assembly.GetManifestResourceStream("Mos1ProcessNativeGolden.json")!;
        using var gold=System.Text.Json.JsonDocument.Parse(stream);
        foreach(var row in gold.RootElement.GetProperty("rows").EnumerateArray())
        {
            var gate=row.GetProperty("gate").GetInt32();var family=row.GetProperty("family").GetString()!;
            var p=Prepare($"TOX=10n UO=850 NSUB=1e16 NSS=1e10 TPG={gate} LD=.2u",family:family);
            Assert.True(p.Success,string.Join(',',p.Diagnostics.Select(d=>d.Code)));
            var m=Assert.Single(p.Request!.Circuit.Elements.OfType<Mos1Channel>()).Model;
            // These goldens are actual model queries from the pinned oracle,
            // with a small explicit allowance for differing thermal constants.
            Assert.InRange(Math.Abs(m.ThresholdVolts-row.GetProperty("vto").GetDouble()),0,1e-7);
            Assert.InRange(Math.Abs(m.SurfacePotentialVolts-row.GetProperty("phi").GetDouble()),0,1e-7);
            Assert.InRange(Math.Abs(m.BodyEffectSqrtVolts-row.GetProperty("gamma").GetDouble()),0,1e-7);
            Assert.InRange(Math.Abs(m.BetaAmpsPerVoltSquared-row.GetProperty("kp").GetDouble()*3.75),0,1e-14);
        }
    }
    [Fact]
    public void NoOxideKeepsDopingAndMobilityOutOfElectricalDefaults()
    {
        var m=Channel("TOX=0 NSUB=1e16 UO=900");
        Assert.Equal(.6,m.SurfacePotentialVolts);Assert.Equal(0,m.BodyEffectSqrtVolts);
        Assert.Equal(0,m.ThresholdVolts);Assert.Equal(60e-6,m.BetaAmpsPerVoltSquared,14);
    }

    [Fact]
    public void HelperBoundaryRejectsInvalidResultsWithoutDownstreamMasking()
    {
        var cases=new (Dictionary<string,double> Values,double Cox)[] {
            (new(){{"KP",0}},1),(new(){{"PHI",0}},1),(new(){{"GAMMA",-1}},1),
            (new(){{"LD",1e-6}},1),(new(){{"NSUB",0}},0),
            (new(){{"UO",1e308}},1e308),
            (new(){{"NSUB",1e16},{"VTO",.7}},1e-320),
            (new(){{"NSUB",1e16},{"PHI",1e308},{"GAMMA",1e308}},1)
        };
        foreach(var (values,cox) in cases)
        {
            Assert.False(Mos1ProcessPreparation.TryDerive(values,false,2e-6,cox,out var invalid));
            Assert.Null(invalid);
        }
        Assert.True(Mos1ProcessPreparation.TryDerive(new Dictionary<string,double>(),false,2e-6,1,out var valid));
        Assert.NotNull(valid);
    }
    private static Mos1Model Channel(string terms)
    {
        var p=Prepare(terms);Assert.True(p.Success,string.Join(',',p.Diagnostics.Select(d=>d.Code)));
        return Assert.Single(p.Request!.Circuit.Elements.OfType<Mos1Channel>()).Model;
    }
}
