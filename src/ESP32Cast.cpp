#include "ESP32Cast.h"

#include <ArduinoJson.h>
#include <ESPmDNS.h>

#include "WireCast.h"
#include "DeviceAuth.h"
#include <esp_system.h>

namespace esp32cast {
bool beginDiscovery(const char *hostname) { return MDNS.begin(hostname); }

int discover(ReceiverList &list, const std::string &preferred) {
  list.count = 0;
  int n = MDNS.queryService("googlecast", "tcp");
  for (int i = 0; i < n; i++) {
    IPAddress ip = MDNS.IP(i);
    String name = MDNS.txt(i, "fn");
    if (name.isEmpty()) name = MDNS.txt(i, "md");
    if (name.isEmpty()) name = ip.toString();
    list.add(ip, MDNS.port(i), MDNS.txt(i, "ca").toInt(), MDNS.txt(i, "id").c_str(), name.c_str());
  }
  list.select(preferred);
  return n;
}

bool Sender::setApplication(const char *id) {
  if (!id || strlen(id) != 8 || strspn(id, "0123456789abcdefABCDEF") != 8 || busy() || playing())
    return false;
  desired = id;
  desired.toUpperCase();
  confirmSession = "";
  return true;
}

static const char *connection = "urn:x-cast:com.google.cast.tp.connection";
static const char *heartbeat = "urn:x-cast:com.google.cast.tp.heartbeat";
static const char *receiver = "urn:x-cast:com.google.cast.receiver";
static const char *connectJson = R"({"type":"CONNECT","origin":{}})";

void Sender::close(const char *why) {
  tls.stop();
  ready = online = false;
  pending = 0;
  joined = confirmSession = "";
  used = 0;
  need = 4;
  state = why;
  Serial.printf("Cast %s\n", why);
}

bool Sender::authenticate(const uint8_t *digest) {
  auto *peer = tls.getPeerCertificate();
  if (!peer) return false;
  uint8_t nonce[auth::nonceSize], keyHash[32];
  esp_fill_random(nonce, sizeof nonce);
  size_t n = auth::challenge(input, sizeof input, nonce);
  if (!n || tls.write(input, n) != n) return false;
  // Reuse the data buffer and consume exactly one bounded frame before CONNECT.
  size_t have = 0, want = 4;
  uint32_t start = millis();
  while (have < want) {
    if (millis() - start > 4000) return false;
    int count = tls.available();
    if (count < 0 || (!count && !tls.connected())) return false;
    if (!count) { delay(1); continue; }
    int got = tls.read(input + have, std::min(want - have, size_t(count)));
    if (got <= 0) return false;
    have += got;
    if (have == 4 && want == 4) {
      uint32_t length = (uint32_t(input[0]) << 24) | (uint32_t(input[1]) << 16) |
                        (uint32_t(input[2]) << 8) | input[3];
      if (!length || length > sizeof input - 4) return false;
      want += length;
    }
  }
  return auth::verify(input + 4, have - 4, peer->raw.p, peer->raw.len, nonce, keyHash) &&
         deviceVerifier(digest, keyHash);
}

bool Sender::open(IPAddress ip) {
  if (online) close("Reconnecting");
  if (!unverified && !deviceVerifier && pin.length() != 64) {
    close("Pin required");
    return false;
  }
  uint32_t start = millis();
  // Cast uses ephemeral self-signed TLS certificates. Trusted LAN research only.
  // Verify the exact pin or the signed device challenge before CONNECT.
  tls.setInsecure();
  tls.setHandshakeTimeout(5);
  if (!tls.connect(ip, 8009, 4000)) {
    close("TLS failed");
    return false;
  }
  if (!unverified) {
    uint8_t digest[32];
    char hex[65];
    if (!tls.getFingerprintSHA256(digest)) {
      close("No cert");
      return false;
    }
    for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", digest[i]);
    if (deviceVerifier ? !authenticate(digest) : strcasecmp(hex, pin.c_str()) != 0) {
      close("Pin failed");
      return false;
    }
  }
  Serial.printf("TCP+TLS %ums heap=%u\n", millis() - start, ESP.getFreeHeap());
  online = true;
  lastRx = lastPing = millis();
  state = "Get status";
  if (send(connection, connectJson)) request("GET_STATUS");
  if (online && (desired != "CC1AD845")) availability();
  return online;
}

bool Sender::send(const char *ns, const char *json, const char *dst) {
  uint8_t out[1024];
  size_t n = wirecast::frame(out, sizeof(out), dst, ns, json);
  if (!online || !n) return false;
  if (tls.write(out, n) != n) {
    close("Send error");
    return false;
  }
  return true;
}

void Sender::request(const char *type) {
  StaticJsonDocument<512> doc;
  doc["type"] = type;
  doc["requestId"] = ++seq;
  lastQuery = millis();
  if (strcmp(type, "GET_STATUS")) {
    started = lastQuery;
    pending = seq;
    stopping = !strcmp(type, "STOP");
    if (stopping)
      doc["sessionId"] = owned;
    else
      doc["appId"] = desired;
    state = stopping ? "Stopping" : "Launching";
  }
  char json[640];
  if (doc.overflowed() || measureJson(doc) >= sizeof(json)) {
    close("Request size");
    return;
  }
  serializeJson(doc, json);
  Serial.printf("TX %s #%u\n", type, seq);
  send(receiver, json);
}

void Sender::availability() {
  lastAvailability = millis();
  char json[128];
  snprintf(json, sizeof json,
           R"({"type":"GET_APP_AVAILABILITY","requestId":%u,"appId":["CC1AD845","%s"]})", ++seq,
           desired.c_str());
  send(receiver, json);
}

bool Sender::stop() {
  if (!ready || busy() || !playing()) return false;
  request("STOP");
  return online;
}

bool Sender::launch() {
  if (!ready || busy() || playing()) return false;
  if (app.length()) {
    if (!session.length()) {
      state = "TV busy";
      return false;
    }
    if (confirmSession != session || millis() - confirmAt > 6000) {
      confirmSession = session;
      confirmAt = millis();
      state = "Replace?";
      return false;
    }
  }
  confirmSession = "";
  Serial.printf("Cast launch app=%s\n", desired.c_str());
  request("LAUNCH");
  return online;
}

bool Sender::sendMessage(const char *json) {
  if (!json || !online || !ready || !playing() || joined.isEmpty() || channel.isEmpty())
    return false;
  return send(channel.c_str(), json, joined.c_str());
}

void Sender::receive() {
  wirecast::Message m;
  if (!m.parse(input, need) || !(m.dst.is("*") || m.dst.is("sender-0"))) return;
  if (handler && m.ns.is(channel.c_str()) && playing() && m.src.is(joined.c_str())) {
    handler(m.json.p, m.json.n);
    return;
  }
  StaticJsonDocument<512> filter;
  filter["type"] = filter["reason"] = filter["requestId"] = true;
  filter["availability"] = true;
  auto a = filter["status"]["applications"][0];
  a["appId"] = a["sessionId"] = a["transportId"] = true;
  StaticJsonDocument<1536> doc;
  auto err =
      deserializeJson(doc, (char *)m.json.p, m.json.n, DeserializationOption::Filter(filter));
  if (err) {
    Serial.println(err.c_str());
    return;
  }
  const char *type = doc["type"] | "unknown";
  unsigned id = doc["requestId"] | 0U;
  Serial.printf("RX %s #%u\n", type, id);
  if (m.ns.is(connection) && (m.src.is("receiver-0") || m.src.is(joined.c_str())) &&
      !strcmp(type, "CLOSE")) {
    close("Cast closed");
    return;
  }
  if (!m.src.is("receiver-0")) return;
  lastRx = millis();
  if (m.ns.is(heartbeat) && !strcmp(type, "PING")) send(heartbeat, R"({"type":"PONG"})");
  if (!m.ns.is(receiver)) return;
  if (doc["availability"].is<JsonObject>()) {
    const char *custom = doc["availability"][desired.c_str()] | "unknown";
    Serial.printf("Cast availability baseline=%s custom=%s\n",
                  doc["availability"]["CC1AD845"] | "unknown", custom);
    if (!strcmp(custom, "APP_AVAILABLE") && state == "NOT_FOUND") state = "Ready";
    return;
  }
  if (strcmp(type, "RECEIVER_STATUS")) {
    if (pending && id == pending) {
      Serial.printf("Cast error %s %s\n", type, doc["reason"] | "");
      state = doc["reason"] | type;
      pending = 0;
    }
    return;
  }
  if (!doc["status"].is<JsonObject>()) return;
  auto current = doc["status"]["applications"][0];
  app = current["appId"] | "";
  session = current["sessionId"] | "";
  transport = current["transportId"] | "";
  Serial.printf("app=%s session=%s transport=%s\n", app.c_str(), session.c_str(),
                transport.c_str());
  if (!ready) state = "Ready";
  ready = true;
  if (pending && !stopping && id == pending && app == desired && session.length() &&
      transport.length()) {
    owned = session;
    Serial.printf("Launch confirmed %ums\n", millis() - started);
    pending = 0;
  }
  if (owned.length() && !playing()) {
    owned = joined = "";
    state = "Ready";
    if (stopping) pending = 0;
  }
  if (playing() && joined != transport && transport.length()) {
    if (send(connection, connectJson, transport.c_str())) {
      joined = transport;
      state = "Connected";
    }
  }
}

void Sender::poll() {
  if (!online) return;
  for (int i = 0; i < 6 && online; i++) {
    int available = tls.available();
    if (available <= 0) break;
    int n = tls.read(input + used, std::min(need - used, size_t(available)));
    if (n <= 0) break;
    used += n;
    if (used != need) continue;
    used = 0;
    if (need == 4) {
      need = uint32_t(input[0]) << 24 | input[1] << 16 | input[2] << 8 | input[3];
      if (need < 5 || need > sizeof(input)) {
        close("Frame size");
        return;
      }
    } else {
      receive();
      need = 4;
    }
  }
  if (!online) return;
  uint32_t now = millis();
  if (!tls.connected() || now - lastRx > 16000) {
    close("Timeout");
    return;
  }
  if (now - lastPing >= 5000) {
    lastPing = now;
    if (!send(heartbeat, R"({"type":"PING"})")) return;
  }
  if ((desired != "CC1AD845") && !playing() && now - lastAvailability > 60000) availability();
  if (now - lastQuery >= 10000) request("GET_STATUS");
  if (pending && now - started > 25000) {
    pending = 0;
    state = "No confirm";
  }
  if (confirmSession.length() && now - confirmAt > 6000) {
    confirmSession = "";
    state = "Ready";
  }
}

}  // namespace esp32cast
