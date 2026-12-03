#:property PublishAot=false
#:property JsonSerializerIsReflectionEnabledByDefault=true
using System.Collections;
using System.Reflection;
using System.Runtime.Loader;
using System.Text.Json;
using System.Globalization;
var dll=args[0];var dir=Path.GetDirectoryName(dll)!;
AssemblyLoadContext.Default.Resolving+=(c,n)=>{var p=Path.Combine(dir,n.Name+".dll");return File.Exists(p)?c.LoadFromAssemblyPath(p):null;};
var assembly=AssemblyLoadContext.Default.LoadFromAssemblyPath(Path.GetFullPath(dll));
var raw=assembly.GetType("Simulator.RequestedQualification.AsciiRaw")!.GetMethod("Read")!.Invoke(null,new object[]{File.ReadAllText(args[1])})!;
object Property(object o,string n)=>o.GetType().GetProperty(n)!.GetValue(o)!;
var names=((IEnumerable)Property(raw,"Variables")).Cast<object>().Select(x=>(string)Property(x,"Name")).ToArray();
string[] expected={"time","v(n1)","v(n2)","v(n3)","v(n4)","i(y1_i1)","i(y1_i2)","i(y2_i1)","i(y2_i2)","i(y3_i1)","i(y3_i2)","i(v1)","i(v2)","i(v3)","i(v4)"};
if(!names.SequenceEqual(expected))throw new Exception("Missing or reordered complete native columns");
var rows=((IEnumerable)Property(raw,"Points")).Cast<object>().Select(row=>((IEnumerable)row).Cast<object>().Select(x=>(double)Property(x,"Real")).ToArray()).ToArray();
var max=rows.Max(r=>r.Skip(5).Take(6).Max(Math.Abs));
File.WriteAllText(args[2],JsonSerializer.Serialize(new{reader=dll,names,points=rows.Length,max_native_line_current_A=max,rows},new JsonSerializerOptions{WriteIndented=true}));
string F(double x)=>x.ToString("R",CultureInfo.InvariantCulture);
File.WriteAllText(args[3],"static const SharedSample shared_h[]={\n"+string.Join(",\n",rows.Select(r=>"{"+F(r[0])+",{"+string.Join(",",r.Skip(1).Take(10).Select(F))+"}}"))+"\n};\n");
Console.WriteLine($"Existing AsciiRaw reader: {rows.Length} points, all15 columns, max native line current={max:R}A");
