using System.Buffers.Binary;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Text;
using PureHDF;
using PureHDF.VOL.Native;

namespace Spice.Sdk;

/// <summary>
/// Round-trippable scientific waveform table read back from HDF5 (<c>.h5</c>) or
/// Apache Arrow IPC File (<c>.arrow</c> / Feather v2) binary containers.
/// </summary>
public sealed record ScientificWaveformTable(
    string Format,
    string SchemaVersion,
    string CaseId,
    string AxisName,
    string AxisUnit,
    bool IsComplex,
    double[] Axis,
    IReadOnlyDictionary<string, double[]> Columns,
    IReadOnlyDictionary<string, double[]>? ComplexReal = null,
    IReadOnlyDictionary<string, double[]>? ComplexImag = null,
    IReadOnlyDictionary<string, double[]>? PhaseDeg = null);

/// <summary>
/// Clean-room scientific binary waveform exporters and readers for:
/// <list type="bullet">
///   <item><description><b>HDF5 (<c>.h5</c>)</b> via managed <c>PureHDF</c> (zero native <c>libhdf5</c> dependency; compatible with <c>h5py</c>, <c>h5dump</c>, MATLAB, and Julia).</description></item>
///   <item><description><b>Apache Arrow IPC File Format (<c>.arrow</c> / Feather v2)</b> via a zero-dependency FlatBuffers V5 serializer/deserializer (64-byte aligned IEEE-754 binary64 columns; compatible with <c>pyarrow</c>, Polars, DuckDB, and <c>arrow-rs</c>).</description></item>
/// </list>
/// Closes the <c>PLAN-V2-007</c> M2c Arrow/HDF5 waveform output requirement.
/// </summary>
public static class ScientificWaveformFormats
{
    public const string Hdf5SchemaVersion = "spice-v2.waveform.hdf5.v1";
    public const string ArrowSchemaVersion = "spice-v2.waveform.arrow.v1";

    private static readonly byte[] ArrowMagic = "ARROW1"u8.ToArray();

    // =========================================================================
    // 1. HDF5 (.h5) Export & Read via PureHDF 2.2.0
    // =========================================================================

    /// <summary>
    /// Serializes a <see cref="WaveformDataset"/> to a standard HDF5 binary file in memory.
    /// Layout:
    /// <list type="bullet">
    ///   <item><description>Root attributes: <c>spice_schema</c>, <c>case_id</c>, <c>dataset_id</c>, <c>axis_name</c>, <c>axis_unit</c>, <c>is_complex</c>.</description></item>
    ///   <item><description><c>/axis</c>: 1-D IEEE-754 float64 independent axis array.</description></item>
    ///   <item><description><c>/signals/&lt;key&gt;</c>: 1-D float64 signal arrays (magnitude for complex AC datasets) with original SPICE signal name in attribute <c>spice_signal</c>.</description></item>
    ///   <item><description>For complex datasets: <c>/complex_real/&lt;key&gt;</c>, <c>/complex_imag/&lt;key&gt;</c>, and <c>/phase_deg/&lt;key&gt;</c>.</description></item>
    /// </list>
    /// </summary>
    public static byte[] WriteHdf5Bytes(WaveformDataset dataset)
    {
        ArgumentNullException.ThrowIfNull(dataset);

        var file = new H5File();
        file.Attributes["spice_schema"] = Hdf5SchemaVersion;
        file.Attributes["case_id"] = dataset.CaseId;
        file.Attributes["dataset_id"] = dataset.DatasetId;
        file.Attributes["axis_name"] = dataset.AxisName;
        file.Attributes["axis_unit"] = dataset.AxisUnit;
        file.Attributes["is_complex"] = dataset.IsComplex ? 1 : 0;

        var axisDs = new H5Dataset(dataset.Axis.Length > 0 ? dataset.Axis : [0.0]);
        axisDs.Attributes["name"] = dataset.AxisName;
        axisDs.Attributes["unit"] = dataset.AxisUnit;
        axisDs.Attributes["length"] = dataset.Axis.Length;
        file["axis"] = axisDs;

        var signalsGroup = new H5Group();
        var usedKeys = new HashSet<string>(StringComparer.Ordinal);
        var keyBySignal = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);

        foreach (var (sigName, values) in dataset.Series.OrderBy(kv => kv.Key, StringComparer.OrdinalIgnoreCase))
        {
            string h5Key = MakeUniqueHdf5Key(sigName, usedKeys);
            keyBySignal[sigName] = h5Key;
            var ds = new H5Dataset(values.Length > 0 ? values : [0.0]);
            ds.Attributes["spice_signal"] = sigName;
            ds.Attributes["length"] = values.Length;
            signalsGroup[h5Key] = ds;
        }
        file["signals"] = signalsGroup;

        if (dataset.IsComplex)
        {
            var reGroup = new H5Group();
            var imGroup = new H5Group();
            var phGroup = new H5Group();

            foreach (var (sigName, h5Key) in keyBySignal)
            {
                if (dataset.ComplexReal.TryGetValue(sigName, out var re))
                {
                    var ds = new H5Dataset(re.Length > 0 ? re : [0.0]);
                    ds.Attributes["spice_signal"] = sigName;
                    reGroup[h5Key] = ds;
                }
                if (dataset.ComplexImag.TryGetValue(sigName, out var im))
                {
                    var ds = new H5Dataset(im.Length > 0 ? im : [0.0]);
                    ds.Attributes["spice_signal"] = sigName;
                    imGroup[h5Key] = ds;
                }
                if (dataset.PhaseDeg.TryGetValue(sigName, out var ph))
                {
                    var ds = new H5Dataset(ph.Length > 0 ? ph : [0.0]);
                    ds.Attributes["spice_signal"] = sigName;
                    phGroup[h5Key] = ds;
                }
            }

            file["complex_real"] = reGroup;
            file["complex_imag"] = imGroup;
            file["phase_deg"] = phGroup;
        }

        using var ms = new MemoryStream();
        file.Write(ms);
        return ms.ToArray();
    }

    /// <summary>Writes a <see cref="WaveformDataset"/> to disk as a standard HDF5 (<c>.h5</c>) file.</summary>
    public static void WriteHdf5File(WaveformDataset dataset, string path)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(path);
        string? dir = Path.GetDirectoryName(Path.GetFullPath(path));
        if (!string.IsNullOrEmpty(dir)) Directory.CreateDirectory(dir);
        File.WriteAllBytes(path, WriteHdf5Bytes(dataset));
    }

    /// <summary>Reads a Spice V2 HDF5 (<c>.h5</c>) binary payload back into a <see cref="ScientificWaveformTable"/>.</summary>
    public static ScientificWaveformTable ReadHdf5Bytes(byte[] bytes)
    {
        ArgumentNullException.ThrowIfNull(bytes);
        if (bytes.Length < 8 ||
            bytes[0] != 0x89 || bytes[1] != (byte)'H' || bytes[2] != (byte)'D' || bytes[3] != (byte)'F')
        {
            throw new InvalidDataException("Invalid HDF5 signature (expected 0x89 'HDF').");
        }

        using var ms = new MemoryStream(bytes, writable: false);
        using var h5 = H5File.Open(ms, leaveOpen: true);

        string schema = ReadStringAttr(h5, "spice_schema", Hdf5SchemaVersion);
        string caseId = ReadStringAttr(h5, "case_id", string.Empty);
        string axisName = ReadStringAttr(h5, "axis_name", "time");
        string axisUnit = ReadStringAttr(h5, "axis_unit", "s");
        bool isComplex = ReadIntAttr(h5, "is_complex", 0) != 0;

        var axisDs = h5.Dataset("axis");
        double[] axis = axisDs.Read<double[]>();
        int declaredAxisLen = ReadIntAttr(axisDs, "length", axis.Length);
        if (declaredAxisLen == 0) axis = [];

        var cols = ReadHdf5SignalGroup(h5, "signals", axis.Length);
        Dictionary<string, double[]>? cRe = h5.LinkExists("complex_real") ? ReadHdf5SignalGroup(h5, "complex_real", axis.Length) : null;
        Dictionary<string, double[]>? cIm = h5.LinkExists("complex_imag") ? ReadHdf5SignalGroup(h5, "complex_imag", axis.Length) : null;
        Dictionary<string, double[]>? ph = h5.LinkExists("phase_deg") ? ReadHdf5SignalGroup(h5, "phase_deg", axis.Length) : null;

        return new ScientificWaveformTable("hdf5", schema, caseId, axisName, axisUnit, isComplex, axis, cols, cRe, cIm, ph);
    }

    /// <summary>Reads a Spice V2 HDF5 (<c>.h5</c>) file from disk.</summary>
    public static ScientificWaveformTable ReadHdf5File(string path) => ReadHdf5Bytes(File.ReadAllBytes(path));

    private static string MakeUniqueHdf5Key(string signalName, HashSet<string> used)
    {
        var sb = new StringBuilder(signalName.Length);
        foreach (char c in signalName)
        {
            sb.Append(c == '/' || c == '\\' ? '_' : c);
        }
        string baseKey = sb.Length > 0 ? sb.ToString() : "sig";
        string key = baseKey;
        int suffix = 2;
        while (!used.Add(key))
        {
            key = $"{baseKey}_{suffix++}";
        }
        return key;
    }

    private static string ReadStringAttr(IH5Object obj, string name, string fallback)
    {
        if (!obj.AttributeExists(name)) return fallback;
        return obj.Attribute(name).Read<string>() ?? fallback;
    }

    private static int ReadIntAttr(IH5Object obj, string name, int fallback)
    {
        if (!obj.AttributeExists(name)) return fallback;
        return obj.Attribute(name).Read<int>();
    }

    private static Dictionary<string, double[]> ReadHdf5SignalGroup(IH5Group root, string groupName, int expectedLen)
    {
        var result = new Dictionary<string, double[]>(StringComparer.OrdinalIgnoreCase);
        if (!root.LinkExists(groupName)) return result;
        var grp = root.Group(groupName);
        foreach (var child in grp.Children())
        {
            if (child is not IH5Dataset ds) continue;
            string sigName = ReadStringAttr(ds, "spice_signal", ds.Name);
            double[] vals = ds.Read<double[]>();
            if (expectedLen == 0) vals = [];
            result[sigName] = vals;
        }
        return result;
    }

    // =========================================================================
    // 2. Apache Arrow IPC File Format (.arrow / Feather v2) Export & Read
    // =========================================================================

    /// <summary>
    /// Serializes a <see cref="WaveformDataset"/> into a spec-compliant Apache Arrow IPC File
    /// (<c>.arrow</c> / Feather v2) with FlatBuffers V5 metadata and 64-byte aligned IEEE-754
    /// <c>float64</c> column buffers.
    /// <para>
    /// Column 0 is always the independent axis (<see cref="WaveformDataset.AxisName"/>).
    /// For real datasets, each signal is stored as one <c>float64</c> column.
    /// For complex AC datasets, each signal stores magnitude (<c>&lt;sig&gt;</c>) plus
    /// <c>&lt;sig&gt;.re</c>, <c>&lt;sig&gt;.im</c>, and <c>&lt;sig&gt;.phase_deg</c>.
    /// </para>
    /// </summary>
    public static byte[] WriteArrowIpcBytes(WaveformDataset dataset)
    {
        ArgumentNullException.ThrowIfNull(dataset);

        int rowCount = dataset.Axis.Length;
        var columns = new List<(string Name, double[] Values)>
        {
            (string.IsNullOrWhiteSpace(dataset.AxisName) ? "axis" : dataset.AxisName, dataset.Axis)
        };

        foreach (var (sigName, values) in dataset.Series.OrderBy(kv => kv.Key, StringComparer.OrdinalIgnoreCase))
        {
            columns.Add((sigName, NormalizeLength(values, rowCount)));
            if (dataset.IsComplex)
            {
                if (dataset.ComplexReal.TryGetValue(sigName, out var re))
                {
                    columns.Add(($"{sigName}.re", NormalizeLength(re, rowCount)));
                }
                if (dataset.ComplexImag.TryGetValue(sigName, out var im))
                {
                    columns.Add(($"{sigName}.im", NormalizeLength(im, rowCount)));
                }
                if (dataset.PhaseDeg.TryGetValue(sigName, out var ph))
                {
                    columns.Add(($"{sigName}.phase_deg", NormalizeLength(ph, rowCount)));
                }
            }
        }

        var metadata = new List<(string Key, string Value)>
        {
            ("spice_schema", ArrowSchemaVersion),
            ("case_id", dataset.CaseId),
            ("dataset_id", dataset.DatasetId),
            ("axis_name", dataset.AxisName),
            ("axis_unit", dataset.AxisUnit),
            ("is_complex", dataset.IsComplex ? "true" : "false")
        };

        string[] colNames = columns.Select(c => c.Name).ToArray();

        using var ms = new MemoryStream();

        // 1. Magic header: "ARROW1\0\0" (8 bytes)
        ms.Write(ArrowMagic);
        ms.WriteByte(0);
        ms.WriteByte(0);

        // 2. Schema Encapsulated Message
        byte[] schemaMsgFb = BuildSchemaMessageFlatBuffer(colNames, metadata);
        WriteEncapsulatedMessage(ms, schemaMsgFb);

        // 3. RecordBatch Encapsulated Message + 64-byte aligned float64 body
        long batchOffset = ms.Position;
        var bufferDescriptors = new List<(long Offset, long Length)>(columns.Count * 2);
        long bodyCursor = 0;
        long rawColBytes = (long)rowCount * sizeof(double);
        long alignedColBytes = AlignUp(rawColBytes, 64);

        for (int i = 0; i < columns.Count; i++)
        {
            // Non-nullable float64 column: 0-length validity bitmap + raw float64 values buffer
            bufferDescriptors.Add((bodyCursor, 0));
            bufferDescriptors.Add((bodyCursor, rawColBytes));
            bodyCursor += alignedColBytes;
        }
        long totalBodyLength = bodyCursor;

        byte[] batchMsgFb = BuildRecordBatchMessageFlatBuffer(rowCount, columns.Count, bufferDescriptors, totalBodyLength);
        int batchMetaLen = WriteEncapsulatedMessage(ms, batchMsgFb);

        byte[] pad64 = new byte[64];
        foreach (var (_, vals) in columns)
        {
            if (vals.Length > 0)
            {
                ReadOnlySpan<byte> rawBytes = MemoryMarshal.AsBytes(vals.AsSpan());
                ms.Write(rawBytes);
            }
            int pad = (int)(alignedColBytes - rawColBytes);
            if (pad > 0) ms.Write(pad64, 0, pad);
        }

        // 4. Footer FlatBuffer + Footer length (int32 LE) + trailing "ARROW1"
        byte[] footerFb = BuildFooterFlatBuffer(
            colNames,
            metadata,
            [(batchOffset, batchMetaLen, totalBodyLength)]);
        ms.Write(footerFb);

        Span<byte> footerLenBuf = stackalloc byte[4];
        BinaryPrimitives.WriteInt32LittleEndian(footerLenBuf, footerFb.Length);
        ms.Write(footerLenBuf);
        ms.Write(ArrowMagic);

        return ms.ToArray();
    }

    /// <summary>Writes a <see cref="WaveformDataset"/> to disk as an Apache Arrow IPC File (<c>.arrow</c>).</summary>
    public static void WriteArrowIpcFile(WaveformDataset dataset, string path)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(path);
        string? dir = Path.GetDirectoryName(Path.GetFullPath(path));
        if (!string.IsNullOrEmpty(dir)) Directory.CreateDirectory(dir);
        File.WriteAllBytes(path, WriteArrowIpcBytes(dataset));
    }

    /// <summary>
    /// Reads an Apache Arrow IPC File (<c>.arrow</c>) written by <see cref="WriteArrowIpcBytes"/>
    /// (or any standard Arrow IPC writer producing non-compressed <c>float64</c> columns) back
    /// into a <see cref="ScientificWaveformTable"/>.
    /// </summary>
    public static ScientificWaveformTable ReadArrowIpcBytes(byte[] bytes)
    {
        ArgumentNullException.ThrowIfNull(bytes);
        if (bytes.Length < 22)
        {
            throw new InvalidDataException("Arrow IPC file is too short.");
        }
        if (!bytes.AsSpan(0, 6).SequenceEqual(ArrowMagic) ||
            !bytes.AsSpan(bytes.Length - 6, 6).SequenceEqual(ArrowMagic))
        {
            throw new InvalidDataException("Invalid Apache Arrow IPC magic header/footer (expected 'ARROW1').");
        }

        int footerLen = BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(bytes.Length - 10, 4));
        int footerStart = bytes.Length - 10 - footerLen;
        if (footerLen <= 0 || footerStart < 8)
        {
            throw new InvalidDataException($"Corrupt Apache Arrow IPC footer length ({footerLen}).");
        }

        var footerSpan = bytes.AsSpan(footerStart, footerLen);
        int footerRoot = ReadFbRootTable(footerSpan);

        // Footer.schema (field 1)
        int schemaTable = ReadFbTableField(footerSpan, footerRoot, 1);
        if (schemaTable < 0) throw new InvalidDataException("Arrow IPC Footer missing Schema table.");

        var (fieldNames, meta) = ParseArrowSchema(footerSpan, schemaTable);
        if (fieldNames.Count == 0) throw new InvalidDataException("Arrow IPC Schema contains zero fields.");

        // Footer.recordBatches (field 3): vector of Block structs (24 bytes each)
        var blocks = ReadFbStructVector(footerSpan, footerRoot, 3, structSize: 24);
        var columnChunks = new List<double[]>[fieldNames.Count];
        for (int c = 0; c < fieldNames.Count; c++) columnChunks[c] = [];

        foreach (int blockPos in blocks)
        {
            long offset = BinaryPrimitives.ReadInt64LittleEndian(footerSpan.Slice(blockPos, 8));
            int metaLen = BinaryPrimitives.ReadInt32LittleEndian(footerSpan.Slice(blockPos + 8, 4));
            long bodyLen = BinaryPrimitives.ReadInt64LittleEndian(footerSpan.Slice(blockPos + 16, 8));

            if (offset < 8 || metaLen < 8 || offset + metaLen + bodyLen > footerStart)
            {
                throw new InvalidDataException("Arrow IPC RecordBatch block points outside file bounds.");
            }

            int msgPos = (int)offset;
            uint cont = BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(msgPos, 4));
            int fbLen;
            int fbStart;
            if (cont == 0xFFFFFFFFu)
            {
                fbLen = BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(msgPos + 4, 4));
                fbStart = msgPos + 8;
            }
            else
            {
                fbLen = (int)cont;
                fbStart = msgPos + 4;
            }

            var msgSpan = bytes.AsSpan(fbStart, fbLen);
            int msgRoot = ReadFbRootTable(msgSpan);
            byte headerType = ReadFbByteField(msgSpan, msgRoot, 1, 0);
            if (headerType != 3) throw new InvalidDataException($"Expected Arrow RecordBatch message (3), got {headerType}.");

            int rbTable = ReadFbTableField(msgSpan, msgRoot, 2);
            long rowCount = ReadFbInt64Field(msgSpan, rbTable, 0, 0);
            var buffers = ReadFbStructVector(msgSpan, rbTable, 2, structSize: 16);
            if (buffers.Count < fieldNames.Count * 2)
            {
                throw new InvalidDataException("Arrow IPC RecordBatch has fewer buffers than float64 fields.");
            }

            long bodyBase = offset + metaLen;
            for (int c = 0; c < fieldNames.Count; c++)
            {
                int valBufStruct = buffers[c * 2 + 1];
                long bufOffset = BinaryPrimitives.ReadInt64LittleEndian(msgSpan.Slice(valBufStruct, 8));
                long bufLen = BinaryPrimitives.ReadInt64LittleEndian(msgSpan.Slice(valBufStruct + 8, 8));

                var arr = new double[rowCount];
                if (rowCount > 0)
                {
                    long expectedBytes = rowCount * sizeof(double);
                    if (bufLen < expectedBytes || bodyBase + bufOffset + expectedBytes > bytes.Length)
                    {
                        throw new InvalidDataException($"Arrow IPC column '{fieldNames[c]}' buffer truncated.");
                    }
                    var srcBytes = bytes.AsSpan((int)(bodyBase + bufOffset), (int)expectedBytes);
                    MemoryMarshal.Cast<byte, double>(srcBytes).CopyTo(arr);
                }
                columnChunks[c].Add(arr);
            }
        }

        double[] Concat(List<double[]> chunks)
        {
            if (chunks.Count == 0) return [];
            if (chunks.Count == 1) return chunks[0];
            int total = chunks.Sum(a => a.Length);
            var merged = new double[total];
            int dst = 0;
            foreach (var ch in chunks)
            {
                ch.CopyTo(merged, dst);
                dst += ch.Length;
            }
            return merged;
        }

        double[] axis = Concat(columnChunks[0]);
        bool isComplex = meta.TryGetValue("is_complex", out var ic) &&
                         string.Equals(ic, "true", StringComparison.OrdinalIgnoreCase);

        var cols = new Dictionary<string, double[]>(StringComparer.OrdinalIgnoreCase);
        var cRe = isComplex ? new Dictionary<string, double[]>(StringComparer.OrdinalIgnoreCase) : null;
        var cIm = isComplex ? new Dictionary<string, double[]>(StringComparer.OrdinalIgnoreCase) : null;
        var ph = isComplex ? new Dictionary<string, double[]>(StringComparer.OrdinalIgnoreCase) : null;

        for (int c = 1; c < fieldNames.Count; c++)
        {
            string name = fieldNames[c];
            double[] vals = Concat(columnChunks[c]);
            if (isComplex && name.EndsWith(".re", StringComparison.Ordinal))
            {
                cRe![name[..^3]] = vals;
            }
            else if (isComplex && name.EndsWith(".im", StringComparison.Ordinal))
            {
                cIm![name[..^3]] = vals;
            }
            else if (isComplex && name.EndsWith(".phase_deg", StringComparison.Ordinal))
            {
                ph![name[..^10]] = vals;
            }
            else
            {
                cols[name] = vals;
            }
        }

        return new ScientificWaveformTable(
            "arrow",
            meta.GetValueOrDefault("spice_schema", ArrowSchemaVersion),
            meta.GetValueOrDefault("case_id", string.Empty),
            meta.GetValueOrDefault("axis_name", fieldNames[0]),
            meta.GetValueOrDefault("axis_unit", string.Empty),
            isComplex,
            axis,
            cols,
            cRe,
            cIm,
            ph);
    }

    /// <summary>Reads an Apache Arrow IPC File (<c>.arrow</c>) from disk.</summary>
    public static ScientificWaveformTable ReadArrowIpcFile(string path) => ReadArrowIpcBytes(File.ReadAllBytes(path));

    private static double[] NormalizeLength(double[] source, int rowCount)
    {
        if (source.Length == rowCount) return source;
        var copy = new double[rowCount];
        Array.Copy(source, copy, Math.Min(source.Length, rowCount));
        return copy;
    }

    private static long AlignUp(long value, long alignment) =>
        value == 0 ? 0 : ((value + alignment - 1) / alignment) * alignment;

    private static int WriteEncapsulatedMessage(Stream stream, byte[] flatBuffer)
    {
        int paddedLen = (int)AlignUp(flatBuffer.Length, 8);
        Span<byte> hdr = stackalloc byte[8];
        BinaryPrimitives.WriteUInt32LittleEndian(hdr[..4], 0xFFFFFFFFu);
        BinaryPrimitives.WriteInt32LittleEndian(hdr[4..8], paddedLen);
        stream.Write(hdr);
        stream.Write(flatBuffer);
        for (int i = flatBuffer.Length; i < paddedLen; i++) stream.WriteByte(0);
        return 8 + paddedLen;
    }

    // -------------------------------------------------------------------------
    // Minimal FlatBuffers V5 Builder for Apache Arrow IPC Schema/RecordBatch/Footer
    // -------------------------------------------------------------------------

    private static byte[] BuildSchemaMessageFlatBuffer(
        IReadOnlyList<string> fieldNames,
        IReadOnlyList<(string Key, string Value)> metadata)
    {
        var fb = new MiniFlatBufferBuilder();
        int schemaOffset = BuildArrowSchemaTable(fb, fieldNames, metadata);

        // Message: version(0)=V5(4), header_type(1)=Schema(1), header(2)=schemaOffset, bodyLength(3)=0
        fb.StartTable(4);
        fb.AddInt16(0, 4);        // MetadataVersion.V5 = 4
        fb.AddByte(1, 1);         // MessageHeader.Schema = 1
        fb.AddOffset(2, schemaOffset);
        fb.AddInt64(3, 0);        // bodyLength = 0
        int msgOffset = fb.EndTable();
        return fb.Finish(msgOffset);
    }

    private static byte[] BuildRecordBatchMessageFlatBuffer(
        int rowCount,
        int columnCount,
        IReadOnlyList<(long Offset, long Length)> buffers,
        long totalBodyLength)
    {
        var fb = new MiniFlatBufferBuilder();

        // RecordBatch.nodes: vector of FieldNode { int64 length, int64 null_count } (16 bytes each)
        fb.StartVector(16, columnCount, 8);
        for (int i = columnCount - 1; i >= 0; i--)
        {
            fb.PutInt64(0);          // null_count
            fb.PutInt64(rowCount);   // length
        }
        int nodesVec = fb.EndVector(columnCount);

        // RecordBatch.buffers: vector of Buffer { int64 offset, int64 length } (16 bytes each)
        fb.StartVector(16, buffers.Count, 8);
        for (int i = buffers.Count - 1; i >= 0; i--)
        {
            fb.PutInt64(buffers[i].Length);
            fb.PutInt64(buffers[i].Offset);
        }
        int buffersVec = fb.EndVector(buffers.Count);

        // RecordBatch: length(0), nodes(1), buffers(2), compression(3=null)
        fb.StartTable(4);
        fb.AddInt64(0, rowCount);
        fb.AddOffset(1, nodesVec);
        fb.AddOffset(2, buffersVec);
        int rbOffset = fb.EndTable();

        // Message: version(0)=V5(4), header_type(1)=RecordBatch(3), header(2)=rbOffset, bodyLength(3)=totalBodyLength
        fb.StartTable(4);
        fb.AddInt16(0, 4);
        fb.AddByte(1, 3);
        fb.AddOffset(2, rbOffset);
        fb.AddInt64(3, totalBodyLength);
        int msgOffset = fb.EndTable();
        return fb.Finish(msgOffset);
    }

    private static byte[] BuildFooterFlatBuffer(
        IReadOnlyList<string> fieldNames,
        IReadOnlyList<(string Key, string Value)> metadata,
        IReadOnlyList<(long Offset, int MetaDataLength, long BodyLength)> recordBatches)
    {
        var fb = new MiniFlatBufferBuilder();

        int schemaOffset = BuildArrowSchemaTable(fb, fieldNames, metadata);

        // dictionaries: empty vector of Block (24 bytes)
        fb.StartVector(24, 0, 8);
        int dictsVec = fb.EndVector(0);

        // recordBatches: vector of Block { int64 offset, int32 metaDataLength, pad(4), int64 bodyLength } (24 bytes)
        fb.StartVector(24, recordBatches.Count, 8);
        for (int i = recordBatches.Count - 1; i >= 0; i--)
        {
            fb.PutInt64(recordBatches[i].BodyLength);
            fb.PutInt32(0); // explicit struct alignment padding
            fb.PutInt32(recordBatches[i].MetaDataLength);
            fb.PutInt64(recordBatches[i].Offset);
        }
        int batchesVec = fb.EndVector(recordBatches.Count);

        // Footer: version(0)=V5(4), schema(1), dictionaries(2), recordBatches(3), custom_metadata(4=null)
        fb.StartTable(5);
        fb.AddInt16(0, 4);
        fb.AddOffset(1, schemaOffset);
        fb.AddOffset(2, dictsVec);
        fb.AddOffset(3, batchesVec);
        int footerOffset = fb.EndTable();
        return fb.Finish(footerOffset);
    }

    private static int BuildArrowSchemaTable(
        MiniFlatBufferBuilder fb,
        IReadOnlyList<string> fieldNames,
        IReadOnlyList<(string Key, string Value)> metadata)
    {
        var fieldOffsets = new int[fieldNames.Count];
        for (int i = 0; i < fieldNames.Count; i++)
        {
            int nameOff = fb.CreateString(fieldNames[i]);

            // FloatingPoint table: precision(0) = DOUBLE(2)
            fb.StartTable(1);
            fb.AddInt16(0, 2);
            int fpTypeOff = fb.EndTable();

            // children: empty vector of Field offsets
            fb.StartVector(4, 0, 4);
            int childrenVec = fb.EndVector(0);

            // Field table: name(0), nullable(1)=false, type_type(2)=FloatingPoint(3), type(3)=fpTypeOff, dictionary(4), children(5)
            fb.StartTable(7);
            fb.AddOffset(0, nameOff);
            fb.AddByte(1, 0);          // nullable = false
            fb.AddByte(2, 3);          // Type.FloatingPoint = 3
            fb.AddOffset(3, fpTypeOff);
            fb.AddOffset(5, childrenVec);
            fieldOffsets[i] = fb.EndTable();
        }
        int fieldsVec = fb.CreateOffsetVector(fieldOffsets);

        var kvOffsets = new int[metadata.Count];
        for (int i = 0; i < metadata.Count; i++)
        {
            int kOff = fb.CreateString(metadata[i].Key);
            int vOff = fb.CreateString(metadata[i].Value);
            fb.StartTable(2);
            fb.AddOffset(0, kOff);
            fb.AddOffset(1, vOff);
            kvOffsets[i] = fb.EndTable();
        }
        int metaVec = fb.CreateOffsetVector(kvOffsets);

        // Schema table: endianness(0)=Little(0), fields(1), custom_metadata(2)
        fb.StartTable(4);
        fb.AddInt16(0, 0);
        fb.AddOffset(1, fieldsVec);
        fb.AddOffset(2, metaVec);
        return fb.EndTable();
    }

    /// <summary>
    /// Minimal backward-growing FlatBuffers serializer producing canonical, spec-compliant
    /// little-endian FlatBuffers matching Google's official FlatBuffers wire format.
    /// </summary>
    private sealed class MiniFlatBufferBuilder
    {
        private byte[] _buf = new byte[1024];
        private int _space = 1024;
        private int _minAlign = 1;
        private int[]? _vtable;
        private int _tableStartOffset;

        private int Offset => _buf.Length - _space;

        private void EnsureCapacity(int extra)
        {
            while (_space < extra)
            {
                int oldLen = _buf.Length;
                int newLen = oldLen * 2;
                var next = new byte[newLen];
                Buffer.BlockCopy(_buf, _space, next, newLen - (oldLen - _space), oldLen - _space);
                _space += oldLen;
                _buf = next;
            }
        }

        private void Prep(int size, int additionalBytes)
        {
            if (size > _minAlign) _minAlign = size;
            int alignSize = (~((_buf.Length - _space) + additionalBytes) + 1) & (size - 1);
            EnsureCapacity(alignSize + size + additionalBytes);
            for (int i = 0; i < alignSize; i++)
            {
                _buf[--_space] = 0;
            }
        }

        public void PutByte(byte x) { Prep(1, 0); _buf[--_space] = x; }
        public void PutInt16(short x) { Prep(2, 0); _space -= 2; BinaryPrimitives.WriteInt16LittleEndian(_buf.AsSpan(_space, 2), x); }
        public void PutUInt16(ushort x) { Prep(2, 0); _space -= 2; BinaryPrimitives.WriteUInt16LittleEndian(_buf.AsSpan(_space, 2), x); }
        public void PutInt32(int x) { Prep(4, 0); _space -= 4; BinaryPrimitives.WriteInt32LittleEndian(_buf.AsSpan(_space, 4), x); }
        public void PutInt64(long x) { Prep(8, 0); _space -= 8; BinaryPrimitives.WriteInt64LittleEndian(_buf.AsSpan(_space, 8), x); }

        public void PutOffset(int targetOffset)
        {
            Prep(4, 0);
            int rel = Offset - targetOffset + 4;
            _space -= 4;
            BinaryPrimitives.WriteInt32LittleEndian(_buf.AsSpan(_space, 4), rel);
        }

        public int CreateString(string s)
        {
            byte[] utf8 = Encoding.UTF8.GetBytes(s);
            PutByte(0);
            StartVector(1, utf8.Length, 1);
            EnsureCapacity(utf8.Length);
            _space -= utf8.Length;
            Buffer.BlockCopy(utf8, 0, _buf, _space, utf8.Length);
            return EndVector(utf8.Length);
        }

        public void StartVector(int elemSize, int numElems, int alignment)
        {
            Prep(4, elemSize * numElems);
            Prep(alignment, elemSize * numElems);
        }

        public int EndVector(int numElems)
        {
            PutInt32(numElems);
            return Offset;
        }

        public int CreateOffsetVector(int[] offsets)
        {
            StartVector(4, offsets.Length, 4);
            for (int i = offsets.Length - 1; i >= 0; i--)
            {
                PutOffset(offsets[i]);
            }
            return EndVector(offsets.Length);
        }

        public void StartTable(int numFields)
        {
            _vtable = new int[numFields];
            _tableStartOffset = Offset;
        }

        public void AddByte(int slot, byte x) { PutByte(x); _vtable![slot] = Offset; }
        public void AddInt16(int slot, short x) { PutInt16(x); _vtable![slot] = Offset; }
        public void AddInt64(int slot, long x) { PutInt64(x); _vtable![slot] = Offset; }
        public void AddOffset(int slot, int off) { PutOffset(off); _vtable![slot] = Offset; }

        public int EndTable()
        {
            PutInt32(0); // placeholder for vtable soffset
            int tableOffset = Offset;

            int vtableLen = _vtable!.Length;
            while (vtableLen > 0 && _vtable[vtableLen - 1] == 0) vtableLen--;

            for (int i = vtableLen - 1; i >= 0; i--)
            {
                ushort fieldOff = _vtable[i] != 0 ? (ushort)(tableOffset - _vtable[i]) : (ushort)0;
                PutUInt16(fieldOff);
            }
            PutUInt16((ushort)(tableOffset - _tableStartOffset)); // table byte size
            PutUInt16((ushort)((vtableLen + 2) * 2));             // vtable byte size

            int vtableOffset = Offset;
            int tablePosInBuf = _buf.Length - tableOffset;
            BinaryPrimitives.WriteInt32LittleEndian(
                _buf.AsSpan(tablePosInBuf, 4),
                vtableOffset - tableOffset);

            _vtable = null;
            return tableOffset;
        }

        public byte[] Finish(int rootTableOffset)
        {
            Prep(_minAlign, 4);
            PutOffset(rootTableOffset);
            var result = new byte[_buf.Length - _space];
            Buffer.BlockCopy(_buf, _space, result, 0, result.Length);
            return result;
        }
    }

    // -------------------------------------------------------------------------
    // Minimal FlatBuffers Reader for Apache Arrow IPC Footer/Schema/RecordBatch
    // -------------------------------------------------------------------------

    private static int ReadFbRootTable(ReadOnlySpan<byte> buf) =>
        BinaryPrimitives.ReadInt32LittleEndian(buf[..4]);

    private static int GetFbFieldPos(ReadOnlySpan<byte> buf, int tablePos, int fieldIndex)
    {
        int vtableRel = BinaryPrimitives.ReadInt32LittleEndian(buf.Slice(tablePos, 4));
        int vtablePos = tablePos - vtableRel;
        ushort vtableSize = BinaryPrimitives.ReadUInt16LittleEndian(buf.Slice(vtablePos, 2));
        int entryOff = 4 + fieldIndex * 2;
        if (entryOff + 2 > vtableSize) return -1;
        ushort fieldOff = BinaryPrimitives.ReadUInt16LittleEndian(buf.Slice(vtablePos + entryOff, 2));
        return fieldOff == 0 ? -1 : tablePos + fieldOff;
    }

    private static byte ReadFbByteField(ReadOnlySpan<byte> buf, int tablePos, int fieldIndex, byte fallback)
    {
        int pos = GetFbFieldPos(buf, tablePos, fieldIndex);
        return pos < 0 ? fallback : buf[pos];
    }

    private static long ReadFbInt64Field(ReadOnlySpan<byte> buf, int tablePos, int fieldIndex, long fallback)
    {
        int pos = GetFbFieldPos(buf, tablePos, fieldIndex);
        return pos < 0 ? fallback : BinaryPrimitives.ReadInt64LittleEndian(buf.Slice(pos, 8));
    }

    private static int ReadFbTableField(ReadOnlySpan<byte> buf, int tablePos, int fieldIndex)
    {
        int pos = GetFbFieldPos(buf, tablePos, fieldIndex);
        if (pos < 0) return -1;
        return pos + BinaryPrimitives.ReadInt32LittleEndian(buf.Slice(pos, 4));
    }

    private static string ReadFbStringField(ReadOnlySpan<byte> buf, int tablePos, int fieldIndex)
    {
        int pos = GetFbFieldPos(buf, tablePos, fieldIndex);
        if (pos < 0) return string.Empty;
        int strPos = pos + BinaryPrimitives.ReadInt32LittleEndian(buf.Slice(pos, 4));
        int len = BinaryPrimitives.ReadInt32LittleEndian(buf.Slice(strPos, 4));
        return Encoding.UTF8.GetString(buf.Slice(strPos + 4, len));
    }

    private static List<int> ReadFbTableVector(ReadOnlySpan<byte> buf, int tablePos, int fieldIndex)
    {
        var list = new List<int>();
        int pos = GetFbFieldPos(buf, tablePos, fieldIndex);
        if (pos < 0) return list;
        int vecPos = pos + BinaryPrimitives.ReadInt32LittleEndian(buf.Slice(pos, 4));
        int count = BinaryPrimitives.ReadInt32LittleEndian(buf.Slice(vecPos, 4));
        int elemBase = vecPos + 4;
        for (int i = 0; i < count; i++)
        {
            int elemRefPos = elemBase + i * 4;
            list.Add(elemRefPos + BinaryPrimitives.ReadInt32LittleEndian(buf.Slice(elemRefPos, 4)));
        }
        return list;
    }

    private static List<int> ReadFbStructVector(ReadOnlySpan<byte> buf, int tablePos, int fieldIndex, int structSize)
    {
        var list = new List<int>();
        int pos = GetFbFieldPos(buf, tablePos, fieldIndex);
        if (pos < 0) return list;
        int vecPos = pos + BinaryPrimitives.ReadInt32LittleEndian(buf.Slice(pos, 4));
        int count = BinaryPrimitives.ReadInt32LittleEndian(buf.Slice(vecPos, 4));
        int elemBase = vecPos + 4;
        for (int i = 0; i < count; i++)
        {
            list.Add(elemBase + i * structSize);
        }
        return list;
    }

    private static (List<string> FieldNames, Dictionary<string, string> Metadata) ParseArrowSchema(
        ReadOnlySpan<byte> buf,
        int schemaTable)
    {
        var fieldNames = new List<string>();
        foreach (int fieldTable in ReadFbTableVector(buf, schemaTable, 1))
        {
            fieldNames.Add(ReadFbStringField(buf, fieldTable, 0));
        }

        var meta = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (int kvTable in ReadFbTableVector(buf, schemaTable, 2))
        {
            string k = ReadFbStringField(buf, kvTable, 0);
            string v = ReadFbStringField(buf, kvTable, 1);
            if (!string.IsNullOrEmpty(k)) meta[k] = v;
        }

        return (fieldNames, meta);
    }
}
