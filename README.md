# Dew Heater (ESP32 Alpaca)

Firmware and PC diagnostics for a 3-channel dew heater controller using ESP-IDF 5.5.1 and the Dark Dragons Alpaca stack.

## Layout
- firmware/ — ESP-IDF project (C/C++).
- pc/DewHeater.Diagnostics — .NET 8 console to poke Alpaca endpoints.
- pc/DewHeater.Tests — .NET 8 xUnit tests hitting Alpaca endpoints.
- DewHeater.slnx — Modern solution for diagnostics/tests and firmware references.

## Build firmware
1) In a VS Code ESP-IDF shell:
   - `idf.py set-target esp32s3` (or esp32c3/esp32 as needed)
   - `idf.py menuconfig` (set Wi-Fi later) — optional
   - `idf.py build`
2) Flash and monitor:
   - `idf.py -p <COM> flash monitor`

HTTP server binds on port 80; Alpaca discovery runs on UDP 32227. Add Wi-Fi config in `dew_heater_main.cpp` when ready.

## Run diagnostics
```
dotnet run --project pc/DewHeater.Diagnostics -- http://<device-ip>:80
```
This fetches management description and Switch(0) heater value.

## Run tests
```
dotnet test DewHeater.slnx
```
