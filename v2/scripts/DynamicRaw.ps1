# Shared ASCII transient projection for WaveDiff. Preserve every original knot.
if(!('DynamicRaw' -as [type])){
Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Globalization;
using System.Collections.Generic;
using System.Linq;
public static class DynamicRaw {
    // Read a real transient plot, including either one or many lines per point.
    // Preserve numeric tokens rather than reformatting parsed doubles.
    public static void Project(string path, string dest, string[] names, bool csv) {
        using var input = File.OpenText(path);
        string line;
        do { line = input.ReadLine() ?? throw new InvalidDataException("No transient plot"); }
        while (line.Trim() != "Plotname: Transient Analysis");
        int width = 0, rows = 0;
        bool real = false;
        while ((line = input.ReadLine()) != "Variables:") {
            if (line == null) throw new InvalidDataException("Missing variable table");
            if (line.StartsWith("No. Variables:")) width = int.Parse(line.Split(':')[1]);
            if (line.StartsWith("No. Points:")) rows = int.Parse(line.Split(':')[1]);
            if (line.Trim() == "Flags: real") real = true;
        }
        if (!real || width < 2 || width > 4096 || rows < 2 || rows > 10000000)
            throw new InvalidDataException("Unsupported transient shape");
        var map = new Dictionary<string,int>(StringComparer.OrdinalIgnoreCase);
        for (int i=0;i<width;i++) {
            var parts = input.ReadLine().Split((char[])null,StringSplitOptions.RemoveEmptyEntries);
            if (parts.Length!=3 || int.Parse(parts[0])!=i) throw new InvalidDataException("Variable index");
            map.Add(parts[1],i);
        }
        if (map["time"]!=0 || input.ReadLine()!="Values:") throw new InvalidDataException("Values");
        int[] indices = names.Select(n => map[n]).ToArray();
        using var writer = new StreamWriter(dest,false);
        if (csv) writer.WriteLine("time_s,"+string.Join(",",names));
        else {
            writer.WriteLine($"Title: Projected transient\nDate: Original grid\nPlotname: Transient Analysis\nFlags: real\nNo. Variables: {names.Length+1}\nNo. Points: {rows}\nVariables:\n\t0\ttime\ttime");
            for(int j=0;j<names.Length;j++)
                writer.WriteLine($"\t{j+1}\t{names[j]}\t"+(names[j].StartsWith("i(")?"current":"voltage"));
            writer.WriteLine("Values:");
        }
        var tokens = new List<string>(width+1);
        for(int i=0;i<rows;i++){
            tokens.Clear();
            while(tokens.Count<width+1)
                tokens.AddRange((input.ReadLine()??throw new EndOfStreamException()).Split((char[])null,StringSplitOptions.RemoveEmptyEntries));
            if(tokens.Count!=width+1 || int.Parse(tokens[0])!=i) throw new InvalidDataException("Point index");
            if(!csv) writer.Write(i+"\t");
            writer.Write(tokens[1]);
            foreach(int col in indices) writer.Write((csv?",":"\n\t")+tokens[col+1]);
            writer.WriteLine();
        }
    }
}
'@
}
