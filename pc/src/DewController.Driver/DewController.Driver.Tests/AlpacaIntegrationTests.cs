using System;
using System.Net.Http;
using System.Threading.Tasks;
using DewController.Driver;
using Shouldly;
using Xunit;
using Xunit.Abstractions;
using Xunit.Sdk;

namespace DewController.Tests;

public class AlpacaIntegrationTests
{
    //const string? LITERAL = "192.168.137.147";
    const string? LITERAL = null;

    private ITestOutputHelper Output { get; }

    public AlpacaIntegrationTests(ITestOutputHelper output)
    {
        Output = output;
    }

    private static bool LooksLikeAddress(string value)
    {
        if (string.IsNullOrWhiteSpace(value)) return false;
        return value.Contains('.', StringComparison.Ordinal) || value.Contains(':', StringComparison.Ordinal) || value.StartsWith("http", StringComparison.OrdinalIgnoreCase);
    }

    private async Task<string?> ResolveBaseAddressAsync(string? literal = null)
    {
        if (!string.IsNullOrWhiteSpace(literal) && LooksLikeAddress(literal))
            return DewController.Driver.AlpacaDiscovery.DecorateAddress(literal);

        var discovered = await DewController.Driver.AlpacaDiscovery.DiscoverFirstDewControllerAsync().ConfigureAwait(false);
        if (discovered != null)
            return DewController.Driver.AlpacaDiscovery.DecorateAddress(discovered.ToString());

        var env = Environment.GetEnvironmentVariable("ESP_IP");
        if (!string.IsNullOrWhiteSpace(env))
            return DewController.Driver.AlpacaDiscovery.DecorateAddress(env);

        return null;
    }

    [SkippableFact]
    public async Task Integration_Discover_DewController_WhenAdvertised()
    {
        var discovered = await DewController.Driver.AlpacaDiscovery.DiscoverFirstDewControllerAsync().ConfigureAwait(false);
        Skip.If(discovered == null, "No Alpaca device discovered via UDP broadcast");

        var baseAddress = DewController.Driver.AlpacaDiscovery.DecorateAddress(discovered!.ToString());
        Output.WriteLine($"Discovered Alpaca device at {baseAddress}");

        using var device = new DewControllerDevice(baseAddress, HttpMethod.Put);
        var ok = await device.TurnOnAsync(1).ConfigureAwait(false);
        ok.ShouldBeTrue();
    }

    [SkippableFact]
    public async Task Integration_TurnOn_UsingRealEsp_WhenAvailable()
    {
        const string? literal = LITERAL;
        var baseAddress = await ResolveBaseAddressAsync(literal).ConfigureAwait(false);
        Skip.If(string.IsNullOrWhiteSpace(baseAddress), "Dew controller not provided via literal, not discovered, and ESP_IP not set");

        Output.WriteLine($"Using dew controller at {baseAddress}");

        using var device = new DewControllerDevice(baseAddress!, HttpMethod.Put);
        var ok = await device.TurnOnAsync(2).ConfigureAwait(false);
        ok.ShouldBeTrue();
    }

    [SkippableFact]
    public async Task Integration_TurnOff_UsingRealEsp_WhenAvailable()
    {
        const string? literal = LITERAL;
        var baseAddress = await ResolveBaseAddressAsync(literal).ConfigureAwait(false);
        Skip.If(string.IsNullOrWhiteSpace(baseAddress), "Dew controller not provided via literal, not discovered, and ESP_IP not set");

        Output.WriteLine($"Using dew controller at {baseAddress}");

        using var device = new DewControllerDevice(baseAddress!, HttpMethod.Put);
        var ok = await device.TurnOffAsync(2).ConfigureAwait(false);
        ok.ShouldBeTrue();
    }

    [SkippableFact]
    public async Task Integration_SendPower_UsingRealEsp_WhenAvailable()
    {
        const string? literal = LITERAL;
        var baseAddress = await ResolveBaseAddressAsync(literal).ConfigureAwait(false);
        Skip.If(string.IsNullOrWhiteSpace(baseAddress), "Dew controller not provided via literal, not discovered, and ESP_IP not set");

        Output.WriteLine($"Using dew controller at {baseAddress}");

        using var device = new DewControllerDevice(baseAddress!, HttpMethod.Put);
        var ok = await device.SetStripPowerAsync(2, 75).ConfigureAwait(false);
        ok.ShouldBeTrue();
    }
}
