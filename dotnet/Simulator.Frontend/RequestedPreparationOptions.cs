namespace Simulator.Frontend;

/// <summary>Explicit source convention selected by a caller, never inferred from a filename or option card.</summary>
public enum SourceWaveformDialect
{
 /// <summary>Existing default ngspice waveform defaults and explicit-zero substitutions.</summary>
 NgspiceDefault,
 /// <summary>Xyce 7.10 EXP defaults and delay semantics only; no whole-simulator conformance claim.</summary>
 Xyce710
}

/// <summary>Preparation policy, separate from integration controls and the dialect of an external reference executable.</summary>
/// <param name="SourceWaveformDialect">Source convention. Xyce710 currently admits EXP sources only.</param>
public sealed record RequestedPreparationOptions(SourceWaveformDialect SourceWaveformDialect=SourceWaveformDialect.NgspiceDefault);
