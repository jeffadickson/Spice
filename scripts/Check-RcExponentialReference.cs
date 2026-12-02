#:property TargetFramework=net10.0
#:property PublishAot=false
#nullable enable
using System.Text.Json;

// Independent closed-form diagnostic for the frozen BUG_981_SON RC fixture.
// This does not replace its original-default ngspice conformance comparison.
try
{
if(args.Length!=1 || !Directory.Exists(args[0])) throw new ArgumentException("Existing RC artifact root required.");
var root=Path.GetFullPath(args[0]);
var reports=new List<object>();
int totalFailures=0;
foreach(var backend in new[]{"faer","intel"})
{
    var directory=Path.Combine(root,"original-"+backend,"cases","0000","requested_0");
    if(!Directory.Exists(directory)) throw new DirectoryNotFoundException(directory);
    using var request=JsonDocument.Parse(File.ReadAllText(Path.Combine(directory,"00000.request.json")));
    var elements=request.RootElement.GetProperty("circuit").GetProperty("elements");
    if(elements.GetArrayLength()!=4 || elements[0].GetProperty("volts").GetDouble()!=2 ||
       elements[2].GetProperty("ohms").GetDouble()!=1 || elements[3].GetProperty("farads").GetDouble()!=1)
        throw new InvalidDataException("Diagnostic requires the original 2V/1ohm/1F fixture.");
    var wave=request.RootElement.GetProperty("analysis").GetProperty("options").GetProperty("sources")[0].GetProperty("waveform");
    if(wave.GetProperty("kind").GetString()!="exponential" || wave.GetProperty("initial").GetDouble()!=0 ||
       wave.GetProperty("pulsed").GetDouble()!=5 || wave.GetProperty("rise_delay_s").GetDouble()!=.001 ||
       wave.GetProperty("rise_tau_s").GetDouble()!=.001 || wave.GetProperty("fall_delay_s").GetDouble()<=.005)
        throw new InvalidDataException("Diagnostic source profile differs.");
    using var document=JsonDocument.Parse(File.ReadAllText(Path.Combine(directory,"00000.response.json")));
    var response=document.RootElement;
    if(response.GetProperty("status").GetString()!="succeeded" || !response.GetProperty("complete").GetBoolean())
        throw new InvalidDataException("Incomplete response.");
    var names=response.GetProperty("signals").EnumerateArray().Select(v=>v.GetProperty("id").GetString()!).ToArray();
    var selected=new[]{"v(n1)","v(n2)","v(n3)","i(e0)","i(e1)"}.Select(name=>Array.IndexOf(names,name)).ToArray();
    if(names.Distinct(StringComparer.Ordinal).Count()!=names.Length || selected.Any(i=>i<0))
        throw new InvalidDataException("Missing or ambiguous observables.");
    int checks=0,failures=0,samples=0;double maxVoltage=0,maxCurrent=0;
    foreach(var sample in response.GetProperty("samples").EnumerateArray())
    {
        double time=sample.GetProperty("time_s").GetDouble();
        if(!double.IsFinite(time)||time<0||time>.005)throw new InvalidDataException("Invalid time coordinate.");
        double elapsed=Math.Max(0.0,time-.001), a=Math.Exp(-elapsed), b=Math.Exp(-elapsed/.001);
        // C*y' + y/R = input/R, with y(0)=2V and effective EXP delay=1ms.
        double source=2+5*(1-b), capacitor=2+5/.999*((1-a)-.001*(1-b));
        double deliveredCurrent=5/.999*(a-b);
        double[] expected=[2,source,capacitor,-deliveredCurrent,-deliveredCurrent];
        var values=sample.GetProperty("values");
        if(values.GetArrayLength()!=names.Length)throw new InvalidDataException("Incomplete sample.");
        for(int column=0;column<selected.Length;column++)
        {
            double actual=values[selected[column]].GetDouble(),error=Math.Abs(actual-expected[column]);
            if(!double.IsFinite(error))throw new InvalidDataException("Nonfinite result.");
            double bound=(column<3?1e-6:1e-9)+1e-4*Math.Abs(expected[column]);
            checks++;if(error>bound)failures++;
            if(column<3)maxVoltage=Math.Max(maxVoltage,error);else maxCurrent=Math.Max(maxCurrent,error);
        }
        samples++;
    }
    if(samples<2)throw new InvalidDataException("Missing trajectory.");
    int unavailable=response.GetProperty("consistency").GetProperty("checks").EnumerateArray().Count(c=>
        c.GetProperty("status").GetString()=="not_checked" && c.GetProperty("id").GetString()!.StartsWith("kcl:",StringComparison.Ordinal));
    reports.Add(new{backend,samples,checks,failures,maximum_voltage_error_V=maxVoltage,maximum_current_error_A=maxCurrent,precision_not_checked=unavailable});
    totalFailures+=failures;
}
var report=new{scope="Closed-form ideal RC diagnostic at every returned original-deck sample; no original-default agreement gain",results=reports,
    bounds="Unchanged cohort voltage1e-6/current1e-9 absolute plus1e-4 relative",limitations="Finite double-precision analytic evaluation, not a global integration-error proof; precision-limited KCL remains explicitly unavailable."};
string text=JsonSerializer.Serialize(report,new JsonSerializerOptions{WriteIndented=true});
File.WriteAllText(Path.Combine(root,"parent-analytic-rc-v2.json"),text);Console.WriteLine(text);
return totalFailures==0?0:1;
}
catch(Exception error) when(error is ArgumentException or IOException or InvalidDataException or JsonException or InvalidOperationException or FormatException or KeyNotFoundException or UnauthorizedAccessException)
{
    Console.Error.WriteLine(JsonSerializer.Serialize(new{status="invalid_reference_input",complete=false,error=error.Message}));
    return 2;
}
