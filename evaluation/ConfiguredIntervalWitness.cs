#:property PublishAot=false
using System;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;

// Managed qualification helper, not product code or a formal IEEE proof.
// Compare the exact original/71 predicates with an independently ordered domain.
if(args is not [var output] || !Path.IsPathFullyQualified(output)
    || !Directory.Exists(Path.GetDirectoryName(output)) || File.Exists(output))
    throw new ArgumentException("Provide one fresh absolute output file under an existing artifact directory.");
if(OperatingSystem.IsWindows() && !string.Equals(Path.GetPathRoot(output),"E:\\",StringComparison.OrdinalIgnoreCase))
    throw new ArgumentException("Keep witness output on E:.");
static double Bits(long bits)=>BitConverter.Int64BitsToDouble(bits);
var values=new[]{double.NaN,Bits(0x7ff8000000000001L),double.NegativeInfinity,double.PositiveInfinity,
    -double.MaxValue,-double.MaxValue/2,-2.0,-1.0,-.25,-Bits(1),Bits(long.MinValue),0.0,Bits(1),
    Bits(0x000fffffffffffffL),Bits(0x0010000000000000L),.25,.5,Math.BitDecrement(1.0),1.0,
    Math.BitIncrement(1.0),2.0,double.MaxValue/2,double.MaxValue}
    .DistinctBy(BitConverter.DoubleToInt64Bits).ToArray();
var stops=new[]{Bits(1),Bits(0x0010000000000000L),1.0,2.0,double.MaxValue};
var cases=0;
foreach(var before in values) foreach(var after in values) foreach(var stop in stops) {
    var admissible=before>=0 && before<=stop && after>before && after<=stop;
    if(Original(before,after,stop)!=!admissible || Mutant71(before,after,stop)!=!admissible)
        throw new InvalidDataException("Guard/specification disagreement in the retained corner grid.");
    cases++;
}
var abstractCases=0;
for(var mask=0;mask<64;mask++) {
    var a=(mask&1)!=0;var b=(mask&2)!=0;var c=(mask&4)!=0;
    var d=(mask&8)!=0;var e=(mask&16)!=0;var f=(mask&32)!=0;
    // IEEE-derived implications used by the manual argument:
    // with finite previous time, nonfinite after implies nonfinite h;
    // with finite, nonnegative previous and finite after, a nonfinite h is <=0.0
    var assumptions=(a||!c||d)&&(a||b||c||!d||e);
    if(!assumptions)continue;
    if((a||b||c||d||e||f)!=(a||b||(c&&d)||e||f))throw new InvalidDataException("Conditional Boolean mismatch.");
    abstractCases++;
}
// Removing the independent negative-start guard invalidates that argument.
// This is explicitly outside the present admissible input domain.
var start=-double.MaxValue;var end=double.MaxValue;var h=end-start;
var originalWithoutNegativeGuard=!double.IsFinite(start)||!double.IsFinite(end)||!double.IsFinite(h)||h<=0||end>double.MaxValue;
var mutantWithoutNegativeGuard=!double.IsFinite(start)||(!double.IsFinite(end)&&!double.IsFinite(h))||h<=0||end>double.MaxValue;
if(!double.IsPositiveInfinity(h)||!originalWithoutNegativeGuard||mutantWithoutNegativeGuard)
    throw new InvalidDataException("Missing guard-dependency counterexample.");
File.WriteAllText(output,JsonSerializer.Serialize(new {
    state="passed_bounded_witnesses",cases,abstract_cases=abstractCases,
    corner_bits=values.Select(x=>BitConverter.DoubleToInt64Bits(x).ToString("X16")),
    stop_bits=stops.Select(x=>BitConverter.DoubleToInt64Bits(x).ToString("X16")),
    guard_dependency_counterexample=new {before=start,after=end,h_positive_infinity=true,
        original_without_negative_guard=originalWithoutNegativeGuard,mutant_without_negative_guard=mutantWithoutNegativeGuard},
    runtime=RuntimeInformation.FrameworkDescription,source_sha256=Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(Source()))),
    native_aot=false,formal_proof=false,
    limitations=new[]{"Finite corner witnesses and exhaustive Boolean assignments under explicit assumptions; no formal proof of binary64 arithmetic.",
        "Review applies to exact guard71 with other guards unchanged; not a generic OR-to-AND equivalence or future-caller claim."}
},new JsonSerializerOptions{WriteIndented=true}));
static bool Original(double before,double after,double stop) {
    var h=after-before;
    return !double.IsFinite(before)||before<0||!double.IsFinite(after)||!double.IsFinite(h)||h<=0||after>stop;
}
static bool Mutant71(double before,double after,double stop) {
    var h=after-before;
    return !double.IsFinite(before)||before<0||(!double.IsFinite(after)&&!double.IsFinite(h))||h<=0||after>stop;
}
static string Source([CallerFilePath]string path="")=>path;
