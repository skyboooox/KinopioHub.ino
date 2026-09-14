# KinopioHub.ino

[简体中文](README_CN.md) · [Wiki](https://github.com/skyboooox/KinopioHub/wiki/Arduino)

An ESP32 Arduino client for KinopioHub RAM variables, events and request/reply. Uses ESP32 Wi-Fi/TLS and a bundled NATS client, driven by `hub.loop()`. It discovers or connects to a node without hosting one.

Build from this source checkout. Open `examples/Basic/Basic.ino`, supply your Wi-Fi settings locally, and use the pinned PlatformIO environment.

## Get started

Run from this repository:

```sh
pio run
# Flash only when the intended ESP32 is connected:
pio run -t upload
```

Use `Hub("demo")` to choose a namespace and `hub.var("battery")` for variables. `Hub()` generates an isolated UUID on its first `namespaceName()` or `begin()` call and keeps it for that Hub lifetime. Normally call `begin(config)` after Wi-Fi starts. Sharing requires the same explicit namespace.

Variables live in SDK memory. A running instance retains state while offline; when the last copy exits, its state disappears.

Once connected, use `hub.var("battery").pub(80)` for an event, `sub(callback)` to receive data, or `handle(callback)` to return a JSON response. `req(onReply)` sends JSON null and completes through `hub.loop()`. `get(fallback)` reads owned local JSON, and `watchValue(callback)` observes current values. Long forms are `publish`, `subscribe` and `request`.

See the [Messaging example](examples/Messaging/Messaging.ino) and [message semantics](https://github.com/skyboooox/KinopioHub/blob/main/docs/messaging.md). Requests, subscription readiness and drain require continued loop progress; no events are cached offline.

Installation, API, configuration and test instructions are in the [central manual](https://github.com/skyboooox/KinopioHub/blob/main/docs/arduino.md) and [Wiki](https://github.com/skyboooox/KinopioHub/wiki/Arduino).

The ESP32 basic API uses exact message names and a single response per request. Handlers can call `context.defer()` and complete the returned handle later from `loop()`. `hub.drain()` is the single bounded shutdown operation. Defaults are 32 variables, 64 KiB of state, 16 message subscriptions, four outgoing requests, 1 KiB business payloads, and 16 queued deliveries within 16 KiB globally (two deliveries / 4 KiB per subscription). Public headers, queue groups, wildcard subscriptions, response gathering and other-instance health caches are not provided. Native NATS headers are validated within 1 KiB / 16 fields and application fields are discarded; no-responder status is supported.

The periodic heartbeat contains only this instance's identity, SDK/version, connection and health, plus a current error when present. It does not retain other devices' reports.

Issues and feedback: [GitHub Issues](https://github.com/skyboooox/KinopioHub.ino/issues) · [License](LICENSE)
