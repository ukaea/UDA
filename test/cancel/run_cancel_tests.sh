#!/usr/bin/env bash
# Server-side session-abort tests: run the server per connection (as inetd / systemd Accept=yes
# do, via test/e2e/keycloak/inetd_shim.py), run plugin_test_cancel against it, and check how the server
# processes ended. Works on Linux and macOS from a build tree; needs python3 and, for --tls, openssl.
#
#   test/cancel/run_cancel_tests.sh <build-dir> [--tls | --no-abort | --no-put-dir]
#
# --no-put-dir starts the servers without UDA_PUT_DIR and runs the [putdir-unset] test: TESTPLUGIN's
# puttest must refuse and create nothing.
# --no-abort runs the servers with UDA_SERVER_SESSION_ABORT=0 and the [noabort] test (a stray
# urgent byte is ignored) and checks that no server exited with the abort status.
#
# Checks: the cancel tests pass (including reconnect after an abort, the abort of a plugin
# child process, and an abort arriving during a put), and aborted servers exited with
# 128 + SIGURG (151 on Linux, 144 on macOS).
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../.." && pwd)"
BUILD="$(cd "${1:?usage: run_cancel_tests.sh <build-dir> [--tls]}" && pwd)"
TLS=0; [ "${2:-}" = "--tls" ] && TLS=1
NOPUTDIR=0; [ "${2:-}" = "--no-put-dir" ] && NOPUTDIR=1
NOABORT=0; [ "${2:-}" = "--no-abort" ] && NOABORT=1

WORK="$(mktemp -d)"
SHIM_PID=""
cleanup() { [ -n "${KEEP_WORK:-}" ] && { echo "work dir: $WORK"; return; }; [ -n "$SHIM_PID" ] && kill "$SHIM_PID" 2>/dev/null; rm -rf "$WORK"; }
trap cleanup EXIT

PORT=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')
LIBS=$(find "$BUILD" -name 'lib*.so*' -o -name 'lib*.dylib' | xargs -n1 dirname | sort -u | tr '\n' ':')
export LD_LIBRARY_PATH="$LIBS${LD_LIBRARY_PATH:-}" DYLD_LIBRARY_PATH="$LIBS${DYLD_LIBRARY_PATH:-}"

cp "$BUILD/source/plugins/testplugin/udaPlugins_TESTPLUGIN.conf" "$WORK/plugins.conf"
mkdir -p "$WORK/log"
export UDA_PLUGIN_CONFIG="$WORK/plugins.conf" UDA_SARRAY_CONFIG="$SRC/source/etc/udagenstruct.conf" \
       UDA_LOG="$WORK/log" UDA_LOG_LEVEL=${CANCEL_TEST_LOG_LEVEL:-ERROR} UDA_LANDLOCK=OFF UDA_PLUGIN_DEBUG_SINGLEFILE=1
# TESTPLUGIN's puttest writes only under this directory (set in the server's environment, which is what restricts it)
[ $NOPUTDIR = 1 ] || export UDA_PUT_DIR="$WORK"
[ $NOABORT = 1 ] && export UDA_SERVER_SESSION_ABORT=0
# No random sleep between connect attempts, so a connect to a refused port fails at once.
export UDA_MAX_SOCKET_DELAY=0
CLIENT_ENV=()
if [ $TLS = 1 ]; then
  cd "$WORK" || exit 1
  openssl req -x509 -newkey rsa:2048 -nodes -keyout ca.key -out ca.pem -days 2 -subj "/CN=ca" 2>/dev/null
  printf "subjectAltName=DNS:localhost,IP:127.0.0.1\n" > san.cnf
  openssl req -newkey rsa:2048 -nodes -keyout srv.key -out srv.csr -subj "/CN=localhost" 2>/dev/null
  openssl x509 -req -in srv.csr -CA ca.pem -CAkey ca.key -CAcreateserial -out srv.pem -days 2 -extfile san.cnf 2>/dev/null
  export UDA_SERVER_TLS_MODE=server UDA_SERVER_TLS_CERT="$WORK/srv.pem" UDA_SERVER_TLS_KEY="$WORK/srv.key"
  CLIENT_ENV=(UDA_CLIENT_TLS_MODE=server UDA_CLIENT_TLS_CA_CERT="$WORK/ca.pem")
fi

python3 "$SRC/test/e2e/keycloak/inetd_shim.py" --server "$BUILD/source/server/uda_server" --port "$PORT" \
        --status-log "$WORK/status.log" > "$WORK/shim.log" 2>&1 &
SHIM_PID=$!
for _ in $(seq 40); do (echo > /dev/tcp/127.0.0.1/"$PORT") 2>/dev/null && break; sleep 0.25; done

run_tests() { # catch filter
  env "${CLIENT_ENV[@]+"${CLIENT_ENV[@]}"}" UDA_HOST=localhost UDA_PORT="$PORT" UDA_PUT_DIR="$WORK" UDA_PUT_DIR_UNSET_ON_SERVER=$NOPUTDIR UDA_SHIM_PID="$SHIM_PID" \
      "$BUILD/test/plugins/${CANCEL_TEST_EXE:-plugin_test_cancel}" "$@"
}
echo "== plugin_test_cancel (tls=$TLS, port $PORT)"
# One invocation per test case, so that a summary line can be printed for each: servers started
# (one per connection), how they exited, and the elapsed time. Printed for every run, not only failures.
# A final invocation of all cases in one client process follows, so that a case that starts from the
# state the previous one left behind (reconnect after an abort, forked child, ...) is still covered.
FILTER="${CANCEL_TEST_FILTER:-$([ $NOABORT = 1 ] && echo "[noabort]" || { [ $NOPUTDIR = 1 ] && echo "[putdir-unset]" || echo "[cancel]"; })}"
RC=0; CASES=0

summary() { # label rc seconds status-lines-before
  tail -n +"$(($4 + 1))" "$WORK/status.log" 2>/dev/null | awk -v name="$1" -v rc="$2" -v secs="$3" '
    { n++; if ($2 == "exit" && ($3 == 151 || $3 == 144)) abort++; else if ($2 == "exit" && $3 == 199) hs++;
      else if ($2 == "exit" && $3 == 0) ok++; else other++ }
    END { printf "CASE %s: rc=%d servers=%d aborted=%d handshake199=%d clean0=%d other=%d seconds=%s\n", name, rc, n, abort, hs, ok, other, secs }'
}

run_case() { # label catch-args...
  LABEL=$1; shift
  BEFORE=$(wc -l < "$WORK/status.log" 2>/dev/null || echo 0)
  T0=$(python3 -c 'import time; print(time.time())')
  run_tests "$@"
  CASE_RC=$?
  [ $CASE_RC = 0 ] || RC=1
  sleep 1   # let the shim record the last exits
  T1=$(python3 -c 'import time; print(time.time())')
  summary "$LABEL" $CASE_RC "$(python3 -c "print('%.1f' % ($T1 - $T0 - 1))")" "$BEFORE"
}

while IFS= read -r NAME; do
  [ -n "$NAME" ] || continue
  CASES=$((CASES + 1))
  run_case "$NAME" "$(printf '%s' "$NAME" | sed 's/,/\\,/g')"
done < <(run_tests "$FILTER" --list-test-names-only 2>/dev/null | sed '/^$/d')
[ $CASES -gt 0 ] || { echo "FAIL: no test cases matched $FILTER"; RC=1; }
run_case "(all cases, one process)" "$FILTER"
sleep 1

# The tests that need client-internal hooks are in a second executable, built against the static client library.
if [ $NOPUTDIR = 0 ] && [ $NOABORT = 0 ] && [ -x "$BUILD/test/plugins/plugin_test_cancel_hook" ]; then
  echo "== plugin_test_cancel_hook (tls=$TLS)"
  CANCEL_TEST_EXE=plugin_test_cancel_hook
  HOOK_CASES=0
  while IFS= read -r NAME; do
    [ -n "$NAME" ] || continue
    HOOK_CASES=$((HOOK_CASES + 1))
    run_case "$NAME" "$(printf '%s' "$NAME" | sed 's/,/\\,/g')"
  done < <(run_tests "[hook]" --list-test-names-only 2>/dev/null | sed '/^$/d')
  [ $HOOK_CASES -gt 0 ] || { echo "FAIL: no [hook] test cases found"; RC=1; }
  run_case "(all [hook] cases, one process)" "[hook]"
  unset CANCEL_TEST_EXE
  sleep 1
fi

if [ $NOPUTDIR = 1 ]; then
  [ $RC = 0 ] && echo "RESULT cancel tests (no UDA_PUT_DIR): PASS" || echo "RESULT cancel tests (no UDA_PUT_DIR): FAIL"
  exit $RC
fi
if [ $NOABORT = 1 ]; then
  ABORTED=$(grep -c " exit \(151\|144\)$" "$WORK/status.log" 2>/dev/null || true)
  echo "== server exits: ${ABORTED:-0} aborted (expected 0)"
  [ "${ABORTED:-0}" = 0 ] || { echo "FAIL: servers aborted although UDA_SERVER_SESSION_ABORT=0"; RC=1; }
  grep -q "session aborted by client" "$WORK/shim.log" && { echo "FAIL: 'session aborted' message with abort off"; RC=1; }
  [ $RC = 0 ] && echo "RESULT cancel tests (abort off): PASS" || echo "RESULT cancel tests (abort off): FAIL"
  exit $RC
fi
EXPECTED=$(python3 -c 'import signal; print(128 + signal.SIGURG)')
ABORTED=$(grep -c " exit $EXPECTED\$" "$WORK/status.log" 2>/dev/null || true)
OTHER=$(grep -v " exit \(0\|$EXPECTED\)\$" "$WORK/status.log" 2>/dev/null || true)
echo "== server exits: $ABORTED aborted with status $EXPECTED"
[ "${ABORTED:-0}" -ge 1 ] || { echo "FAIL: no server exited with status $EXPECTED"; RC=1; }
# A server killed by a signal (crash) is always a failure. With TLS an abort can land during the
# handshake, before the server has installed its abort handler: it then fails the handshake and exits
# with its start-up error code, which is tolerated.
CRASHED=$(echo "$OTHER" | grep " signal \| exit 127$" || true)
grep -q "session aborted by client" "$WORK/shim.log" || { echo "FAIL: no 'session aborted' message on the server's stderr"; RC=1; }
[ -z "$CRASHED" ] || { echo "FAIL: server crashes:"; echo "$CRASHED"; RC=1; }
if [ -n "$OTHER" ] && [ $TLS = 0 ]; then echo "FAIL: unexpected server exits:"; echo "$OTHER"; RC=1; fi
[ -z "$OTHER" ] || [ $TLS = 0 ] || echo "note: server exits during the TLS handshake, e.g. a cancel that lands while the client reconnects (tolerated): $(echo "$OTHER" | tr '\n' ';')"
[ $RC = 0 ] && echo "RESULT cancel tests (tls=$TLS): PASS" || { echo "RESULT cancel tests (tls=$TLS): FAIL"; tail -20 "$WORK"/log/* 2>/dev/null; }
exit $RC
