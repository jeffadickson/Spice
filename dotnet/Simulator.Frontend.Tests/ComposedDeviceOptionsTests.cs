using Simulator.Client;
using Simulator.Frontend;
using Simulator.Syntax;
using Xunit;
namespace Simulator.Frontend.Tests;
public sealed class ComposedDeviceOptionsTests
{
    private static RequestedAnalysisPlan Prepare(string options,string prefix="",string model="npn(level=4)")=>RequestedAnalysis.Prepare(DeckParser.Parse($"Composed options\n{prefix}Vc c 0 1\nVb b 0 .6\nQ1 c b 0 qm\n.model qm {model}\n{options}\n.op\n.end\n",collectDeclarations:true));
    [Fact]public void Temperature_and_reporting_bind_without_losing_the_reporting_omission(){
        var p=Prepare(".options temp=150 noacct");Assert.True(p.Success,string.Join(',',p.Diagnostics.Select(d=>d.Code)));
        var q=Assert.Single(Assert.Single(p.Operations[0].Requests).Circuit.Elements.OfType<Vbic>());Assert.Equal(150,q.Model.TemperatureCelsius);
        Assert.Contains(p.Observations,o=>o.Reason=="reporting_options_not_selected");
    }
    [Theory][InlineData(0)][InlineData(1e-13)][InlineData(1e-6)]
    public void Device_gmin_reaches_the_model_without_a_global_shunt(double gmin){
        var p=Prepare(".options gmin="+gmin.ToString("R",System.Globalization.CultureInfo.InvariantCulture)+" noacct");Assert.True(p.Success,string.Join(',',p.Diagnostics.Select(d=>d.Code)));
        var r=Assert.Single(p.Operations[0].Requests);Assert.Equal(gmin,Assert.Single(r.Circuit.Elements.OfType<Vbic>()).Model.GminSiemens);
        if(r.Analysis is OperatingPointNewton n)Assert.Null(n.Options.GminSiemens);
    }
    [Theory][InlineData(".options temp=150 gmin=1e-13 noacct")][InlineData(".options temp=150 noacct\n.options gmin=1e-13")]
    public void Both_physical_options_compose_in_either_card_layout(string options){
        var p=Prepare(options);Assert.True(p.Success,string.Join(',',p.Diagnostics.Select(d=>d.Code)));
        var q=Assert.Single(Assert.Single(p.Operations[0].Requests).Circuit.Elements.OfType<Vbic>());Assert.Equal(150,q.Model.TemperatureCelsius);Assert.Equal(1e-13,q.Model.GminSiemens);
    }
    [Theory][InlineData(".options temp=150 temp=150 noacct")][InlineData(".options gmin=1e-13\n.options gmin=1e-12")][InlineData(".temp 27\n.options temp=150 noacct")][InlineData(".options temp=150 unknown=1 noacct")][InlineData(".options gmin=-1 noacct")][InlineData(".options temp=-273.15 noacct")]
    public void Ambiguous_invalid_and_unknown_companions_refuse_atomically(string options){var p=Prepare(options);Assert.False(p.Success);Assert.Empty(p.Operations);Assert.NotEmpty(p.Diagnostics);}
    [Fact]public void Unconnected_semiconductor_gmin_is_not_silently_accepted(){var p=Prepare(".options gmin=1e-13 noacct",model:"npn(IS=1f BF=100)");Assert.False(p.Success);Assert.Empty(p.Operations);}
    [Fact]public void Large_device_gmin_does_not_create_linear_node_shunts(){
        var p=RequestedAnalysis.Prepare(DeckParser.Parse("Linear Gmin\nV1 in 0 2\nR1 in out 1k\nR2 out 0 1k\n.options gmin=1 noacct\n.op\n.end\n",collectDeclarations:true));
        Assert.True(p.Success);var r=Assert.Single(p.Operations[0].Requests);Assert.Equal(3,r.Circuit.Elements.Length);Assert.Equal(2,r.Circuit.Elements.OfType<Resistor>().Count());
        if(r.Analysis is OperatingPointNewton n)Assert.Null(n.Options.GminSiemens);
    }
    [Theory][InlineData(".options temp=150 noacct mystery=1")][InlineData(".options gmin=1 numdgt=18")][InlineData(".options temp={150} noacct")][InlineData(".options gmin=abc noacct")]
    public void Unsupported_companions_and_wider_expressions_remain_unhandled(string options){Assert.False(Prepare(options).Success);}    [Fact]public void Generated_metadata_retains_physical_terms_and_individual_reporting_ranges(){
        var syntax=DeckParser.Parse("Metadata\n.options TEMP=150 GMIN=1e-13 NOACCT\n.end\n",collectDeclarations:true);
        var card=Assert.Single(syntax.Declarations!.Cards.Where(c=>!c.DevicePhysicalOptions.IsEmpty));
        Assert.Equal(new[]{"TEMP","GMIN"},card.DevicePhysicalOptions.Select(p=>p.Name));
        var reporting=Assert.Single(card.DeviceOptionReports);Assert.Equal("NOACCT","Metadata\n.options TEMP=150 GMIN=1e-13 NOACCT\n.end\n".Substring(reporting.Start,reporting.Length));
        Assert.False(card.ReportingOptionsOnly);
    }
    [Fact]public void Native_bsim4_receives_device_gmin_as_well(){
        var p=RequestedAnalysis.Prepare(DeckParser.Parse("BSIM4 options\nVd d 0 1\nVg g 0 1\nM1 d g 0 0 mm l=1u w=10u\n.model mm nmos(level=14 version=4.82)\n.options GMIN=1e-3 NOACCT\n.op\n.end\n",collectDeclarations:true));
        Assert.True(p.Success);Assert.Equal(1e-3,Assert.Single(Assert.Single(p.Operations[0].Requests).Circuit.Elements.OfType<Bsim482>()).Model.GminSiemens);
    }
    [Theory][InlineData(".options gmin=1e309 noacct")][InlineData(".options temp=1e309 noacct")][InlineData(".subckt unused a b\n.options gmin=1e-13 noacct\n.ends unused")]
    public void Nonfinite_or_unscoped_device_options_refuse_atomically(string options){var p=Prepare(options);Assert.False(p.Success);Assert.Empty(p.Operations);}    [Theory]
    [InlineData(".options TEMP=27 GMIN=1e-3 NOACCT")]
    [InlineData(".options TEMP=150 GMIN=0 NOACCT NUMDGT=15")]
    [InlineData(".options TEMP=27 NOACCT\n+ NUMDGT=15")]
    [InlineData(".options NOACCT\n+ TEMP=150 GMIN=0 NUMDGT=15")]
    public void Projection_preserves_every_physical_term_and_masks_only_reporting(string options){
        var text="Projection\nV1 n 0 1\nR1 n 0 1k\n"+options+"\n.op\n.end\n";
        var syntax=DeckParser.Parse(text,collectDeclarations:true);var plan=RequestedAnalysis.Prepare(syntax);Assert.True(plan.Success);
        var projected=Simulator.RequestedQualification.OriginalProjection.Create(text,syntax,Assert.Single(plan.Operations),plan);
        foreach(var card in syntax.Declarations!.Cards.Where(c=>!c.DevicePhysicalOptions.IsEmpty)){
            foreach(var term in card.DevicePhysicalOptions)Assert.Equal(text.Substring(term.Range.Start,term.Range.Length),projected.Text.Substring(term.Range.Start,term.Range.Length));
            foreach(var range in card.DeviceOptionReports)Assert.All(projected.Text.Substring(range.Start,range.Length),c=>Assert.True(char.IsWhiteSpace(c)));
        }
    }
    [Theory]
    [InlineData("D1 n 0 dm\n.model dm D(IS=1f)")]
    [InlineData("M1 n g 0 0 mm L=1u W=10u\n.model mm NMOS(LEVEL=1 VTO=.5 KP=1m)")]
    [InlineData("Q1 n g 0 qm\nQ2 n g 0 q4\n.model qm NPN(IS=1f BF=100)\n.model q4 NPN(LEVEL=4)")]
    public void Each_unconnected_junction_family_blocks_explicit_gmin(string devices){
        var prefix="Junction profile\nV1 n 0 1\nV2 g 0 .6\n"+devices+"\n";
        var baseline=RequestedAnalysis.Prepare(DeckParser.Parse(prefix+".op\n.end\n",collectDeclarations:true));Assert.True(baseline.Success,string.Join(',',baseline.Diagnostics.Select(d=>d.Code)));
        var rejected=RequestedAnalysis.Prepare(DeckParser.Parse(prefix+".options GMIN=1e-13 NOACCT\n.op\n.end\n",collectDeclarations:true));
        Assert.Empty(rejected.Operations);Assert.Contains(rejected.Diagnostics,d=>d.Code=="unsupported_device_gmin_profile");
    }}
