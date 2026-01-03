using System.Net;
using System.Net.Http;
using System.Text;
using System.Text.Json;
using System.Threading.Tasks;
using Shouldly;
using Xunit;

namespace DewController.Tests;

public class AlpacaEndpointsTests
{
    [Fact]
    public async Task SetStrip_InvokesEndpointAndReturnsTrueOnOk()
    {
        using var server = new TestHttpServer((req, res) =>
        {
            var path = req.Url?.AbsolutePath ?? req.RawUrl ?? string.Empty;
            if (req.HttpMethod == "PUT" && path.StartsWith("/api/v1/dewstrip/1/on"))
            {
                res.StatusCode = (int)HttpStatusCode.OK;
                var json = JsonSerializer.Serialize(new { result = "ok" });
                var bytes = Encoding.UTF8.GetBytes(json);
                res.ContentType = "application/json";
                res.ContentLength64 = bytes.Length;
                res.OutputStream.Write(bytes, 0, bytes.Length);
            }
            else
            {
                res.StatusCode = (int)HttpStatusCode.NotFound;
            }
        });

        var device = new DewController.Driver.DewControllerDevice(server.BaseAddress, HttpMethod.Put);
        var ok = await device.TurnOnAsync(1);
        ok.ShouldBeTrue();
    }
}

// Minimal test HTTP server wrapper
internal class TestHttpServer : System.IDisposable
{
    private readonly HttpListener _listener;
    public string BaseAddress { get; }

    public TestHttpServer(System.Action<HttpListenerRequest, HttpListenerResponse> handler)
    {
        _listener = new HttpListener();
        BaseAddress = "http://localhost:5006/";

        _listener.Prefixes.Add(BaseAddress);
        _listener.Start();
        _ = Task.Run(async () =>
        {
            while (_listener.IsListening)
            {
                var ctx = await _listener.GetContextAsync();
                try
                {
                    handler(ctx.Request, ctx.Response);
                    ctx.Response.Close();
                }
                catch
                {
                    try { ctx.Response.Close(); } catch { }
                }
            }
        });
    }

    public void Dispose()
    {
        try { _listener.Stop(); } catch { }
        _listener.Close();
    }
}