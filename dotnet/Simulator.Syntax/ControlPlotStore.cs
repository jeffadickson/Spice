using System.Numerics;

namespace Simulator.Syntax;

// One execution owns this store. Snapshots never borrow caller arrays and a
// failed identity/budget check publishes neither a new identity nor a partial map.
internal sealed class ControlPlotStore
{
    internal sealed record Binding(Dictionary<string,Complex[]> Values,IReadOnlyDictionary<string,Complex[]> Inputs);
    private Dictionary<string,Binding> snapshots=new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string,int> counters=new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string,Complex[]> exports;
    private readonly int vectorCountLimit;
    private readonly int vectorLengthLimit;
    internal string CurrentId { get; private set; }="const";

    internal ControlPlotStore(Dictionary<string,Complex[]> values,IReadOnlyDictionary<string,Complex[]> inputs,
        IReadOnlyDictionary<string,double>? constants,int vectorCountLimit,int vectorLengthLimit)
    {
        this.vectorCountLimit=vectorCountLimit;this.vectorLengthLimit=vectorLengthLimit;
        exports=constants?.ToDictionary(p=>p.Key,p=>new[]{new Complex(p.Value,0)},StringComparer.OrdinalIgnoreCase)
            ?? new(StringComparer.OrdinalIgnoreCase);
        snapshots.Add(CurrentId,Copy(values,inputs));
        Validate(snapshots);
    }

    internal Binding Create(string prefix,Dictionary<string,Complex[]> values,
        IReadOnlyDictionary<string,Complex[]> inputs,IReadOnlyDictionary<string,Complex[]> nextInputs)
    {
        if(!SimpleName(prefix))throw new InvalidDataException("invalid_control_plot_selection");
        var number=counters.GetValueOrDefault(prefix)+1;
        var name=prefix.ToLowerInvariant()+number.ToString(System.Globalization.CultureInfo.InvariantCulture);
        var nextValues=CopyValues(exports);
        foreach(var (key,vector) in nextInputs)
            if(!nextValues.TryAdd(key,vector.ToArray()))throw new InvalidDataException("duplicate_control_input");
        var created=Copy(nextValues,nextInputs);
        var candidate=Captured(values,inputs);
        if(!candidate.TryAdd(name,created))throw new InvalidDataException("duplicate_control_plot");
        Validate(candidate);
        snapshots=candidate;counters[prefix]=number;CurrentId=name;
        return Copy(created.Values,created.Inputs);
    }

    internal Binding Select(string name,Dictionary<string,Complex[]> values,IReadOnlyDictionary<string,Complex[]> inputs)
    {
        if(!SimpleName(name))throw new InvalidDataException("invalid_control_plot_selection");
        if(!snapshots.ContainsKey(name))throw new InvalidDataException("unknown_control_plot:"+name);
        var candidate=Captured(values,inputs);Validate(candidate);
        var selected=candidate[name];
        snapshots=candidate;CurrentId=name.ToLowerInvariant();
        return Copy(selected.Values,selected.Inputs);
    }

    internal void Capture(Dictionary<string,Complex[]> values,IReadOnlyDictionary<string,Complex[]> inputs)
    {
        var candidate=Captured(values,inputs);Validate(candidate);snapshots=candidate;
    }

    internal bool TryQualified(string name,Dictionary<string,Complex[]> live,out Complex[] value)
    {
        value=[];var dot=name.IndexOf('.');
        if(dot<=0||dot==name.Length-1)return false;
        var plot=name[..dot];var key=name[(dot+1)..];
        if(plot.Equals(CurrentId,StringComparison.OrdinalIgnoreCase))return live.TryGetValue(key,out value!);
        return snapshots.TryGetValue(plot,out var stored)&&stored.Values.TryGetValue(key,out value!);
    }

    internal bool TryConstant(string name,out Complex[] value)=>snapshots["const"].Values.TryGetValue(name,out value!);

    private Dictionary<string,Binding> Captured(Dictionary<string,Complex[]> values,IReadOnlyDictionary<string,Complex[]> inputs)
    {
        var candidate=new Dictionary<string,Binding>(snapshots,StringComparer.OrdinalIgnoreCase);
        candidate[CurrentId]=Copy(values,inputs);return candidate;
    }
    private static Binding Copy(IReadOnlyDictionary<string,Complex[]> values,IReadOnlyDictionary<string,Complex[]> inputs)
        =>new(CopyValues(values),CopyValues(inputs));
    private static Dictionary<string,Complex[]> CopyValues(IReadOnlyDictionary<string,Complex[]> values)
        =>values.ToDictionary(p=>p.Key,p=>p.Value.ToArray(),StringComparer.OrdinalIgnoreCase);

    private void Validate(Dictionary<string,Binding> plots)
    {
        if(plots.Count>128)throw new InvalidDataException("control_plot_budget");
        long cells=0;
        foreach(var plot in plots.Values)
        {
            if(plot.Values.Count>vectorCountLimit)throw new InvalidDataException("control_plot_budget");
            foreach(var vector in plot.Values.Values)
            {
                if(vector.Length is <1||vector.Length>vectorLengthLimit||
                    vector.Any(v=>!double.IsFinite(v.Real)||!double.IsFinite(v.Imaginary)))
                    throw new InvalidDataException("invalid_control_vector");
                cells+=vector.Length;
                if(cells>1_048_576)throw new InvalidDataException("control_plot_budget");
            }
        }
    }
    private static bool SimpleName(string name)=>name.Length is >0 and <=64&&
        (char.IsAsciiLetter(name[0])||name[0]=='_')&&name.All(c=>char.IsAsciiLetterOrDigit(c)||c=='_');
}
