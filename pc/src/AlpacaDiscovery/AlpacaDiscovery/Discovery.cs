using System;
using System.Buffers;
using System.Collections.Generic;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Json;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace AlpacaDiscovery;

public readonly record struct DiscoveredAlpacaDevice(IPEndPoint Endpoint, int AlpacaPort)
{
    public Uri BaseUri => new UriBuilder(Uri.UriSchemeHttp, Endpoint.Address.ToString(), AlpacaPort).Uri;
}

public readonly record struct ConfiguredDevice(uint DeviceNumber, string DeviceName, string DeviceType, string UniqueId);

public static class Discovery
{
    public const int DefaultDiscoveryPort = 32227;

    private static readonly byte[] DiscoveryMessageV1 = Encoding.ASCII.GetBytes("alpacadiscovery1");

    public static async Task<IReadOnlyList<DiscoveredAlpacaDevice>> DiscoverAsync(
        TimeSpan? timeout = null,
        int discoveryPort = DefaultDiscoveryPort,
        CancellationToken cancellationToken = default)
    {
        var scan = timeout ?? TimeSpan.FromSeconds(2);

        using var udp = new UdpClient(AddressFamily.InterNetwork)
        {
            EnableBroadcast = true
        };

        udp.Client.SetSocketOption(SocketOptionLevel.Socket, SocketOptionName.ReuseAddress, true);
        udp.Client.Bind(new IPEndPoint(IPAddress.Any, 0));

        // NOTE windows hotspot broadcast
        var broadcastEndPoint = new IPEndPoint(IPAddress.Parse("192.168.137.255"), discoveryPort);
        //var broadcastEndPoint = new IPEndPoint(IPAddress.Broadcast, discoveryPort);

        var results = new Dictionary<IPAddress, int>();
        var stopAt = DateTimeOffset.UtcNow + scan;

        // Send a few discovery packets early to improve reliability on Wi-Fi / power-save.
        var sendInterval = TimeSpan.FromMilliseconds(250);
        var nextSendAt = DateTimeOffset.UtcNow;

        while (DateTimeOffset.UtcNow < stopAt)
        {
            var now = DateTimeOffset.UtcNow;
            if (now >= nextSendAt)
            {
                try
                {
                    await udp.SendAsync(DiscoveryMessageV1, broadcastEndPoint, cancellationToken).ConfigureAwait(false);
                }
                catch (OperationCanceledException)
                {
                    break;
                }
                catch
                {
                    // ignore transient send issues
                }

                nextSendAt = now + sendInterval;
            }

            var remaining = stopAt - DateTimeOffset.UtcNow;
            if (remaining <= TimeSpan.Zero) break;

            using var cts = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            cts.CancelAfter(TimeSpan.FromMilliseconds(Math.Min(250, remaining.TotalMilliseconds)));

            UdpReceiveResult received;
            try
            {
                received = await udp.ReceiveAsync(cts.Token).ConfigureAwait(false);
            }
            catch (OperationCanceledException)
            {
                continue;
            }
            catch (SocketException)
            {
                continue;
            }

            if (received.RemoteEndPoint.Address is null) continue;

            if (!TryParseDiscoveryResponse(received.Buffer, out var alpacaPort))
                continue;

            if (alpacaPort <= 0 || alpacaPort > 65535)
                continue;

            results[received.RemoteEndPoint.Address] = alpacaPort;
        }

        return results
            .Select(kv => new DiscoveredAlpacaDevice(new IPEndPoint(kv.Key, discoveryPort), kv.Value))
            .ToList();
    }

    public static async Task<IReadOnlyDictionary<string, ConfiguredDevice>> GetConfiguredDevicesAsync(
        Uri baseUri,
        uint clientId = 1,
        uint clientTransactionId = 1,
        TimeSpan? timeout = null,
        CancellationToken cancellationToken = default)
    {
        using var http = new HttpClient { BaseAddress = baseUri, Timeout = timeout ?? TimeSpan.FromSeconds(3) };

        // Per spec: parameter names are case-insensitive; use canonical casing.
        var url = $"/management/v1/configureddevices?ClientID={clientId}&ClientTransactionID={clientTransactionId}";

        using var resp = await http.GetAsync(url, cancellationToken).ConfigureAwait(false);
        if (!resp.IsSuccessStatusCode)
            return new Dictionary<string, ConfiguredDevice>();

        var mediaType = resp.Content.Headers.ContentType?.MediaType;
        if (mediaType == null || !mediaType.Contains("application/json", StringComparison.OrdinalIgnoreCase))
            return new Dictionary<string, ConfiguredDevice>();

        ConfiguredDevicesResponse? payload;
        try
        {
            payload = await resp.Content.ReadFromJsonAsync<ConfiguredDevicesResponse>(JsonOptions, cancellationToken).ConfigureAwait(false);
        }
        catch (JsonException)
        {
            return new Dictionary<string, ConfiguredDevice>();
        }

        if (payload?.Value == null)
            return new Dictionary<string, ConfiguredDevice>();

        return payload.Value
            .Where(d => !string.IsNullOrWhiteSpace(d.UniqueId))
            .ToDictionary(
                d => d.UniqueId!,
                d => new ConfiguredDevice(d.DeviceNumber, d.DeviceName ?? string.Empty, (d.DeviceType ?? string.Empty).ToLowerInvariant(), d.UniqueId!),
                StringComparer.OrdinalIgnoreCase);
    }

    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web)
    {
        PropertyNameCaseInsensitive = true
    };

    private static bool TryParseDiscoveryResponse(byte[] buffer, out int alpacaPort)
    {
        alpacaPort = default;
        if (buffer is null || buffer.Length == 0) return false;

        // Typical response: {"AlpacaPort":12345}
        // Keep parsing simple and resilient: attempt JSON first; then minimal fallback.
        try
        {
            var doc = JsonDocument.Parse(buffer);
            if (doc.RootElement.ValueKind != JsonValueKind.Object) return false;

            foreach (var prop in doc.RootElement.EnumerateObject())
            {
                if (!string.Equals(prop.Name, "AlpacaPort", StringComparison.OrdinalIgnoreCase))
                    continue;

                if (prop.Value.ValueKind == JsonValueKind.Number && prop.Value.TryGetInt32(out var p))
                {
                    alpacaPort = p;
                    return true;
                }
            }

            return false;
        }
        catch
        {
            return false;
        }
    }

    private sealed class ConfiguredDevicesResponse
    {
        public List<ConfiguredDeviceDto>? Value { get; set; }
        public uint ClientTransactionID { get; set; }
        public uint ServerTransactionID { get; set; }
        public int ErrorNumber { get; set; }
        public string? ErrorMessage { get; set; }
    }

    private sealed class ConfiguredDeviceDto
    {
        public string? DeviceName { get; set; }
        public string? DeviceType { get; set; }
        public uint DeviceNumber { get; set; }
        public string? UniqueId { get; set; }
    }
}
