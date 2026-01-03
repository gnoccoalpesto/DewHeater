using System;
using System.Net.Http;
using System.Net.Http.Json;
using System.Text;
using System.Threading.Tasks;

namespace DewController.Driver;

public class AlpacaClient : IDisposable
{
    private readonly HttpClient _http;

    public AlpacaClient(string baseAddress)
    {
        if (string.IsNullOrWhiteSpace(baseAddress)) throw new ArgumentNullException(nameof(baseAddress));
        _http = new HttpClient { BaseAddress = new Uri(baseAddress) };
    }

    // Sends a POST or PUT to /api/v1/dewstrip/{n}/{cmd}
    public async Task<bool> SetStripStateAsync(int stripNumber, bool on, HttpMethod method)
    {
        if (stripNumber < 1 || stripNumber > 3) throw new ArgumentOutOfRangeException(nameof(stripNumber));
        var cmd = on ? "on" : "off";
        var uri = $"/api/v1/dewstrip/{stripNumber}/{cmd}";

        HttpResponseMessage res;
        if (method == HttpMethod.Post)
            res = await _http.PostAsync(uri, null).ConfigureAwait(false);
        else if (method == HttpMethod.Put)
            res = await _http.PutAsync(uri, null).ConfigureAwait(false);
        else
            throw new ArgumentException("Only POST or PUT are supported", nameof(method));

        if (!res.IsSuccessStatusCode) return false;

        // If response is not JSON, avoid throwing JsonException and capture body for diagnostics
        var mediaType = res.Content.Headers.ContentType?.MediaType;
        if (mediaType == null || !mediaType.Contains("application/json", StringComparison.OrdinalIgnoreCase))
        {
            var text = await res.Content.ReadAsStringAsync().ConfigureAwait(false);
            Console.WriteLine($"AlpacaClient: unexpected response media type '{mediaType}'. Body: {Truncate(text, 1000)}");
            return false;
        }

        try
        {
            var obj = await res.Content.ReadFromJsonAsync<JsonResult>().ConfigureAwait(false);
            return obj != null && string.Equals(obj.result, "ok", StringComparison.OrdinalIgnoreCase);
        }
        catch (System.Text.Json.JsonException je)
        {
            // Read raw body for diagnostics and avoid bubbling JSON parse exception
            var raw = await res.Content.ReadAsStringAsync().ConfigureAwait(false);
            Console.WriteLine($"AlpacaClient: failed to parse JSON response: {je.Message}. Body: {Truncate(raw,1000)}");
            return false;
        }
    }

    // Sends a POST or PUT to /api/v1/dewstrip/{n}/{percent} where percent is 0..100
    // If the numeric-in-path endpoint is not accepted by the server, fall back to posting the numeric
    // value in the request body to /api/v1/dewstrip/{n}.
    public async Task<bool> SetStripPowerAsync(int stripNumber, int percent, HttpMethod method)
    {
        if (stripNumber < 1 || stripNumber > 3) throw new ArgumentOutOfRangeException(nameof(stripNumber));
        if (percent < 0 || percent > 100) throw new ArgumentOutOfRangeException(nameof(percent));
        var uri = $"/api/v1/dewstrip/{stripNumber}/{percent}";

        HttpResponseMessage res;
        if (method == HttpMethod.Post)
            res = await _http.PostAsync(uri, null).ConfigureAwait(false);
        else if (method == HttpMethod.Put)
            res = await _http.PutAsync(uri, null).ConfigureAwait(false);
        else
            throw new ArgumentException("Only POST or PUT are supported", nameof(method));

        // If server rejects numeric-in-path (e.g., wildcard routing not present), try posting the percent as
        // a plain-text body to /api/v1/dewstrip/{n} as a fallback.
        if (!res.IsSuccessStatusCode)
        {
            var altUri = $"/api/v1/dewstrip/{stripNumber}";
            using var content = new StringContent(percent.ToString(), Encoding.UTF8, "text/plain");
            try
            {
                if (method == HttpMethod.Post)
                    res = await _http.PostAsync(altUri, content).ConfigureAwait(false);
                else
                    res = await _http.PutAsync(altUri, content).ConfigureAwait(false);
            }
            catch (HttpRequestException)
            {
                return false;
            }
            if (!res.IsSuccessStatusCode) return false;
        }

        var mediaType = res.Content.Headers.ContentType?.MediaType;
        if (mediaType == null || !mediaType.Contains("application/json", StringComparison.OrdinalIgnoreCase))
        {
            var text = await res.Content.ReadAsStringAsync().ConfigureAwait(false);
            Console.WriteLine($"AlpacaClient: unexpected response media type '{mediaType}'. Body: {Truncate(text, 1000)}");
            return false;
        }

        try
        {
            var obj = await res.Content.ReadFromJsonAsync<JsonResult>().ConfigureAwait(false);
            return obj != null && string.Equals(obj.result, "ok", StringComparison.OrdinalIgnoreCase);
        }
        catch (System.Text.Json.JsonException je)
        {
            var raw = await res.Content.ReadAsStringAsync().ConfigureAwait(false);
            Console.WriteLine($"AlpacaClient: failed to parse JSON response: {je.Message}. Body: {Truncate(raw,1000)}");
            return false;
        }
    }

    public void Dispose()
    {
        _http.Dispose();
    }

    private class JsonResult
    {
        public string result { get; set; }
    }

    private static string Truncate(string s, int max)
    {
        if (string.IsNullOrEmpty(s)) return s;
        if (s.Length <= max) return s;
        return s.Substring(0, max) + "...";
    }
}
