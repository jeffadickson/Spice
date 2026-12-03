using Xunit;
namespace Simulator.Frontend.Tests;
// Environment selection and native loader tests are process-scoped; never race
// a malformed fixture or missing-module witness against another test class.
[CollectionDefinition("GP native module environment",DisableParallelization=true)]
public sealed class GummelPoonNativeCollection;
// Native cases are explicit opt-in on machines without the qualified provider.
public sealed class GpNativeFactAttribute:FactAttribute {public GpNativeFactAttribute(){if(!File.Exists(Environment.GetEnvironmentVariable("SPICE_GP_HOST")))Skip="Set SPICE_GP_HOST to a qualified GP module";}}
public sealed class GpNativeTheoryAttribute:TheoryAttribute {public GpNativeTheoryAttribute(){if(!File.Exists(Environment.GetEnvironmentVariable("SPICE_GP_HOST")))Skip="Set SPICE_GP_HOST to a qualified GP module";}}
public sealed class GpNativePropertyAttribute:FsCheck.Xunit.PropertyAttribute {public GpNativePropertyAttribute(){MaxTest=16;Replay="7151,2026120305";if(!File.Exists(Environment.GetEnvironmentVariable("SPICE_GP_HOST")))Skip="Set SPICE_GP_HOST to a qualified GP module";}}
public sealed class GpNativeCircuitTheoryAttribute:TheoryAttribute {public GpNativeCircuitTheoryAttribute(){if(!File.Exists(Environment.GetEnvironmentVariable("SPICE_GP_HOST"))||!File.Exists(Environment.GetEnvironmentVariable("SPICE_TEST_EXECUTABLE")))Skip="Set qualified SPICE_GP_HOST and SPICE_TEST_EXECUTABLE for GP circuit checks";}}
public sealed class GpOldAbiFactAttribute:FactAttribute {public GpOldAbiFactAttribute(){if(!File.Exists(Environment.GetEnvironmentVariable("SPICE_GP_OLD_ABI_HOST")))Skip="Set SPICE_GP_OLD_ABI_HOST to the retained ABI0x10000 module";}}
