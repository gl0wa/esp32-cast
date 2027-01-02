# esp32-cast

A small, experimental Google Cast V2 sender for Arduino-ESP32. Discover displays,
launch a receiver, exchange custom JSON over TLS and stop the session you started.
No phone, desktop launcher or M5Stack libraries required.

[AtomCast](https://github.com/gl0wa/esp32-chromecast-game-experiment) uses this
sender to play a Canvas game on a Google TV Streamer. This is an independent
implementation, unaffiliated with Google.

## Install with PlatformIO

```ini
[env:esp32s3]
platform = espressif32@6.13.0
framework = arduino
board = esp32-s3-devkitc-1
monitor_speed = 115200
lib_deps =
  https://github.com/gl0wa/esp32-cast.git#v0.1.0
```

Start with [the read-only example](examples/Status/main.cpp). Set Wi-Fi locally
and keep credentials out of Git. The ESP32 and receiver need LAN connectivity,
multicast DNS for discovery and access to Google's Cast services.

## Use the sender

Keep the sender and discovery list global. The sender contains a 12 KiB input
buffer. Run all sender operations on one task. After joining Wi-Fi:

```cpp
#include <ESP32Cast.h>

esp32cast::Sender sender;
esp32cast::ReceiverList displays;

void findDisplays() {
  if (!esp32cast::beginDiscovery("my-cast-sender")) return;
  esp32cast::discover(displays);
  // Present displays.entries[0..count) to the user.
}

bool selectDisplay(int index, const char* sha256, const char* appId) {
  if (index < 0 || index >= displays.count) return false;
  sender.setFingerprint(sha256);
  if (!sender.setApplication(appId)) return false;
  return sender.open(IPAddress(displays.entries[index].ip));
}

void loop() {
  sender.poll();
  delay(1);
}
```

- Discovery blocks for about three seconds. It keeps IPv4 displays on port
  8009 with the video-output capability. Pass a saved device ID as the
  second argument to `discover` to restore `displays.selected`.
- `open` starts TLS and requests status. Call `poll()` frequently. Check
  `connected()` and `hasStatus()` before handling a physical launch button.
  Reconnect explicitly after a disconnect. Never retry a launch on a timer.
- `launch()` sends a request. If another session exists it returns false
  and `status()` becomes `Replace?`. Call again within six seconds only on
  explicit user confirmation. Wait for `playing()` to verify ownership.
  `application()`, `sessionId()` and `transportId()` expose receiver status.
  `stop()` targets only a confirmed session started by this sender.
- Default app CC1AD845 is a diagnostic media receiver. For an HTML receiver
  supply its eight-digit hexadecimal [registered app ID](https://developers.google.com/cast/docs/registration).
  No media player controls, casting of arbitrary URLs or screen mirroring are included.

### Custom messages

```cpp
sender.onMessage("urn:x-cast:org.example.controls",
                 [](const uint8_t* json, size_t length) {
                   // Read or copy now. The slice is not NUL terminated.
                   Serial.write(json, length);
                 });
// Once playing() is true and the receiver has registered the same namespace:
sender.sendMessage(R"({"button":1})");
```

One custom namespace per sender. Outbound frames, including protobuf overhead,
must fit 1024 bytes. Use short messages. The inbound subset supports UTF-8
CastMessage envelopes, status, heartbeat and the first running application.

## Security and compatibility

By default TLS connections fail closed without a fingerprint. Supply a
verified leaf certificate SHA-256 digest (64 hex digits, no separators).
Cast leaves rotate frequently. For isolated development only,
`allowUnverifiedPeer()` explicitly opts into encryption without identity
verification. It cannot protect against an active network attacker.
For automatic leaf rotation, use the device verifier below. Do not send secrets.
Serial logs include session metadata. See [security notes](SECURITY.md).

### Verify a remembered device across TLS renewals

On this revision, call `sender.setDeviceVerifier(callback)` before opening TLS.
The callback takes two pointers to 32 bytes, SHA-256 of the current TLS leaf
and SHA-256 of the signing key’s DER SubjectPublicKeyInfo. Compare the latter
to an independently trusted device key. For first enrollment only, require
an independently verified exact TLS leaf digest and persist the signing key
digest before returning true. Never just accept the first reply. The byte
arrays are valid only during the callback. A null callback clears trust.

This opt-in path uses the Cast deviceauth channel before CONNECT. It checks
a fresh 16-byte challenge and an RSA PKCS#1 v1.5 SHA-256 signature over the
challenge and the TLS leaf from the same socket. It requires a matching
nonce, a 2048–4096 bit RSA key and an answer within four seconds. The
existing 12 KiB buffer bounds the complete frame. Missing or invalid proof
closes the connection. There is no fallback to another policy. The most
recent policy setter applies to the next open.

This is direct key pinning. It does not validate Google's manufacturer chain,
certificate dates or revocation lists. Re-enroll a replaced or compromised
device through a trusted channel. Keep pins and device metadata private.

The original sender was exercised on an 8 MiB ESP32-S3 without PSRAM and a
Google TV Streamer. Other targets and Arduino core versions may differ.
The wire format follows [node-castv2](https://github.com/thibauts/node-castv2)
and [PyChromecast](https://github.com/home-assistant-libs/pychromecast).

## Develop

```sh
pio run
# Requires OpenSSL and libmbedtls-dev (Homebrew mbedtls@3 on macOS)
tests/device-auth.sh
for test in wire receivers; do
  c++ -std=c++14 -Wall -Wextra -Werror -Isrc tests/$test.cpp -o /tmp/$test && /tmp/$test
done
```

The example build uses this checkout via a local PlatformIO symlink.
Host tests cover framing, truncated inputs, filtering and joystick selection.
[MIT license](LICENSE).
