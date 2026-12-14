#!/usr/bin/env bash
# Make this machine's system trust store accept the rig's test CA.
#
# The UDA server fetches the identity provider's discovery document and keys with libcurl and verifies the HTTPS
# certificate against the system store. UDA has no setting that points that fetch at another CA bundle (and libcurl
# does not read SSL_CERT_FILE where its CA path is compiled in), so the rig installs its throwaway CA system-wide.
# Remove it again with:  ./trust-test-ca.sh --remove
#
#   ./trust-test-ca.sh [--remove]      Linux (Debian/Ubuntu or RHEL families); uses sudo unless already root
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CA="${UDA_E2E_CERTDIR:-$HERE/certs}/ca.pem"
as_root() { if [ "$(id -u)" = 0 ]; then "$@"; else sudo "$@"; fi; }

if [ "${1:-}" = "--remove" ]; then
    if [ -d /usr/local/share/ca-certificates ]; then
        as_root rm -f /usr/local/share/ca-certificates/uda-e2e-test-ca.crt && as_root update-ca-certificates --fresh >/dev/null
    else
        as_root rm -f /etc/pki/ca-trust/source/anchors/uda-e2e-test-ca.pem && as_root update-ca-trust
    fi
    exit 0
fi

[ -s "$CA" ] || { echo "no test CA at $CA (run gen-test-certs.sh)" >&2; exit 2; }
if [ -d /usr/local/share/ca-certificates ] || command -v update-ca-certificates >/dev/null 2>&1; then
    as_root mkdir -p /usr/local/share/ca-certificates
    as_root cp "$CA" /usr/local/share/ca-certificates/uda-e2e-test-ca.crt
    as_root update-ca-certificates >/dev/null
elif command -v update-ca-trust >/dev/null 2>&1; then
    as_root cp "$CA" /etc/pki/ca-trust/source/anchors/uda-e2e-test-ca.pem
    as_root update-ca-trust
else
    echo "trust-test-ca.sh: do not know this system's trust store; install $CA by hand" >&2
    exit 2
fi
echo "installed $CA into the system trust store"
