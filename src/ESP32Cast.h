#pragma once
#include <WiFiClientSecure.h>

#include "ReceiverList.h"
namespace esp32cast {
bool beginDiscovery(const char *hostname);
int discover(ReceiverList &list, const std::string &preferred = "");

class Sender {
 public:
  bool open(IPAddress host);
  void close(const char *reason);
  void poll();
  Sender() = default;
  Sender(const Sender &) = delete;
  Sender &operator=(const Sender &) = delete;
  using Handler = void (*)(const uint8_t *json, size_t length);
  // Called only after proving possession of the signing key on this TLS connection.
  using DeviceVerifier = bool (*)(const uint8_t *leafHash, const uint8_t *keyHash);
  void setDeviceVerifier(DeviceVerifier verifier) {
    deviceVerifier = verifier;
    pin = "";
    unverified = false;
  }
  void allowUnverifiedPeer() {
    deviceVerifier = nullptr;
    unverified = true;
    pin = "";
  }
  void setFingerprint(const String &sha256) {
    deviceVerifier = nullptr;
    pin = sha256;
    unverified = false;
  }
  bool setApplication(const char *id);
  void onMessage(const String &ns, Handler callback) {
    channel = ns;
    handler = callback;
  }
  bool sendMessage(const char *json);
  bool launch();
  bool stop();
  bool busy() const { return pending != 0; }
  const String &application() const { return app; }
  const String &sessionId() const { return session; }
  const String &transportId() const { return transport; }
  const String &status() const { return state; }
  bool connected() const { return online; }
  bool hasStatus() const { return ready; }
  bool playing() const { return owned.length() && owned == session && app == desired; }

 private:
  String pin, channel, desired = "CC1AD845";
  DeviceVerifier deviceVerifier = nullptr;
  bool authenticate(const uint8_t *digest);
  Handler handler = nullptr;
  bool unverified = false;
  bool online = false, ready = false;
  String app, session, transport, state = "Offline";
  WiFiClientSecure tls;
  uint8_t input[12288];
  size_t used = 0, need = 4;
  uint32_t lastRx = 0, lastPing = 0, lastQuery = 0, started = 0, confirmAt = 0;
  unsigned seq = 0, pending = 0;
  uint32_t lastAvailability = 0;
  String owned, joined, confirmSession;
  bool stopping = false;
  bool send(const char *ns, const char *json, const char *dst = "receiver-0");
  void request(const char *type);
  void availability();
  void receive();
};

}  // namespace esp32cast
