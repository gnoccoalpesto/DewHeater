using System;
using System.Net;
using System.Threading.Tasks;
using Xunit;
using Xunit.Abstractions;

namespace AlpacaDiscovery.Tests;

public class DiscoveryTests
{
    private readonly ITestOutputHelper _output;

    public DiscoveryTests(ITestOutputHelper output)
    {
        _output = output;
    }

    [SkippableFact]
    public async Task DiscoverAsync_ReturnsDevices()
    {
        var devices = await Discovery.DiscoverAsync(TimeSpan.FromSeconds(5));
        Assert.NotNull(devices);
        Assert.NotEmpty(devices);

        foreach (var d in devices)
            _output.WriteLine($"Discovered: {d.Endpoint.Address}:{d.AlpacaPort}");

        Assert.All(devices, d => Assert.True(d.AlpacaPort > 0));

        var espIp = Environment.GetEnvironmentVariable("ESP_IP");
        if (IPAddress.TryParse(espIp, out var ip))
            Assert.Contains(devices, d => d.Endpoint.Address.Equals(ip));
    }
}
