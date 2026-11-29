using System;
using System.Collections.Generic;
/// <summary>Finite witnesses for two frozen Newton damping-predicate mutations; not a solver or formal proof.</summary>
public static class DampingPredicateReview
{
    /// <summary>Checks the bounded attempt/limiter cases and an unreachable counterfactual, returning reproducible records.</summary>
    public static Dictionary<string,object> Check()
    {
        double[] limits={0.0,-0.0,double.Epsilon,Math.ScaleB(1.0,-1022),0.5,0.75,Math.BitDecrement(1.0),1.0};
        var rows=new List<Dictionary<string,object>>();
        for(int attempt=0;attempt<24;attempt++)foreach(var limit in limits)
        {
            var alpha=Math.ScaleB(1.0,-attempt);
            var damped=alpha*limit<1.0;
            var original=damped||attempt>0;
            var changed=damped||attempt<0;
            if(original!=changed)throw new InvalidOperationException("Unexpected bounded predicate difference");
            rows.Add(new(){["attempt"]=attempt,["limit"]=limit,["alpha"]=alpha,["damped"]=damped,["original"]=original,["mutant"]=changed});
        }
        // The source limiter is never above one; this unreachable control
        // demonstrates that the invariant is necessary to the argument.
        bool badDamped=0.5*2.0<1.0;
        bool badOriginal=badDamped||1>0;
        bool badMutant=badDamped||1<0;
        if(badOriginal==badMutant)throw new InvalidOperationException("Counterfactual guard failed");
        return new(){["checked"]=rows.Count,["rows"]=rows,["invalid_limit_counterexample"]=new Dictionary<string,object>{["attempt"]=1,["limit"]=2.0,["original"]=badOriginal,["mutant"]=badMutant},["scope"]="Finite C# predicate checks only; source-invariant argument, not a Rust native replay, formal proof or new kill."};
    }
}

