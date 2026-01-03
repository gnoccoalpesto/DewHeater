# ALPACA DEVICE DISCOVERY

This project implements the ASCOM Alpaca discovery pattern used to locate Alpaca devices on a local IPv4 network.

## Overview

Discovery is a two-phase process:

- Discovery phase (UDP IPv4): clients broadcast a small discovery packet on the designated discovery port. Devices listening on that port reply by unicast with a JSON object that includes the device's Alpaca HTTP port.
- Selection/management phase (HTTP): the client contacts the device's Alpaca management API (on the returned port) to enumerate `ConfiguredDevices` and then selects the ASCOM device it wants to use.

## Discovery protocol (IPv4)

- DISCOVERY PORT: default `32227` (configurable at the device side). Clients must send to this port.
- DISCOVERY MESSAGE (16 bytes): ASCII string `alpacadiscovery` (15 bytes) + ASCII version byte `1` (one byte). In other words, the exact bytes for version 1 are the ASCII text `alpacadiscovery1`.
  - Bytes 0..14: `alpacadiscovery`
  - Byte 15: `1`
  - Bytes 16..63 reserved (ignored)

- CLIENT: send the 16-byte discovery message as a UDP broadcast to the discovery port. Clients should send repeated broadcasts during a short scan window (e.g. 1–5s) and listen for unicast responses.

- DEVICE / SERVER: when receiving a valid DISCOVERY MESSAGE on the discovery port, devices MUST reply with a unicast UDP packet to the sender. The reply MUST be a JSON object containing the `AlpacaPort` integer, for example:

```json
{"AlpacaPort":12345}
```

Clients use the sender IP address and the returned `AlpacaPort` to call the management API at `http://<ip>:<AlpacaPort>/management/...`.

## Management API (selection phase)

After discovery the client should query the device management API to get the list of ASCOM devices hosted by the Alpaca Device:

- `GET /management/apiversions` ? supported versions (unversioned path)
- `GET /management/v1/configureddevices?ClientID=<>&ClientTransactionID=<>` ? returns a JSON object with `Value` array of device descriptors. Each descriptor must include:
  - `DeviceName` (string)
  - `DeviceType` (string, e.g. `Switch`, `Telescope`, `Focuser`)
  - `DeviceNumber` (uint)
  - `UniqueId` (stable UID string, ?48 bits of randomness)

The client selects the appropriate `UniqueId` / `DeviceNumber` according to its needs and then uses the Alpaca Device API endpoints on the same `AlpacaPort` to perform commands.

Responses for successful management/device API calls with HTTP 200 MUST include these fields (per Alpaca spec):

- `ClientTransactionID` (echoed or 0)
- `ServerTransactionID` (incrementing server id)
- `ErrorNumber` (0 on success, reserved ranges for errors)
- `ErrorMessage` (empty string on success)
- `Value` (when applicable)

HTTP 200 only indicates the request was handled; clients must inspect `ErrorNumber` / `ErrorMessage` for business-logic success.

## Implementation notes (this project)

- The library exposes `Discovery.DiscoverAsync(TimeSpan timeout, int discoveryPort)` which broadcasts the version-1 discovery message and collects unicast JSON replies containing `AlpacaPort`.
- The library parses replies robustly and deduplicates results per IP address.
- On multi-homed hosts the library uses the system default send path for broadcast. If your PC has multiple adapters (Wi?Fi for internet and a hotspot for the device) you should:
  - bind the socket to the hotspot local IP and send to the hotspot's directed broadcast address (e.g. `192.168.137.255`), or
  - enumerate local IPv4 interfaces and send the discovery message on each interface's broadcast address. This is necessary when the default route points to a different network than the one the Alpaca device is attached to.
- To query configured devices use `Discovery.GetConfiguredDevicesAsync(Uri baseUri)` which calls `/management/v1/configureddevices` and returns a dictionary keyed by `UniqueId`.

## Testing

- Tests in `pc/src/AlpacaDiscovery/AlpacaDiscovery.Tests` are integration-style and attempt real network discovery.
- You can point tests at a specific device by setting the environment variable `ESP_IP` to the device IPv4 address.
- For local development where you create a hotspot on the PC, ensure you either:
  - bind/send discovery on the hotspot interface, and allow UDP 32227 through Windows Firewall for that interface, or
  - use the `ESP_IP` override to skip broadcast discovery and directly call the management API.

## Troubleshooting

- If no responses are received:
  - verify the PC sends the discovery packet on the same network segment as the device (check interface/bind address and broadcast address),
  - confirm device UDP listener is bound to `0.0.0.0:32227` and is replying unicast,
  - check firewall rules on both host and device, and ensure the device's reply reaches the client IP/port.

## References

- ASCOM Alpaca Discovery specification (discovery message and JSON response)
- Management API: `/management/v1/configureddevices` and related endpoints