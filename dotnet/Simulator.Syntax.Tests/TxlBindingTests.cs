using FsCheck;
using FsCheck.Xunit;
using Xunit;

namespace Simulator.Syntax.Tests;

/// <summary>Model binding is a source contract, never circuit execution admission.</summary>
public sealed class TxlBindingTests
{
    private static ReferenceBindingReport Bind(string body)
    {
        var parsed = DeckParser.Parse("TXL binding\n" + body + "\n.end\n", collectDeclarations: true);
        return InstanceBinder.Bind(parsed.Declarations!);
    }

    [Fact]
    public void Grounded_txl_retains_all_four_source_ports_and_model_reference()
    {
        var result = Bind("Yline in 0 out 0 Wire\n.model wire txl R=12.45 L=8.972n C=.468p G=0 length=16");
        var line = Assert.Single(result.Instances);
        Assert.True(result.Complete);
        Assert.Equal("Y", line.Header.Family);
        Assert.Equal("wire", line.Target!.Name);
        Assert.Equal(new[] { "in", "0", "out", "0" }, line.Ports.Select(p => p.Actual.Text));
        Assert.Equal(new[] { 0, 1, 2, 3 }, line.Ports.Select(p => p.Ordinal));
        Assert.All(line.Ports, p => Assert.Null(p.Formal));
    }

    [Theory]
    [InlineData("Y1 a 0 b 0 absent", BindingStatus.Missing)]
    [InlineData("Y1 a 0 b 0 m\n.model m ltra", BindingStatus.Unsupported)]
    [InlineData("O1 a 0 b 0 m\n.model m txl", BindingStatus.Unsupported)]
    [InlineData("Y1 a 0 b 0 m\n.model m txl\n.model M txl", BindingStatus.Ambiguous)]
    public void Missing_wrong_and_ambiguous_models_do_not_become_bound(string text, BindingStatus status)
    {
        var result = Bind(text);
        Assert.Equal(status, Assert.Single(result.Instances).Status);
        Assert.False(result.Complete);
    }

    [Fact]
    public void Floating_source_ports_are_bound_without_claiming_runtime_support()
    {
        var result = Bind("Y1 a ref1 b ref2 m\n.model m txl");
        Assert.True(result.Complete);
        Assert.Equal(new[] { "a", "ref1", "b", "ref2" }, Assert.Single(result.Instances).Ports.Select(p => p.Actual.Text));
    }

    [Property(MaxTest = 32, Replay = "7141,2026120303")]
    public bool Renaming_preserves_terminal_order(PositiveInt value)
    {
        var id = value.Get % 1000;
        var ports = new[] { $"p{id}", $"n{id}", $"q{id}", $"r{id}" };
        var result = Bind($"Y{id} {string.Join(' ', ports)} m\n.model m TXL");
        return result.Complete && result.Instances.Single().Ports.Select(p => p.Actual.Text).SequenceEqual(ports);
    }
}
