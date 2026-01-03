using System;
using System.Linq;
using System.Net;
using System.Threading.Tasks;
using Xunit;
using Xunit.Abstractions;

namespace AlpacaDiscovery.Tests;

public class ManagementApiTests
{
    private readonly ITestOutputHelper _output;

    public ManagementApiTests(ITestOutputHelper output)
    {
        _output = output;
    }

    [SkippableFact]
    public async Task GetConfiguredDevicesAsync_ReturnsDevicesByUid()
    {
        var devices = await Discovery.DiscoverAsync(TimeSpan.FromSeconds(5));
        Assert.NotNull(devices);
        Assert.NotEmpty(devices);

        foreach (var d in devices)
            _output.WriteLine($"Discovered: {d.Endpoint.Address}:{d.AlpacaPort}");

        var espIp = Environment.GetEnvironmentVariable("ESP_IP");
        var target = devices.First();
        if (IPAddress.TryParse(espIp, out var ip))
            target = devices.FirstOrDefault(d => d.Endpoint.Address.Equals(ip));

        Assert.True(target.AlpacaPort > 0);
        _output.WriteLine($"Using target: {target.Endpoint.Address}:{target.AlpacaPort}");

        var configured = await Discovery.GetConfiguredDevicesAsync(target.BaseUri);
        Assert.NotNull(configured);
        Assert.NotEmpty(configured);

        foreach (var kv in configured)
            _output.WriteLine($"Configured: UID={kv.Key}, Name={kv.Value.DeviceName}, Type={kv.Value.DeviceType}, Number={kv.Value.DeviceNumber}");

        Assert.All(configured, kv =>
        {
            Assert.False(string.IsNullOrWhiteSpace(kv.Key));
            Assert.False(string.IsNullOrWhiteSpace(kv.Value.UniqueId));
            Assert.False(string.IsNullOrWhiteSpace(kv.Value.DeviceType));
        });
    }
}
