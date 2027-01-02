#pragma once

#include <mbedtls/md.h>
#include <mbedtls/x509_crt.h>
#include "WireCast.h"

// Cast V2 DeviceAuthMessage. Trust comes from an independently pinned key or
// TLS leaf. The certificate chain in the reply is never used as a trust root.
namespace esp32cast {
namespace auth {
using wirecast::Slice;
constexpr char channel[] = "urn:x-cast:com.google.cast.tp.deviceauth";
constexpr size_t nonceSize = 16;

inline size_t challenge(uint8_t *buf, size_t cap, const uint8_t *nonce) {
  // challenge { signature_algorithm: PKCS1v15, sender_nonce, hash_algorithm: SHA256 }
  if (!buf || !nonce || cap < 4) return 0;
  wirecast::Writer w{buf + 4, cap - 4};
  if (!(w.number(8) && w.number(0) && w.field(18, "sender-0") && w.field(26, "receiver-0") &&
        w.field(34, channel) && w.number(40) && w.number(1) && w.number(58) && w.number(24) &&
        w.number(10) && w.number(22) && w.number(8) && w.number(1) && w.number(18) &&
        w.number(nonceSize)) || w.left < nonceSize + 2) return 0;
  memcpy(w.p, nonce, nonceSize);
  w.p += nonceSize;
  w.left -= nonceSize;
  w.number(24);
  w.number(1);
  size_t n = cap - w.left;
  for (int i = 0; i < 4; ++i) buf[i] = (n - 4) >> (24 - 8 * i);
  return n;
}

// Accept only the expected wire types and one instance of each singular field.
struct Fields {
  const uint8_t *p, *end;
  uint32_t seen = 0;
  explicit Fields(Slice data) : p(data.p), end(data.p + data.n) {}
  bool next(uint32_t &key, uint32_t &value, Slice &bytes, bool intermediates = false) {
    if (!wirecast::number(p, end, key) || key < 8 || key >= 64 ||
        !wirecast::number(p, end, value)) return false;
    uint32_t bit = 1u << (key >> 3);
    if ((seen & bit) && !(intermediates && key == 26)) return false;
    seen |= bit;
    if ((key & 7) == 0) return true;
    if ((key & 7) != 2 || value > size_t(end - p)) return false;
    bytes.p = p; bytes.n = value;
    p += value;
    return true;
  }
};

inline bool response(Slice body, const uint8_t *nonce, Slice &signature, Slice &cert) {
  uint32_t key, v;
  Slice bytes, binary;
  Fields envelope(body);
  while (envelope.p < envelope.end) {
    if (!envelope.next(key, v, bytes)) return false;
    switch (key) {
      case 8: if (v != 0) return false; break;
      case 18: if (!bytes.is("receiver-0")) return false; break;
      case 26: if (!bytes.is("sender-0")) return false; break;
      case 34: if (!bytes.is(channel)) return false; break;
      case 40: if (v != 1) return false; break;
      case 58: binary = bytes; break;
      default: return false;
    }
  }
  if (envelope.seen != 0xbe || !binary.n) return false;
  Fields message(binary);
  if (!message.next(key, v, bytes) || key != 18 || message.p != message.end) return false;
  Fields proof(bytes);
  while (proof.p < proof.end) {
    if (!proof.next(key, v, bytes, true)) return false;
    switch (key) {
      case 10: signature = bytes; break;
      case 18: cert = bytes; break;
      case 26: case 58: break;  // intermediate certificates and revocation data
      case 32: case 48: if (v != 1) return false; break;
      case 42:
        if (bytes.n != nonceSize || memcmp(bytes.p, nonce, nonceSize)) return false;
        break;
      default: return false;
    }
  }
  // Require signature, device certificate, both algorithms and echoed nonce.
  return (proof.seen & 0x76) == 0x76 && signature.n >= 256 && signature.n <= 512 &&
         cert.n && cert.n <= 4096;
}

inline bool verify(const uint8_t *body, size_t length, const uint8_t *leaf, size_t leafLen,
                   const uint8_t *nonce, uint8_t *keyHash) {
  Slice signature, cert;
  Slice packet; packet.p = body; packet.n = length;
  if (!body || !length || length > 12288 || !leaf || !leafLen || !nonce || !keyHash ||
      !response(packet, nonce, signature, cert)) return false;

  // Cast signs the exact TLS certificate from this socket prefixed by our challenge.
  const auto *sha = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  mbedtls_md_context_t md;
  mbedtls_md_init(&md);
  uint8_t digest[32];
  bool ok = sha && !mbedtls_md_setup(&md, sha, 0) && !mbedtls_md_starts(&md) &&
            !mbedtls_md_update(&md, nonce, nonceSize) && !mbedtls_md_update(&md, leaf, leafLen) &&
            !mbedtls_md_finish(&md, digest);
  mbedtls_md_free(&md);
  if (!ok) return false;

  mbedtls_x509_crt signer;
  mbedtls_x509_crt_init(&signer);
  ok = !mbedtls_x509_crt_parse_der(&signer, cert.p, cert.n) && signer.raw.len == cert.n &&
       mbedtls_pk_get_type(&signer.pk) == MBEDTLS_PK_RSA &&
       mbedtls_pk_get_bitlen(&signer.pk) >= 2048 &&
       mbedtls_pk_get_len(&signer.pk) == signature.n &&
       !mbedtls_pk_verify(&signer.pk, MBEDTLS_MD_SHA256, digest, sizeof digest, signature.p, signature.n) &&
       signer.pk_raw.len && !mbedtls_md(sha, signer.pk_raw.p, signer.pk_raw.len, keyHash);
  mbedtls_x509_crt_free(&signer);
  return ok;
}
}  // namespace auth
}  // namespace esp32cast
