using System;
using System.IO;
using System.Globalization;

namespace Spice.Qualification;

/// <summary>Compare one real transient plot with bounded memory and no signal substitution.</summary>
public static class TransientGrid
{
    private static string Read(StreamReader reader) =>
        reader.ReadLine() ?? throw new InvalidDataException("truncated trace");

    private static double Number(string text)
    {
        var value = double.Parse(text, NumberStyles.Float, CultureInfo.InvariantCulture);
        return double.IsFinite(value) ? value : throw new InvalidDataException("nonfinite sample");
    }

    private static double[] Row(StreamReader reader, int width)
    {
        var fields = Read(reader).Split(',');
        if (fields.Length != width) throw new InvalidDataException("CSV width");
        return Array.ConvertAll(fields, Number);
    }

    private static int Count(StreamReader reader, string prefix)
    {
        var line = Read(reader);
        if (!line.StartsWith(prefix, StringComparison.Ordinal) ||
            !int.TryParse(line.Substring(prefix.Length), out int value) || value < 2)
            throw new InvalidDataException(prefix);
        return value;
    }

    /// <summary>Interpolate native values at each RAW time, including both endpoints.</summary>
    public static string Compare(string csv, string raw)
    {
        using var native = File.OpenText(csv);
        using var oracle = File.OpenText(raw);
        var names = Read(native).Split(',');
        if (names[0] != "time_s") throw new InvalidDataException("native axis");
        for (int i = 0; i < 3; ++i) Read(oracle);
        if (Read(oracle) != "Plotname: Transient Analysis" || Read(oracle) != "Flags: real")
            throw new InvalidDataException("expected real transient");
        int width = Count(oracle, "No. Variables:");
        int count = Count(oracle, "No. Points:");
        if (width > names.Length || Read(oracle) != "Variables:") throw new InvalidDataException("variables");
        var map = new int[width];
        var used = new bool[names.Length];
        var absolute = new double[width];
        for (int i = 0; i < width; ++i)
        {
            var parts = Read(oracle).Split((char[])null, StringSplitOptions.RemoveEmptyEntries);
            if (parts.Length < 3 || int.Parse(parts[0]) != i) throw new InvalidDataException("index");
            if (i == 0)
            {
                if (parts[1] != "time" || parts[2] != "time") throw new InvalidDataException("RAW axis");
                continue;
            }
            int column = Array.FindIndex(names, s => s.Equals(parts[1], StringComparison.OrdinalIgnoreCase));
            if (column <= 0 || used[column] ||
                Array.FindLastIndex(names, s => s.Equals(parts[1], StringComparison.OrdinalIgnoreCase)) != column)
                throw new InvalidDataException("missing or duplicate " + parts[1]);
            used[column] = true;
            map[i] = column;
            absolute[i] = parts[2] switch {
                "current" => 1e-9, "voltage" => 1e-6,
                _ => throw new InvalidDataException("units")
            };
        }
        if (Read(oracle) != "Values:") throw new InvalidDataException("values");
        var left = Row(native, names.Length);
        var right = Row(native, names.Length);
        long errors = 0;
        double previous = -1;
        for (int i = 0; i < count; ++i)
        {
            var pair = Read(oracle).Split((char[])null, StringSplitOptions.RemoveEmptyEntries);
            if (pair.Length != 2 || int.Parse(pair[0]) != i) throw new InvalidDataException("point index");
            double time = Number(pair[1]);
            double eps = 1e-12 * Math.Max(Math.Abs(time), 1e-30);
            if (time <= previous || (i == 0 && Math.Abs(time - left[0]) > eps))
                throw new InvalidDataException("reference axis");
            previous = time;
            while (true)
            {
                if (right[0] <= left[0]) throw new InvalidDataException("native axis");
                if (time <= right[0] || (i == count - 1 && native.EndOfStream && time <= right[0] + eps)) break;
                left = right;
                right = Row(native, names.Length);
            }
            double u = Math.Clamp((time - left[0]) / (right[0] - left[0]), 0, 1);
            for (int k = 1; k < width; ++k)
            {
                double expected = Number(Read(oracle));
                int col = map[k];
                double actual = left[col] + u * (right[col] - left[col]);
                if (!double.IsFinite(actual) || Math.Abs(actual - expected) > absolute[k] + 1e-4 * Math.Abs(expected))
                    ++errors;
            }
        }
        if (!oracle.EndOfStream || !native.EndOfStream || Math.Abs(previous - right[0]) > 1e-12 * Math.Abs(previous))
            throw new InvalidDataException("trace tail");
        return (errors == 0 ? "agree " : "mismatch ") + errors + "/" + ((long)count * (width - 1));
    }
}
