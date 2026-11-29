using System;
/// <summary>Search for distinct representable end-of-cycle and next-base candidates.</summary>
public static class PeriodicCornerWitness {
 /// <summary>Return the first finite one-ULP ordering counterexample from a fixed million-case search; throw if absent.</summary>
 public static object Find() {
  var random=new Random(2026112912);
  for(int sample=0;sample<1000000;sample++) {
   double delay=random.NextDouble()*Math.ScaleB(1,random.Next(-20,21));
   double period=(0.25+random.NextDouble())*Math.ScaleB(1,random.Next(-20,21));
   double fall=Math.BitDecrement(period);int n=random.Next(1,16);
   double after=delay+n*period;
   double cycle=Math.Max(0,Math.Floor((after-delay)/period));
   double tail=delay+cycle*period+fall;
   double following=delay+(cycle+1)*period;
   if(double.IsFinite(tail)&&following>after&&tail>following)
    return new {seed=2026112912,sample,delay,period,fall,n,after,cycle,tail,following,delta=tail-following};
  }
  throw new Exception("No witness found in bounded search");
 }
}
