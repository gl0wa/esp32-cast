#include <cassert>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include "DeviceAuth.h"

using namespace std::string_literals;
using std::string;
namespace auth = esp32cast::auth;

static string readFile(const char *path) {
  std::ifstream file(path, std::ios::binary);
  assert(file);
  return string(std::istreambuf_iterator<char>(file), {});
}

static const uint8_t *bytes(const string &s) {
  return reinterpret_cast<const uint8_t *>(s.data());
}

// Encode length-delimited fields independently of the library's wire helpers.
static string field(unsigned id, const string &value) {
  string out(1, char((id << 3) | 2));
  size_t n = value.size();
  while (n >= 128) {
    out += char((n & 127) | 128);
    n >>= 7;
  }
  return out + char(n) + value;
}

static const char kNamespace[] = "urn:x-cast:com.google.cast.tp.deviceauth";
static string envelope(const string &payload, const string &src = "receiver-0",
                       const string &dst = "sender-0", const string &ns = kNamespace) {
  return "\x08\x00"s + field(2, src) + field(3, dst) + field(4, ns) + "\x28\x01" + field(7, payload);
}

static string response(const string &sig, const string &cert, const string &nonce) {
  // AuthResponse: signature, client certificate, PKCS1v15, sender nonce, SHA256.
  return field(2, field(1, sig) + field(2, cert) + "\x20\x01" + field(5, nonce) + "\x30\x01");
}

int main() {
  const string nonce = readFile("nonce");
  assert(nonce.size() == 16);
  const string request = field(1, "\x08\x01"s + field(2, nonce) + "\x18\x01");
  const string body = envelope(request, "sender-0", "receiver-0");
  assert(body.size() < 256);
  const string expected = string(3, '\0') + char(body.size()) + body;
  uint8_t buf[256];
  assert(expected.size() <= sizeof buf);
  for (size_t cap = 0; cap < expected.size(); ++cap)
    assert(!auth::challenge(buf, cap, bytes(nonce)));
  assert(auth::challenge(buf, expected.size(), bytes(nonce)) == expected.size());
  assert(!memcmp(buf, expected.data(), expected.size()));

  const string leaf1 = readFile("leaf1.der"), leaf2 = readFile("leaf2.der");
  const string cert1 = readFile("device1.der"), cert2 = readFile("device2.der");
  const string hash1 = readFile("device1.hash"), hash2 = readFile("device2.hash");
  assert(hash1.size() == 32 && hash2.size() == 32 && hash1 != hash2 && leaf1 != leaf2);
  const string sig = readFile("device1.leaf1.sig");
  const string proof = response(sig, cert1, nonce);
  const string good = envelope(proof);
  uint8_t hash[32];
  auto verify = [&](const string &message, const string &leaf, const string &challengeNonce) {
    memset(hash, 0, sizeof hash);
    return auth::verify(bytes(message), message.size(), bytes(leaf), leaf.size(),
                        bytes(challengeNonce), hash);
  };
  assert(verify(good, leaf1, nonce));
  assert(!memcmp(hash, hash1.data(), sizeof hash));
  assert(verify(envelope(response(readFile("device1.leaf2.sig"), cert1, nonce)), leaf2, nonce));
  assert(!memcmp(hash, hash1.data(), sizeof hash));
  assert(verify(envelope(response(readFile("device2.leaf1.sig"), cert2, nonce)), leaf1, nonce));
  assert(!memcmp(hash, hash2.data(), sizeof hash));

  string tampered = sig, fresh = nonce;
  tampered.at(0) ^= 1;
  fresh.back() ^= 1;
  assert(!verify(envelope(response(tampered, cert1, nonce)), leaf1, nonce));
  assert(!verify(envelope(response(sig, cert2, nonce)), leaf1, nonce));
  assert(!verify(good, leaf2, nonce));
  assert(!verify(good, leaf1, fresh));
  assert(!verify(envelope(response(sig, cert1, fresh)), leaf1, nonce));
  assert(!verify(envelope(response(sig, cert1, fresh)), leaf1, fresh));

  // The signed bytes are still valid when the algorithm metadata is altered.
  string wrongHash = proof;
  wrongHash.back() = 0;  // SHA1
  assert(!verify(envelope(wrongHash), leaf1, nonce));
  assert(!verify(envelope(proof + proof), leaf1, nonce));
  assert(!verify(good + field(7, proof), leaf1, nonce));
  assert(!verify(envelope(proof, "receiver-1"), leaf1, nonce));
  assert(!verify(envelope(proof, "receiver-0", "sender-1"), leaf1, nonce));
  assert(!verify(envelope(proof, "receiver-0", "sender-0", "other"), leaf1, nonce));
  assert(!verify(envelope(proof.substr(0, proof.size() - 1)), leaf1, nonce));
  assert(!verify(envelope("\x12\xff\xff\xff\xff\x20"), leaf1, nonce));
  assert(!verify(good + "\x80", leaf1, nonce));
  for (size_t n = 0; n < good.size(); ++n)
    assert(!verify(good.substr(0, n), leaf1, nonce));
}
