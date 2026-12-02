#:property PublishAot=false
using System.Globalization;
using System.Text.Json;
if(args.Length!=2||args[1] is not ("fixed" or "native")||!Directory.Exists(args[0]))throw new ArgumentException("Existing evidence root required");
var results=new List<object>();
foreach(var family in new[]{"lc","rlc"}) {
 var ours=Read(Path.Combine(args[0],family+"-history-"+args[1]+".csv"),',');var native=Read(Path.Combine(args[0],family+"-ngspice.dat"),' ');
 if(native.Length<2||native.Zip(native.Skip(1)).Any(p=>p.Second[0]<=p.First[0]))throw new InvalidDataException("Native time coordinates are not strictly increasing");
 var signals=new List<object>();for(int signal=1;signal<=3;signal++) {
  int failures=0;double maximum=0;var counterexamples=new List<object>();foreach(var row in ours) {
   var t=row[0];if(t<native[0][0]||t>native[^1][0])throw new InvalidDataException("Reference coverage gap");
   int hi=Array.FindIndex(native,r=>r[0]>=t);if(hi<0)throw new InvalidDataException("Missing bracketing coordinate");
   double expected=hi==0?native[0][signal]:native[hi-1][signal]+(native[hi][signal]-native[hi-1][signal])*(t-native[hi-1][0])/(native[hi][0]-native[hi-1][0]);
   double actual=signal==3?-row[3]:row[signal],error=Math.Abs(actual-expected),absolute=signal==3?1e-9:1e-6;
   if(error>absolute+1e-4*Math.Abs(expected)){failures++;counterexamples.Add(new{time=t,actual,expected,error});}maximum=Math.Max(maximum,error);
  }
  signals.Add(new{signal=signal==1?"v(input)":signal==2?"v(output)":"i(vdrive)",points=ours.Length,failures,maximum_absolute_error=maximum,absolute_tolerance=signal==3?1e-9:1e-6,relative_tolerance=1e-4,counterexamples});
 }
 results.Add(new{family,scope="Native model-only reuse, independent terminated-line solve; not product core or original deck",native_points=native.Length,compared_points=ours.Length,mode=args[1],coordinate_policy=args[1]=="native"?"Every actual native accepted endpoint; model-only diagnostic":"Linear interpolation of native adaptive output at every fixed0.1ns point, no exclusions",signals});
}
File.WriteAllText(Path.Combine(args[0],"native-history-"+args[1]+"-comparison.json"),JsonSerializer.Serialize(results,new JsonSerializerOptions{WriteIndented=true}));
// Unknown, malformed or nonfinite numerical data must fail qualification.
static double[][] Read(string path,char delimiter) {
 var rows=File.ReadLines(path).Skip(1).Where(s=>!string.IsNullOrWhiteSpace(s)).Select(s=>s.Split(delimiter,StringSplitOptions.RemoveEmptyEntries|StringSplitOptions.TrimEntries).Select(x=>double.Parse(x,CultureInfo.InvariantCulture)).ToArray()).ToArray();
 if(rows.Length<2||rows.Any(r=>r.Length!=(delimiter==','?5:4)||r.Any(v=>!double.IsFinite(v)))||rows.Zip(rows.Skip(1)).Any(p=>p.Second[0]<=p.First[0]))throw new InvalidDataException("Finite, complete signals on a strictly increasing time grid required");
 return rows;
}



