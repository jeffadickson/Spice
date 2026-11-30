using System.Collections.Immutable;
namespace Simulator.Syntax;

public static partial class InstanceBinder
{
    // Exact references keep their existing precedence. A missing base name may
    // discover numeric-suffix bins only in the nearest declaring lexical scope.
    private static ImmutableArray<NamedDeclaration> NearestBins(DeclarationCatalog catalog,InstanceHeader header)
    {
        if(header.Family!="M"||header.Positional.Length!=5)return [];
        var prefix=header.Positional[^1].Text+".";
        for(int? scope=header.ScopeId;scope!=null;scope=catalog.Scopes[scope.Value].ParentId)
        {
            var bins=catalog.Symbols.Where(m=>m.Kind==DeclarationKind.Model&&m.ScopeId==scope&&m.Name.StartsWith(prefix,StringComparison.OrdinalIgnoreCase)&&
                m.Name.Length>prefix.Length&&m.Name[prefix.Length..].All(char.IsAsciiDigit)).ToImmutableArray();
            if(!bins.IsEmpty)return bins;
        }
        return [];
    }

    /// <summary>Resolves a geometry-dependent MOS reference using its actual immutable
    /// enclosing parameter frame. Exact references retain precedence; overlaps,
    /// incomplete windows and unsupported geometry selectors refuse atomically.</summary>
    /// <remarks>Coordinates are SI metres. This bounded profile follows ngspice47's
    /// one-nanometre endpoint nearness but refuses multiple matching bins instead
    /// of claiming its declaration-order overlap policy. No simulation is performed.</remarks>
    public static BoundInstance ResolveGeometry(DeclarationCatalog catalog,BoundInstance call,ParameterEvaluation environment)
    {
        ArgumentNullException.ThrowIfNull(catalog);ArgumentNullException.ThrowIfNull(call);ArgumentNullException.ThrowIfNull(environment);
        BoundInstance Fail(BindingStatus status,string code)=>new(catalog,call.Header,status,code,null,[]);
        if(!ReferenceEquals(call.Catalog,catalog)||!environment.Success||!ReferenceEquals(environment.Catalog,catalog)||environment.ScopeId!=call.Header.ScopeId||
            !environment.Environments.TryGetValue(call.Header.ScopeId,out var values)||!ReferenceEquals(values,environment.Values)||values.Any(v=>!double.IsFinite(v.Value)))
            return Fail(BindingStatus.Invalid,"invalid_geometry_context");
        if(call.Code!="model_geometry_required")return call;
        var header=call.Header;var dimensions=new Dictionary<string,double>(StringComparer.OrdinalIgnoreCase);
        foreach(var item in header.Parameters.Where(p=>p.Name is {} n&&(n.Equals("l",StringComparison.OrdinalIgnoreCase)||n.Equals("w",StringComparison.OrdinalIgnoreCase))))
        {
            var scalar=ParameterEvaluator.EvaluateValue(catalog,environment,item.Value,header.ScopeId);
            if(scalar.Value is not >0||!dimensions.TryAdd(item.Name!,scalar.Value.Value))return Fail(BindingStatus.Invalid,"invalid_model_geometry");
        }
        // WNFLAG requires a separately qualified width/NF interpretation. Default
        // ngspice mode bins drawn W, independent of the physical finger count.
        if(header.Parameters.Any(p=>string.Equals(p.Name,"wnflag",StringComparison.OrdinalIgnoreCase)))return Fail(BindingStatus.Unsupported,"unsupported_model_geometry_selector");
        if(!dimensions.TryGetValue("l",out var length)||!dimensions.TryGetValue("w",out var width))return Fail(BindingStatus.Invalid,"missing_model_geometry");
        var matches=new List<NamedDeclaration>();
        var bins=NearestBins(catalog,header);
        if(bins.GroupBy(m=>m.Name,StringComparer.OrdinalIgnoreCase).Any(g=>g.Count()>1))return Fail(BindingStatus.Ambiguous,"ambiguous_model_bin");
        foreach(var model in bins)
        {
            if(model.ModelFamily is not ("nmos" or "pmos")||model.HasOpaqueModelTerms)return Fail(BindingStatus.Unsupported,"unsupported_model_bin");
            var bounds=new Dictionary<string,double>(StringComparer.OrdinalIgnoreCase);
            foreach(var item in model.Parameters.Where(p=>p.Name?.ToLowerInvariant() is "lmin" or "lmax" or "wmin" or "wmax"))
            {
                var scalar=ParameterEvaluator.EvaluateValue(catalog,environment,item.Value,model.ScopeId);
                if(scalar.Value is not >=0||!bounds.TryAdd(item.Name!,scalar.Value.Value))return Fail(BindingStatus.Invalid,"invalid_model_bin");
            }
            if(bounds.Count!=4||bounds["lmin"]>=bounds["lmax"]||bounds["wmin"]>=bounds["wmax"])return Fail(BindingStatus.Invalid,"invalid_model_bin");
            if(Contains(length,bounds["lmin"],bounds["lmax"])&&Contains(width,bounds["wmin"],bounds["wmax"]))matches.Add(model);
        }
        if(matches.Count==0)return Fail(BindingStatus.Missing,"model_bin_not_found");
        if(matches.Count!=1)return Fail(BindingStatus.Ambiguous,"ambiguous_model_bin");
        return new(catalog,header,BindingStatus.Bound,"bound_model_bin",matches[0],header.Positional.Take(4).Select((node,index)=>new PortBinding(null,node,index)).ToImmutableArray());
    }
    private static bool Contains(double value,double minimum,double maximum)=>
        Math.Abs(value-minimum)<1e-9||Math.Abs(value-maximum)<1e-9||minimum<value&&value<maximum;
}