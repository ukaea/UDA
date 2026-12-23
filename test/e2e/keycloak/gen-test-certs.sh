#!/usr/bin/env bash
# Generate the rig's test certificates: a throwaway CA and one server certificate that both the UDA server and Keycloak
# present. Idempotent: an existing set is left alone, so the compose file and run_matrix.sh agree on the same files.
#
#   ./gen-test-certs.sh [dir]      default: <this directory>/certs, or $UDA_E2E_CERTDIR
#
# Writes ca.pem, server.pem and server.key. The certificate is valid for DNS:localhost, IP:127.0.0.1 and
# $KEYCLOAK_HOST (default "keycloak", the name a container on the rig's network uses for Keycloak).
# These are test keys, world-readable on purpose (Keycloak runs as another user in its container). Never use them anywhere
# else.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
dir=${1:-${UDA_E2E_CERTDIR:-$HERE/certs}}
extra_host=${KEYCLOAK_HOST:-keycloak}

if [ -s "$dir/ca.pem" ] && [ -s "$dir/server.pem" ] && [ -s "$dir/server.key" ]; then
    echo "$dir"
    exit 0
fi

mkdir -p "$dir"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
openssl req -x509 -newkey rsa:2048 -nodes -keyout ca.key -out ca.pem -days 30 -subj "/CN=uda-e2e-test-ca" 2>/dev/null
printf 'subjectAltName=DNS:localhost,DNS:%s,IP:127.0.0.1\nbasicConstraints=CA:FALSE\n' "$extra_host" > san.cnf
openssl req -newkey rsa:2048 -nodes -keyout server.key -out server.csr -subj "/CN=localhost" 2>/dev/null
openssl x509 -req -in server.csr -CA ca.pem -CAkey ca.key -CAcreateserial -out server.pem -days 30 -extfile san.cnf 2>/dev/null
cp ca.pem server.pem server.key "$dir/"
chmod 644 "$dir/ca.pem" "$dir/server.pem" "$dir/server.key"
echo "$dir"
