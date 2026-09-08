# KinopioHub.ino

Project version: **3.0.0** (not yet released).

[简体中文](README_CN.md) · [Wiki](https://github.com/skyboooox/KinopioHub/wiki/Arduino)

An ESP32 Arduino client for KinopioHub cloud variables. Uses ESP32 Wi-Fi/TLS and a bundled NATS client, driven by hub.loop(). It discovers or connects to a node without hosting one.

Unpublished v3 rewrite. Open examples/Basic/Basic.ino, supply your Wi-Fi settings locally, and use the pinned PlatformIO environment.

## Get started

Run from this repository:

```sh
pio run
# Flash only when the intended ESP32 is connected:
pio run -t upload
```

Variables live in SDK memory. A running instance retains state while offline; when the last copy exits, its state disappears.

Installation, API, configuration and test instructions are in the [Wiki](https://github.com/skyboooox/KinopioHub/wiki/Arduino).

Issues and feedback：[GitHub Issues](https://github.com/skyboooox/KinopioHub.ino/issues) · [License](LICENSE)
