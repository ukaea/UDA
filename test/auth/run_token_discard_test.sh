#!/usr/bin/env bash
# A server without authentication must not hand the client's bearer token to plugins.
# Runs the server per connection (test/e2e/keycloak/inetd_shim.py) with server-only TLS and no
# UDA_SERVER_AUTHENTICATION, sets UDA_AUTH_TOKEN for the client, and runs plugin_test_token, whose
# TESTPLUGIN::authtoken() reports the token length the plugin can see (0 expected).
#
#   test/auth/run_token_discard_test.sh <build-dir>
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../.." && pwd)"
BUILD="$(cd "${1:?usage: run_token_discard_test.sh <build-dir>}" && pwd)"

WORK="$(mktemp -d)"
SHIM_PID=""
cleanup() { [ -n "$SHIM_PID" ] && kill "$SHIM_PID" 2>/dev/null; rm -rf "$WORK"; }
trap cleanup EXIT

PORT=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')
LIBS=$(find "$BUILD" -name 'lib*.so*' -o -name 'lib*.dylib' | xargs -n1 dirname | sort -u | tr '\n' ':')
export LD_LIBRARY_PATH="$LIBS${LD_LIBRARY_PATH:-}" DYLD_LIBRARY_PATH="$LIBS${DYLD_LIBRARY_PATH:-}"

cp "$BUILD/source/plugins/testplugin/udaPlugins_TESTPLUGIN.conf" "$WORK/plugins.conf"
mkdir -p "$WORK/log"
export UDA_PLUGIN_CONFIG="$WORK/plugins.conf" UDA_SARRAY_CONFIG="$SRC/source/etc/udagenstruct.conf" \
       UDA_LOG="$WORK/log" UDA_LOG_LEVEL=ERROR UDA_LANDLOCK=OFF UDA_PLUGIN_DEBUG_SINGLEFILE=1 UDA_MAX_SOCKET_DELAY=0
unset UDA_SERVER_AUTHENTICATION

cd "$WORK" || exit 1
openssl req -x509 -newkey rsa:2048 -nodes -keyout ca.key -out ca.pem -days 2 -subj "/CN=ca" 2>/dev/null
printf "subjectAltName=DNS:localhost,IP:127.0.0.1\n" > san.cnf
openssl req -newkey rsa:2048 -nodes -keyout srv.key -out srv.csr -subj "/CN=localhost" 2>/dev/null
openssl x509 -req -in srv.csr -CA ca.pem -CAkey ca.key -CAcreateserial -out srv.pem -days 2 -extfile san.cnf 2>/dev/null
export UDA_SERVER_TLS_MODE=server UDA_SERVER_TLS_CERT="$WORK/srv.pem" UDA_SERVER_TLS_KEY="$WORK/srv.key"

python3 "$SRC/test/e2e/keycloak/inetd_shim.py" --server "$BUILD/source/server/uda_server" --port "$PORT" \
        --status-log "$WORK/status.log" > "$WORK/shim.log" 2>&1 &
SHIM_PID=$!
for _ in $(seq 40); do (echo > /dev/tcp/127.0.0.1/"$PORT") 2>/dev/null && break; sleep 0.25; done

# Not a real token: a server without authentication never reads it. 3 dot-separated parts, like a JWT.
TOKEN="aaaaaaaaaaaaaaaaaaaaaaaa.bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb.cccccccccccccccccccccccccccc"
env UDA_CLIENT_TLS_MODE=server UDA_CLIENT_TLS_CA_CERT="$WORK/ca.pem" UDA_AUTH_TOKEN="$TOKEN" \
    UDA_HOST=localhost UDA_PORT="$PORT" "$BUILD/test/plugins/plugin_test_token" "[authtoken]"
RC=$?
[ $RC = 0 ] && echo "RESULT token not kept by an unauthenticated server: PASS" || echo "RESULT token not kept by an unauthenticated server: FAIL"

# With a token set the client does not use its file cache; without one it does (the control, so that an empty
# directory means something).
CACHE_RC=0
mkdir -p "$WORK/cache_tok" "$WORK/cache_ctl"
env UDA_CLIENT_TLS_MODE=server UDA_CLIENT_TLS_CA_CERT="$WORK/ca.pem" UDA_AUTH_TOKEN="$TOKEN" UDA_CACHE_DIR="$WORK/cache_tok" \
    UDA_CACHE_TABLE="$WORK/cache_tok/table" UDA_HOST=localhost UDA_PORT="$PORT" \
    "$BUILD/test/plugins/plugin_test_token" "[cache]" || CACHE_RC=1
env UDA_CLIENT_TLS_MODE=server UDA_CLIENT_TLS_CA_CERT="$WORK/ca.pem" UDA_CACHE_DIR="$WORK/cache_ctl" \
    UDA_CACHE_TABLE="$WORK/cache_ctl/table" UDA_HOST=localhost UDA_PORT="$PORT" \
    "$BUILD/test/plugins/plugin_test_token" "[cache]" || CACHE_RC=1
N_TOK=$(ls "$WORK/cache_tok" | wc -l | tr -d ' ')
N_CTL=$(ls "$WORK/cache_ctl" | wc -l | tr -d ' ')
echo "cache files: with token $N_TOK, without $N_CTL"
if [ "$CACHE_RC" = 0 ] && [ "$N_TOK" = 0 ] && [ "$N_CTL" -gt 0 ]; then
    echo "RESULT no client cache while a token is set: PASS"
else
    echo "RESULT no client cache while a token is set: FAIL"
    RC=1
fi
exit $RC
