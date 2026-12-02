using System.Reflection;
using Simulator.RequestedQualification;
using Xunit;

namespace Simulator.Frontend.Tests;

/// <summary>Checks final source provenance against a fresh inventory of a disposable directory.</summary>
public sealed class SourceInventoryCensusTests
{
    [Fact]
    public void Unchanged_bytes_and_canonical_membership_remain_valid()
    {
        using var fixture = new Fixture();
        var enumerateAlias = false;
        IEnumerable<string> Paths() => enumerateAlias
            ? [Path.Combine(fixture.Root, ".", "initial.cs"), "initial.cs"]
            : [fixture.InitialPath];

        var inventory = new Inventory(fixture.Root, Paths);
        enumerateAlias = true;

        var result = inventory.CheckChanges();

        Assert.Empty(result.ChangedPaths);
        Assert.Null(result.Error);
    }

    [Fact]
    public void Byte_change_with_the_same_length_invalidates_provenance()
    {
        using var fixture = new Fixture();
        var inventory = new Inventory(fixture.Root, fixture.EnumerateSources);
        File.WriteAllText(fixture.InitialPath, "b");

        var result = inventory.CheckChanges();

        Assert.Equal([fixture.InitialPath], result.ChangedPaths);
        Assert.Null(result.Error);
    }

    [Fact]
    public void Deleted_source_invalidates_provenance()
    {
        using var fixture = new Fixture();
        var inventory = new Inventory(fixture.Root, fixture.EnumerateSources);
        File.Delete(fixture.InitialPath);

        var result = inventory.CheckChanges();

        Assert.Equal([fixture.InitialPath], result.ChangedPaths);
        Assert.Null(result.Error);
    }

    [Fact]
    public void New_source_invalidates_provenance()
    {
        using var fixture = new Fixture();
        var inventory = new Inventory(fixture.Root, fixture.EnumerateSources);
        var newSource = Path.Combine(fixture.Root, "added.cs");
        File.WriteAllText(newSource, "a");

        var result = inventory.CheckChanges();

        Assert.Equal([newSource], result.ChangedPaths);
        Assert.Null(result.Error);
    }

    [Fact]
    public void Removed_membership_invalidates_provenance_while_file_remains()
    {
        using var fixture = new Fixture();
        var includeInitial = true;
        var inventory = new Inventory(fixture.Root, () => includeInitial ? fixture.EnumerateSources() : []);
        includeInitial = false;

        var result = inventory.CheckChanges();

        Assert.True(File.Exists(fixture.InitialPath));
        Assert.Equal([fixture.InitialPath], result.ChangedPaths);
        Assert.Null(result.Error);
    }

    [Theory]
    [InlineData(typeof(IOException))]
    [InlineData(typeof(UnauthorizedAccessException))]
    [InlineData(typeof(InvalidDataException))]
    public void Incomplete_final_enumeration_reports_the_error_and_preserves_known_changes(Type errorType)
    {
        using var fixture = new Fixture();
        var fixedArtifact = Path.Combine(fixture.Root, "fixed.dll");
        File.WriteAllText(fixedArtifact, "a");
        var fail = false;

        IEnumerable<string> Paths()
        {
            yield return fixture.InitialPath;
            if (fail)
                throw (Exception)Activator.CreateInstance(errorType, "census unavailable")!;
            yield return fixedArtifact;
        }

        var inventory = new Inventory(fixture.Root, Paths);
        fail = true;
        File.WriteAllText(fixture.InitialPath, "b");

        var result = inventory.CheckChanges();

        // A partial census cannot identify a missing member; known hashes can still be checked.
        Assert.Equal([fixture.InitialPath], result.ChangedPaths);
        Assert.Contains(errorType.Name, result.Error);
        Assert.Contains("census unavailable", result.Error);
    }

    // Follow the provenance tests' reflection convention without widening the production API.
    private sealed class Inventory
    {
        private readonly object instance;
        private readonly MethodInfo checkChanges;

        internal Inventory(string root, Func<IEnumerable<string>> paths)
        {
            var type = typeof(RequestedCorpus).GetNestedType("SourceInventory", BindingFlags.NonPublic);
            Assert.NotNull(type);
            instance = Activator.CreateInstance(type, BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic,
                binder: null, args: [root, paths], culture: null)!;
            checkChanges = type.GetMethod("CheckChanges", BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic)!;
        }

        internal (string[] ChangedPaths, string? Error) CheckChanges() =>
            ((string[], string?))checkChanges.Invoke(instance, null)!;
    }

    private sealed class Fixture : IDisposable
    {
        internal string Root { get; } = Path.Combine(Path.GetTempPath(), "source-census-" + Guid.NewGuid().ToString("N"));
        internal string InitialPath => Path.Combine(Root, "initial.cs");

        internal Fixture()
        {
            Assert.True(Directory.Exists(Path.GetDirectoryName(Root)));
            Directory.CreateDirectory(Root);
            File.WriteAllText(InitialPath, "a");
        }

        internal IEnumerable<string> EnumerateSources() => Directory.EnumerateFiles(Root, "*.cs");

        public void Dispose()
        {
            // These fixtures contain only files created directly by the test.
            foreach (var file in Directory.EnumerateFiles(Root))
                File.Delete(file);
            Directory.Delete(Root);
        }
    }
}
