#!/usr/bin/env bash
# Environment for a UDA server under test, layered the way a deployment layers it:
# the installed udaserver.cfg first, then the overrides this rig needs.
#
# Source it, do not execute it:  source ./server_env.sh /path/to/install
#
# UDA_E2E_MODE selects the authentication posture:
#   none   no OIDC, still server-only TLS (the TLS mode is exported for every mode; there is no plain-TCP mode)
#   oidc   OIDC with a claim policy (the real subject of the tests)
#   multi  OIDC with several identity providers, read from the TOML file named by
#          UDA_E2E_AUTH_CONFIG (becomes UDA_SERVER_AUTH_CONFIG)

UDA_INSTALL=${1:-${UDA_INSTALL:-}}
if [ -z "$UDA_INSTALL" ] || [ ! -x "$UDA_INSTALL/bin/uda_server" ]; then
    echo "server_env.sh: pass the install prefix containing bin/uda_server" >&2
    return 1 2>/dev/null || exit 1
fi

# The installed config sets UDA_ROOT, plugin paths and library paths.
# Two things about the shipped cfg make it hostile to a strict caller, so errexit and
# nounset are both suspended across the source:
#   - it probes for optional tools with `which`, which returns non-zero when absent;
#   - it expands ${LD_LIBRARY_PATH} unguarded, which is fatal under `set -u` on a machine
#     where that variable is not already set.
# Neither is a problem for the init script it was written for; both kill a `set -euo` one.
__saved_opts=$-
set +eu
# shellcheck disable=SC1091
source "$UDA_INSTALL/etc/udaserver.cfg" > /dev/null 2>&1
case "$__saved_opts" in *e*) set -e ;; esac
case "$__saved_opts" in *u*) set -u ;; esac
unset __saved_opts

# TLS. The server presents the rig's test certificate and the cfg never sees a token over plain TCP: there is no
# cleartext override anywhere in this rig. The certificates come from gen-test-certs.sh. The identity provider is
# reached over HTTPS too: UDA_SERVER_OIDC_CA_BUNDLE gives the server the test CA for those fetches, so nothing is
# installed in the system trust store.
UDA_E2E_CERTDIR=${UDA_E2E_CERTDIR:-$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/certs}
if [ ! -s "$UDA_E2E_CERTDIR/server.pem" ]; then
    echo "server_env.sh: no test certificates in $UDA_E2E_CERTDIR (run gen-test-certs.sh)" >&2
    return 1 2>/dev/null || exit 1
fi
export UDA_SERVER_TLS_MODE=server
export UDA_SERVER_TLS_CERT="$UDA_E2E_CERTDIR/server.pem"
export UDA_SERVER_TLS_KEY="$UDA_E2E_CERTDIR/server.key"
export UDA_SERVER_OIDC_CA_BUNDLE="$UDA_E2E_CERTDIR/ca.pem"
if [ -n "${UDA_LANDLOCK_READONLY_PATHS:-}" ]; then
    export UDA_LANDLOCK_READONLY_PATHS="$UDA_E2E_CERTDIR:$UDA_LANDLOCK_READONLY_PATHS"
fi

# Test overrides. These come after the cfg, because the cfg exports its own values.
# TESTPLUGIN::authorise() is a test plugin: the installed default registry does not register it. Point at the test
# registry when it exists (it ships beside udaPlugins.conf), so this works before and after that split.
if [ -f "${UDA_PLUGIN_CONFIG%udaPlugins.conf}udaPlugins.test.conf" ]; then
    export UDA_PLUGIN_CONFIG="${UDA_PLUGIN_CONFIG%udaPlugins.conf}udaPlugins.test.conf"
fi
export UDA_LOG=${UDA_E2E_LOGDIR:-/tmp/uda-e2e-logs}
export UDA_LOG_LEVEL=DEBUG
export UDA_LOG_MODE=a
mkdir -p "$UDA_LOG"

export DYLD_LIBRARY_PATH="$UDA_INSTALL/lib:$UDA_INSTALL/lib/plugins"
export LD_LIBRARY_PATH="$UDA_INSTALL/lib:$UDA_INSTALL/lib/plugins"

# On a Landlock build the cfg confines the server to the prefix it was configured for.
# The rig loads libraries from $UDA_INSTALL, which may be a different prefix (CI installs a
# second copy), so it must be readable too. Without this every plugin fails to load
# and each request still answers OK, with no data.
if [ -n "${UDA_LANDLOCK_READONLY_PATHS:-}" ]; then
    export UDA_LANDLOCK_READONLY_PATHS="$UDA_INSTALL/lib:$UDA_LANDLOCK_READONLY_PATHS"
fi

case "${UDA_E2E_MODE:-oidc}" in
  none)
    unset UDA_SERVER_AUTHENTICATION
    ;;
  oidc)
    export UDA_SERVER_AUTHENTICATION=OIDC
    export UDA_SERVER_OIDC_ISSUER=${KEYCLOAK_ISSUER:-https://${KEYCLOAK_HOST:-localhost}:${KEYCLOAK_PORT:-8443}/realms/uda-test}
    export UDA_SERVER_OIDC_AUDIENCE=uda
    export UDA_SERVER_OIDC_REQUIRED_CLAIMS=${UDA_E2E_POLICY:-'groups:contains:/uda-users'}
    # Nothing here relaxes TLS: the server runs server-only TLS and the identity provider is HTTPS. A real deployment
    # also sets UDA_SERVER_TLS_CERT/KEY from its own CA, and should consider mutual TLS.

    # TESTPLUGIN::authorise() asks this AuthZEN PDP for a decision, with a claim from the
    # verified token as the subject. It is a demonstration of the claim-to-authorisation-
    # service path, not an access control mechanism.
    export UDA_TESTPLUGIN_AUTHZ_URL=${AUTHZ_URL:-http://127.0.0.1:${AUTHZ_PORT:-8765}}
    # subject.id defaults to the token's email claim, as the AuthZEN reference server expects.
    ;;
  multi)
    if [ -z "${UDA_E2E_AUTH_CONFIG:-}" ]; then
        echo "server_env.sh: multi mode needs UDA_E2E_AUTH_CONFIG (a TOML auth config)" >&2
        return 1 2>/dev/null || exit 1
    fi
    export UDA_SERVER_AUTHENTICATION=OIDC
    # The providers and their policies come from the file. Setting any per-provider
    # UDA_SERVER_OIDC_* variable as well is a configuration error, so none is set here.
    export UDA_SERVER_AUTH_CONFIG=$UDA_E2E_AUTH_CONFIG
    # Process-wide settings (TLS above) stay in the environment, as in oidc mode.
    # The server reads the file on every connection, after the sandbox is in place.
    if [ -n "${UDA_LANDLOCK_READONLY_PATHS:-}" ]; then
        export UDA_LANDLOCK_READONLY_PATHS="$UDA_SERVER_AUTH_CONFIG:$UDA_LANDLOCK_READONLY_PATHS"
    fi
    ;;
  *)
    echo "server_env.sh: unknown UDA_E2E_MODE '${UDA_E2E_MODE}'" >&2
    return 1 2>/dev/null || exit 1
    ;;
esac
