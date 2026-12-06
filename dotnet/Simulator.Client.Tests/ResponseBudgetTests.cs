using Simulator.Client;
using Xunit;

/// <summary>Response size is an explicit transport policy, independent of numerical bounds.</summary>
public sealed class ResponseBudgetTests
{
    [Theory]
    [InlineData(1)]
    [InlineData(33554432)]
    [InlineData(268435456)]
    public void AcceptsInclusiveConfiguredEndpointsWithoutLaunching(int bytes) =>
        Assert.NotNull(new SimulationClient("not-launched",bytes));
    [Theory]
    [InlineData(0)]
    [InlineData(-1)]
    [InlineData(268435457)]
    public void RejectsInvalidConfiguredBudgetBeforeLaunch(int bytes) =>
        Assert.Throws<ArgumentOutOfRangeException>(() => new SimulationClient("not-launched", bytes));

    [Fact]
    public async Task ConfiguredByteBudgetAcceptsExactUtf8AndRejectsNextByte()
    {
        var bytes=System.Text.Encoding.UTF8.GetBytes("ééé");
        using var exact=new MemoryStream(bytes);
        Assert.Equal("ééé",await SimulationClient.ReadBoundedAsync(exact,default,6));
        using var excess=new MemoryStream([..bytes,32]);
        var error=await Assert.ThrowsAsync<InvalidDataException>(() => SimulationClient.ReadBoundedAsync(excess,default,6));
        Assert.Equal("Native output exceeded 0 MiB (6 bytes).",error.Message);
    }

    [Fact]
    public async Task LargerStdoutAllowancePreservesDefaultAndIndependentDiagnosticBound()
    {
        var executable=Path.Combine(AppContext.BaseDirectory,"fixture",
            "Simulator.TransportFixture"+(OperatingSystem.IsWindows()?".exe":""));
        Assert.True(File.Exists(executable));
        var envelope="""{"schema_version":"1","status":"succeeded","complete":true}""";
        var padded=System.Text.Json.JsonSerializer.Serialize(new{padding_blocks=4097,output=envelope});
        using var deadline=new CancellationTokenSource(TimeSpan.FromSeconds(20));
        Assert.True((await new SimulationClient(executable,64*1024*1024).RunJsonAsync(padded,deadline.Token)).Succeeded);
        var oldLimit=await Assert.ThrowsAsync<InvalidDataException>(() => new SimulationClient(executable).RunJsonAsync(padded,deadline.Token));
        Assert.Contains("32 MiB",oldLimit.Message);
        var diagnostics=System.Text.Json.JsonSerializer.Serialize(new{flood="stderr",blocks=4097,output=envelope});
        var stderrLimit=await Assert.ThrowsAsync<InvalidDataException>(() =>new SimulationClient(executable,64*1024*1024).RunJsonAsync(diagnostics,deadline.Token));
        Assert.Contains("32 MiB",stderrLimit.Message);
    }
}
