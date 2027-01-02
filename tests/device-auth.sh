#!/usr/bin/env bash
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"

flags=()
if [[ $(uname -s) == Darwin ]]; then
  prefix=$(brew --prefix mbedtls@3)
  flags+=("-I$prefix/include" "-L$prefix/lib")
fi
"${CXX:-c++}" -std=c++14 -Wall -Wextra -Werror -I"$root/src" "${flags[@]}" \
  "$root/tests/device-auth.cpp" -lmbedtls -lmbedx509 -lmbedcrypto -o device-auth

# Keep the TLS keys independent of both device signing keys.
for name in device1 device2 leaf1 leaf2; do
  openssl genrsa -out "$name.key" 2048
  openssl req -new -x509 -sha256 -days 1 -key "$name.key" -subj "/CN=$name" \
    -outform DER -out "$name.der"
done
printf '\000123456789abcdef' > nonce
for device in device1 device2; do
  openssl pkey -in "$device.key" -pubout -outform DER | openssl dgst -sha256 -binary > "$device.hash"
  for leaf in leaf1 leaf2; do
    cat nonce "$leaf.der" | openssl dgst -sha256 -sign "$device.key" -out "$device.$leaf.sig"
  done
done
./device-auth
