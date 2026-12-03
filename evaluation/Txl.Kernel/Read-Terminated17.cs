#:property PublishAot=false
using System.Globalization;
using System.Text.Json;
var lines=File.ReadAllLines(args[0]);string[] expected={"time","v(drive)","v(input)","v(output)","i(vdrive)","line_i1","line_i2"};
string[] Words(string x)=>x.Split((char[]?)null,StringSplitOptions.RemoveEmptyEntries);
if(!Words(lines[0]).SequenceEqual(expected))throw new Exception("Missing/reordered17digit observations");
var rows=lines.Skip(1).Where(x=>!string.IsNullOrWhiteSpace(x)).Select(x=>{var w=Words(x);if(w.Length!=7)throw new Exception("shape");return w.Select(t=>double.Parse(t,CultureInfo.InvariantCulture)).ToArray();}).ToArray();
if(rows.Length!=226||rows.Any(r=>r.Any(x=>!double.IsFinite(x))))throw new Exception("fullpoint/finite");
for(int k=1;k<rows.Length;k++)if(rows[k][0]<=rows[k-1][0])throw new Exception("timeorder");
string F(double v)=>v.ToString("R",CultureInfo.InvariantCulture);
File.WriteAllText(args[1],"static const Sample terminated_h[]={\n"+string.Join(",\n",rows.Select(r=>"{"+F(r[0])+",{"+string.Join(",",new[]{r[2],r[3],r[5],r[6]}.Select(F))+"}}"))+"\n};\n");
File.WriteAllText(args[2],JsonSerializer.Serialize(new{points=rows.Length,names=expected,rows},new JsonSerializerOptions{WriteIndented=true}));
Console.WriteLine($"All{rows.Length}points/7columns finite, full17digit table retained");
