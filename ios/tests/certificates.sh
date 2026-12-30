#!/bin/sh
# certificates.sh <folder>: a root, an intermediate and a server's certificate, for fake_psn.py.
set -e
mkdir -p "$1" && cd "$1"
new() { openssl req -newkey rsa:2048 -nodes -subj "/CN=$2" -keyout "$1.key" -out "$1.csr" 2>/dev/null; }
for ca in root between; do printf 'basicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign\nsubjectKeyIdentifier=hash\n' > $ca.ext; done
printf 'basicConstraints=CA:FALSE\nkeyUsage=critical,digitalSignature\nextendedKeyUsage=serverAuth\nsubjectAltName=DNS:localhost\n' > leaf.ext
new root "open-remoteplay test root"; new between "open-remoteplay test intermediate"; new leaf localhost
openssl x509 -req -in root.csr -days 90 -sha256 -extfile root.ext -signkey root.key -out root.pem 2>/dev/null
openssl x509 -req -in between.csr -days 90 -sha256 -extfile between.ext -CA root.pem -CAkey root.key -set_serial 2 -out between.pem 2>/dev/null
openssl x509 -req -in leaf.csr -days 90 -sha256 -extfile leaf.ext -CA between.pem -CAkey between.key -set_serial 3 -out leaf.pem 2>/dev/null
