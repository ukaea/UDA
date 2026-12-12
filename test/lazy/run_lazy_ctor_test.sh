#!/usr/bin/env bash
# Lazy plugin loading must keep the output a plugin library writes while it loads off the protocol stream. Runs the
# server per connection with the client's socket on its stdin and stdout, as inetd does (test/e2e/keycloak/inetd_shim.py;
# a server run by systemd through udaserver.sh has its stdout in a log file, where this cannot be seen), with
# UDA_PLUGIN_LAZY_LOAD=1, and runs plugin_test_ctortest against it. CTORTEST's constructor writes to stdout and stderr:
# if the load is not under the server's output capture the client gets a protocol error, so the test fails.
#
#   test/lazy/run_lazy_ctor_test.sh <build-dir>
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../.." && pwd)"
BUILD="$(cd "${1:?usage: run_lazy_ctor_test.sh <build-dir>}" && pwd)"

WORK="$(mktemp -d)"
SHIM_PID=""
cleanup() { [ -n "${KEEP_WORK:-}" ] && { echo "work dir: $WORK"; return; }; [ -n "$SHIM_PID" ] && kill "$SHIM_PID" 2>/dev/null; rm -rf "$WORK"; }
trap cleanup EXIT

PORT=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')
LIBS=$(find "$BUILD" -name 'lib*.so*' -o -name 'lib*.dylib' | xargs -n1 dirname | sort -u | tr '\n' ':')
export LD_LIBRARY_PATH="$LIBS${LD_LIBRARY_PATH:-}" DYLD_LIBRARY_PATH="$LIBS${DYLD_LIBRARY_PATH:-}"

# CTORTEST is in no default registry (see source/plugins/ctortest/CMakeLists.txt): register it, with HELP, here
cat "$BUILD/source/plugins/ctortest/udaPlugins_CTORTEST.conf" "$BUILD/source/plugins/help/udaPlugins_HELP.conf" > "$WORK/plugins.conf"
mkdir -p "$WORK/log"
export UDA_PLUGIN_CONFIG="$WORK/plugins.conf" UDA_SARRAY_CONFIG="$SRC/source/etc/udagenstruct.conf" \
       UDA_LOG="$WORK/log" UDA_LOG_LEVEL=INFO UDA_LANDLOCK=OFF UDA_PLUGIN_DEBUG_SINGLEFILE=1 UDA_PLUGIN_LAZY_LOAD=1

python3 "$SRC/test/e2e/keycloak/inetd_shim.py" --server "$BUILD/source/server/uda_server" --port "$PORT" \
        > "$WORK/shim.log" 2>&1 &
SHIM_PID=$!
for _ in $(seq 40); do (echo > /dev/tcp/127.0.0.1/"$PORT") 2>/dev/null && break; sleep 0.25; done

RC=0
UDA_HOST=localhost UDA_PORT="$PORT" UDA_TEST_PLUGIN_LAZY_LOAD=1 "$BUILD/test/plugins/plugin_test_ctortest" || RC=1
sleep 1
# the test passing is not enough: the library must have been loaded at its first use, not at start
grep -rq "Plugin CTORTEST loaded at its first use" "$WORK/log" || { echo "FAIL: no first-use load of CTORTEST in the server log"; RC=1; }
[ $RC = 0 ] && echo "RESULT lazy constructor-output test: PASS" || { echo "RESULT lazy constructor-output test: FAIL"; tail -20 "$WORK"/log/* "$WORK/shim.log" 2>/dev/null; }
exit $RC
