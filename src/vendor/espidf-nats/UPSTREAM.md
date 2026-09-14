# espidf-nats

Source: https://github.com/debsahu/espidf-nats

Pinned commit: `73b7118003a5d16b4e2e0e7ccb242bfb3a1bd966` (2026-04-16, client version 1.4.0).

The upstream `include/` tree is bundled here, with its MIT `LICENSE`, to support Arduino library installations without IDF component-manager setup. KinopioHub calls only NATS Core APIs; JetStream, KV and Object Store are not used. This dependency implements the NATS protocol, sockets, TLS and reconnect machinery.

Local changes in the bundled transport/client headers:

- `begin_flush()` / `flush_complete()` expose nonblocking PING receipts based on monotonically counted PONGs plus older outstanding PINGs. The adapter binds receipts to a connection lifetime; SDK loop authentication, subscription readiness, state publication and message drain poll them without synchronous waits. Unsolicited PONGs do not decrement below zero. `max_payload()` exposes the INFO-advertised payload bound.
- `flush()` waits for all outstanding PONG responses, including its own. The upstream comparison against the old outstanding count could return after an older heartbeat PONG before the new flush PING had been processed. Calls are serialized by the adapter and recursive flush from callbacks is rejected.
- Flush includes PING transmission in its deadline, reports an explicit timeout, and yields periodically rather than sleeping after every frame. TCP/TLS readiness includes decrypted bytes buffered by mbedTLS or esp-tls, so a PONG behind another frame in a TLS record is not stranded.
- Oversized MSG/HMSG frames disconnect instead of leaving unread payload bytes to be parsed as control lines.
- Failed transport line reads propagate their error and disconnect; null buffers never enter the parser.
- Plain TCP line reads peek at 128-byte stack chunks, then consume only through the first newline, avoiding a socket call for every header byte without buffering payloads or altering TLS reads.
- KinopioHub always installs the upstream TCP transport (plain, STARTTLS or TLS-first), avoiding the duplicate legacy socket path. Secure-state introspection makes STARTTLS upgrades idempotent and rejects downgrade. Each transport read/write/skip operation has a three-second budget in addition to socket idle timeouts.
- Native socket read/write idle timeouts are one second; resolved-address TCP attempts share a three-second budget after lwIP DNS resolution. Nonblocking setup failure never falls back to blocking connect. TLS uses native mbedTLS handshake steps with a three-second budget; a current socket operation can take up to its idle timeout. TCP_NODELAY avoids delayed small-frame delivery. EAGAIN/EWOULDBLOCK/EINTR are retried with a FreeRTOS yield inside the existing three-second operation budget; they do not immediately disconnect a healthy connection under temporary backpressure.
- A dropped custom transport exposes one disconnected loop before reconnecting, so the adapter revalidates authentication and the Hub restarts synchronization.
- `disconnect()` also closes a legacy TCP socket during an incomplete handshake.
- A STARTTLS configuration rejects a server that does not require TLS, preventing silent plaintext downgrade.

`NatsTransport.cpp` raises the parser argument count from five to six for HMSG with a reply subject. It includes upstream config first, then lowers receive line/payload/header/subscription limits before including the client. Offline transport buffering is disabled; the SDK owns its RAM state. Its TLS-first transport subclass only changes handshake timing using the upstream TLS implementation.

The upstream ArduinoNATS alternative (https://github.com/isobit/arduino-nats, commit `4a0f6b4afec05bf6f60812ebd2a62f816dfed1ca`, 2018-07-23) lacks a flush barrier and the newer bounded parsing/reliability fixes; it was not selected.

The pinned Arduino3.3.9 prebuilt ESP32 SDK has `CONFIG_MBEDTLS_HAVE_TIME_DATE` disabled. KinopioHub supplies a native mbedTLS verification callback which adds expiry/not-yet-valid flags using the already parsed certificate dates and libc UTC clock, without clearing chain or hostname errors. TLS requires the application to set the system clock (otherwise `CLOCK_REQUIRED`); the SDK does not configure SNTP or alter global time.

The adapter defines `NATS_DISABLE_CERTIFICATE_BUNDLE` because its TLS API accepts explicit PEM trust roots only. The TCP transport omits the ESP-IDF bundle include and attachment branch under this local guard and rejects any bundle configuration before TLS allocation. Explicit CA parsing, required chain and hostname verification, and the native date callback are unchanged; ESP-IDF configuration is not altered.
