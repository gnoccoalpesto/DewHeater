using System;
using System.Net.Http;
using System.Threading.Tasks;

namespace DewController.Driver;

public class DewControllerDevice : IDisposable
{
    private readonly AlpacaClient _client;
    private readonly HttpMethod _method;

    public DewControllerDevice(string baseAddress, HttpMethod method)
    {
        _client = new AlpacaClient(baseAddress);
        _method = method ?? HttpMethod.Post;
    }

    public Task<bool> SetStripAsync(int stripNumber, bool on) => _client.SetStripStateAsync(stripNumber, on, _method);

    public Task<bool> TurnOnAsync(int stripNumber) => SetStripAsync(stripNumber, true);
    public Task<bool> TurnOffAsync(int stripNumber) => SetStripAsync(stripNumber, false);

    public Task<bool> SetStripPowerAsync(int stripNumber, int percent) => _client.SetStripPowerAsync(stripNumber, percent, _method);

    public void Dispose() => _client.Dispose();
}
