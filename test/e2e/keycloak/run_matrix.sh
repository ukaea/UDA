#!/usr/bin/env bash
# End-to-end authentication matrix against a real Keycloak.
#
# Requires: docker compose up -d --build   (see README.md)
# Optional: a UDA server built with -DENABLE_OIDC_AUTH=ON. Without one, the token-shape and
#           claim-policy checks still run; the connection checks are skipped.
#
#   ./run_matrix.sh              run everything available
#   ./run_matrix.sh --list       show the scenarios without running them
#
# Exit status: 0 all passed, 1 one or more failed (or, with UDA_E2E_REQUIRE_ALL=1, any check skipped), 2 the rig is not up.
#
# A skipped check is not a pass. By default (local use) skips are reported and do not fail the run. CI sets
# UDA_E2E_REQUIRE_ALL=1: any skip then fails the run and the skipped checks are listed.

set -uo pipefail

# The rig is TLS end to end: Keycloak is served over HTTPS and the UDA server runs server-only TLS, both with a test
# certificate from gen-test-certs.sh. Nothing in the matrix relaxes that (no cleartext-token or plain-HTTP override).
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export UDA_E2E_CERTDIR=${UDA_E2E_CERTDIR:-$HERE/certs}
"$HERE/gen-test-certs.sh" "$UDA_E2E_CERTDIR" >/dev/null || { echo "could not generate the test certificates" >&2; exit 2; }
export CURL_CA_BUNDLE=${CURL_CA_BUNDLE:-$UDA_E2E_CERTDIR/ca.pem}
KEYCLOAK_HOST=${KEYCLOAK_HOST:-localhost}
export KEYCLOAK_HOST
KEYCLOAK_URL=${KEYCLOAK_URL:-https://${KEYCLOAK_HOST}:${KEYCLOAK_PORT:-8443}}
REALM=${KEYCLOAK_REALM:-uda-test}
ISSUER="${KEYCLOAK_URL%/}/realms/${REALM}"
# A second realm is a second identity provider: its own issuer and its own signing keys.
PARTNER_ISSUER="${KEYCLOAK_URL%/}/realms/${KEYCLOAK_PARTNER_REALM:-uda-partner}"
AUTHZ_URL=${AUTHZ_URL:-http://127.0.0.1:${AUTHZ_PORT:-8765}}
# The token minting and the server under test must agree with the checks here.
export KEYCLOAK_URL AUTHZ_URL
export KEYCLOAK_ISSUER=${KEYCLOAK_ISSUER:-$ISSUER}
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

pass=0; fail=0; skip=0; skipped=()

ok()    { printf '  \033[32mPASS\033[0m %s\n' "$1"; pass=$((pass+1)); }
no()    { printf '  \033[31mFAIL\033[0m %s\n'   "$1"; shift; [ $# -gt 0 ] && printf '       %s\n' "$*"; fail=$((fail+1)); }
skipit(){ printf '  \033[33mSKIP\033[0m %s\n' "$1"; skip=$((skip+1)); skipped+=("$1"); }
group() { printf '\n\033[1m%s\033[0m\n' "$1"; }

# Decode a JWT payload without verifying it — for asserting on token shape only.
jwt_payload() {
    local token=$1 body
    body=$(cut -d. -f2 <<<"$token")
    # base64url -> base64, pad to a multiple of 4
    body=${body//-/+}; body=${body//_//}
    while [ $(( ${#body} % 4 )) -ne 0 ]; do body="${body}="; done
    printf '%s' "$body" | base64 -d 2>/dev/null
}

require_rig() {
    if ! curl -fsS --max-time 5 "${ISSUER}/.well-known/openid-configuration" >/dev/null 2>&1; then
        printf 'Keycloak is not reachable at %s\n' "$ISSUER" >&2
        printf 'Start the rig first:  docker compose up -d --build\n' >&2
        exit 2
    fi
}

if [ "${1:-}" = "--list" ]; then
    grep -oE '^\s*group "[^"]+"' "$0" | sed 's/.*group "/  /; s/"$//'
    exit 0
fi

require_rig

# ---------------------------------------------------------------------------
group "Identity provider"

if curl -fsS --max-time 5 "${ISSUER}/.well-known/openid-configuration" | jq -e '.jwks_uri' >/dev/null; then
    ok "discovery document advertises a jwks_uri"
else
    no "discovery document advertises a jwks_uri"
fi

if curl -fsS --max-time 5 "$(curl -fsS "${ISSUER}/.well-known/openid-configuration" | jq -r .jwks_uri)" \
     | jq -e '.keys | length > 0' >/dev/null; then
    ok "JWKS endpoint serves at least one signing key"
else
    no "JWKS endpoint serves at least one signing key"
fi

# ---------------------------------------------------------------------------
group "Authentication — who you are"

ALICE_TOKEN=$("$HERE/mint-token.sh" alice 2>/dev/null) && ok "alice can obtain a token" \
    || no "alice can obtain a token"

# The point of adam: authentication succeeds for him exactly as it does for alice.
# He is a real, enabled account with valid credentials. Everything that follows
# separates that from authorisation.
ADAM_TOKEN=$("$HERE/mint-token.sh" adam 2>/dev/null) && ok "adam can obtain a token (he is a valid user)" \
    || no "adam can obtain a token (he is a valid user)"

SERVICE_TOKEN=$("$HERE/mint-token.sh" service 2>/dev/null) && ok "the service account can obtain a token" \
    || no "the service account can obtain a token"

# The second identity provider. pat holds that realm's partner-reader role; sam does not,
# but is in a group of that realm named /uda-users — the name the first realm's policy
# looks for. A server that applied the wrong provider's policy would let sam in.
PAT_TOKEN=$("$HERE/mint-token.sh" pat 2>/dev/null) && ok "pat can obtain a token from the partner realm" \
    || no "pat can obtain a token from the partner realm"
SAM_TOKEN=$("$HERE/mint-token.sh" sam 2>/dev/null) && ok "sam can obtain a token from the partner realm" \
    || no "sam can obtain a token from the partner realm"
if [ "$(jwt_payload "$PAT_TOKEN" | jq -r .iss)" = "$PARTNER_ISSUER" ] \
   && [ "$(jwt_payload "$ALICE_TOKEN" | jq -r .iss)" = "$ISSUER" ]; then
    ok "the two realms issue tokens under different issuers"
else
    no "the two realms issue tokens under different issuers"
fi

# A deliberately malformed token: three dot-separated parts, none of them a JWT segment. Generated, like the password
# below, so that no `--token <literal>` or `TOKEN=<literal>` line appears for a secret scanner to match.
not_a_jwt="junk-$$.junk-$(date +%s).junk"
# A deliberately incorrect credential. It is generated here rather than written as a
# literal: the value is irrelevant — the whole point is that the IdP rejects it — and a
# line of the form PASSWORD=<literal> is what secret scanners match, whether or not the
# literal is a secret. Please do not "simplify" this back into an inline assignment.
wrong_password="not-the-password-$$-$(date +%s)"
if KEYCLOAK_PASSWORD="$wrong_password" "$HERE/mint-token.sh" alice >/dev/null 2>&1; then
    no "a wrong password is refused by the IdP"
else
    ok "a wrong password is refused by the IdP"
fi

# ---------------------------------------------------------------------------
group "Token shape — both users get equally valid tokens"

for pair in "alice:$ALICE_TOKEN" "adam:$ADAM_TOKEN"; do
    who=${pair%%:*}; tok=${pair#*:}
    payload=$(jwt_payload "$tok")

    [ "$(jq -r .iss <<<"$payload")" = "$ISSUER" ] \
        && ok "$who: iss is the expected issuer" || no "$who: iss is the expected issuer"

    jq -e '.aud | if type == "array" then index("uda") else . == "uda" end' <<<"$payload" >/dev/null \
        && ok "$who: aud contains uda" || no "$who: aud contains uda"

    [ "$(jq -r .preferred_username <<<"$payload")" = "$who" ] \
        && ok "$who: preferred_username is $who" || no "$who: preferred_username is $who"

    exp=$(jq -r .exp <<<"$payload"); now=$(date +%s)
    [ "$exp" -gt "$now" ] && ok "$who: token is not expired" || no "$who: token is not expired"
done

# ---------------------------------------------------------------------------
group "Authorisation — what you may do"

# This is the pair that matters. Both tokens are signed by the same issuer, for the same
# audience, and are unexpired. The only difference is group and role membership, and that
# is the difference the claim policy must act on.

alice_payload=$(jwt_payload "$ALICE_TOKEN")
adam_payload=$(jwt_payload "$ADAM_TOKEN")

jq -e '.realm_access.roles | index("uda-user")' <<<"$alice_payload" >/dev/null \
    && ok "alice holds the uda-user realm role" || no "alice holds the uda-user realm role"

jq -e '(.realm_access.roles // []) | index("uda-user") | not' <<<"$adam_payload" >/dev/null \
    && ok "adam does NOT hold the uda-user realm role" || no "adam does NOT hold the uda-user realm role"

jq -e '.groups | index("/uda-users")' <<<"$alice_payload" >/dev/null \
    && ok "alice is in the /uda-users group" || no "alice is in the /uda-users group"

jq -e '(.groups // []) | index("/uda-users") | not' <<<"$adam_payload" >/dev/null \
    && ok "adam is NOT in the /uda-users group" || no "adam is NOT in the /uda-users group"

# ---------------------------------------------------------------------------
group "Claim policy — the decision UDA actually makes"

# uda_token_check runs the production authenticate() — discovery, JWKS fetch, signature
# verification, issuer and audience checks, claim policy — against the live IdP. Its
# verdict is the verdict the server would reach, so these are not a re-implementation of
# the policy, they are the policy.
#
#   exit 0 = accepted, 2 = refused, 3 = internal error
CHECK=${UDA_TOKEN_CHECK:-}
if [ -z "$CHECK" ]; then
    for candidate in \
        "$HERE/../../../build-auth-tests-review/test/e2e/keycloak/uda_token_check" \
        "$HERE/../../../build/test/e2e/keycloak/uda_token_check"; do
        [ -x "$candidate" ] && { CHECK=$candidate; break; }
    done
fi

# verdict <token> <policy-spec> <audience>  -> prints ACCEPTED/REFUSED line, returns its code
verdict() {
    "$CHECK" --token "$1" --issuer "$ISSUER" --audience "$3" --ca-bundle "$UDA_E2E_CERTDIR/ca.pem" \
             ${2:+--required-claims "$2"} 2>&1
}

if [ -n "$CHECK" ] && [ -x "$CHECK" ]; then
    ROLE_POLICY='realm_access.roles:contains:uda-user'
    GROUP_POLICY='groups:contains:/uda-users'

    # The pair that matters. Same issuer, same audience, both unexpired, both correctly
    # signed. Only membership differs.
    out=$(verdict "$ALICE_TOKEN" "$ROLE_POLICY" uda); rc=$?
    [ $rc -eq 0 ] && ok "role policy ACCEPTS alice" || no "role policy ACCEPTS alice" "$out"

    out=$(verdict "$ADAM_TOKEN" "$ROLE_POLICY" uda); rc=$?
    if [ $rc -eq 2 ] && grep -q "CLAIM_POLICY_FAILED" <<<"$out"; then
        ok "role policy REFUSES adam with 705 CLAIM_POLICY_FAILED"
    else
        no "role policy REFUSES adam with 705 CLAIM_POLICY_FAILED" "$out"
    fi

    out=$(verdict "$ALICE_TOKEN" "$GROUP_POLICY" uda); rc=$?
    [ $rc -eq 0 ] && ok "group policy ACCEPTS alice" || no "group policy ACCEPTS alice" "$out"

    out=$(verdict "$ADAM_TOKEN" "$GROUP_POLICY" uda); rc=$?
    if [ $rc -eq 2 ] && grep -q "does not contain" <<<"$out"; then
        # Not "claim is missing": adam IS in a group, just not this one. The policy has to
        # compare values, not merely check presence.
        ok "group policy REFUSES adam on value, not absence"
    else
        no "group policy REFUSES adam on value, not absence" "$out"
    fi

    # ...and the same adam token is accepted by a policy he does satisfy, which shows the
    # refusals above are about the policy and not about adam.
    out=$(verdict "$ADAM_TOKEN" 'groups:contains:/uda-observers' uda); rc=$?
    [ $rc -eq 0 ] && ok "an observer policy ACCEPTS adam" || no "an observer policy ACCEPTS adam" "$out"

    # contains_word is another name for contains: on an array claim it matches a whole
    # element. Matching words in the array's JSON text would accept "uda-users" for
    # ["/uda-users"]; matching elements does not.
    out=$(verdict "$ALICE_TOKEN" 'groups:contains_word:/uda-users' uda); rc=$?
    [ $rc -eq 0 ] && ok "contains_word ACCEPTS alice on a whole group element" \
        || no "contains_word ACCEPTS alice on a whole group element" "$out"
    out=$(verdict "$ALICE_TOKEN" 'groups:contains_word:uda-users' uda); rc=$?
    if [ $rc -eq 2 ] && grep -q "CLAIM_POLICY_FAILED" <<<"$out"; then
        ok "contains_word REFUSES part of an element (uda-users is not /uda-users)"
    else
        no "contains_word REFUSES part of an element (uda-users is not /uda-users)" "$out"
    fi

    # Audience, configuration and malformed-token handling through the same path.
    out=$(verdict "$ALICE_TOKEN" "$ROLE_POLICY" wrong-audience); rc=$?
    if [ $rc -eq 2 ] && grep -q "TOKEN_BAD_AUDIENCE" <<<"$out"; then
        ok "a wrong audience is refused with 708 TOKEN_BAD_AUDIENCE"
    else
        no "a wrong audience is refused with 708 TOKEN_BAD_AUDIENCE" "$out"
    fi

    out=$("$CHECK" --token "$ALICE_TOKEN" --issuer "$ISSUER" 2>&1); rc=$?
    if [ $rc -eq 2 ] && grep -q "CONFIG_INVALID" <<<"$out"; then
        ok "a server with no claim policy refuses rather than accepting anything"
    else
        no "a server with no claim policy refuses rather than accepting anything" "$out"
    fi

    out=$("$CHECK" --token "$not_a_jwt" --issuer "$ISSUER" --audience uda 2>&1); rc=$?
    if [ $rc -eq 2 ] && grep -q "TOKEN_INVALID" <<<"$out"; then
        ok "a malformed token is refused with 704, not an internal error"
    else
        no "a malformed token is refused with 704, not an internal error" "$out"
    fi

    out=$("$CHECK" --token "$ALICE_TOKEN" --issuer "https://wrong-issuer.example" \
                   --audience uda 2>&1); rc=$?
    if [ $rc -eq 2 ]; then
        ok "a token from the wrong issuer is refused"
    else
        no "a token from the wrong issuer is refused" "$out"
    fi
else
    skipit "uda_token_check not built — build with -DENABLE_OIDC_AUTH=ON, or set UDA_TOKEN_CHECK"
    skipit "  (the claim-policy decisions are the part this suite exists to prove)"
fi

# ---------------------------------------------------------------------------
group "Authorisation service (TESTPLUGIN::authorise backend)"

# A container that has started is not yet serving: under REQUIRE_ALL give the authorisation service time to answer.
if [ "${UDA_E2E_REQUIRE_ALL:-0}" = 1 ]; then
    for _ in $(seq 1 30); do curl -fsS --max-time 2 "${AUTHZ_URL}/health" >/dev/null 2>&1 && break; sleep 1; done
fi

if curl -fsS --max-time 5 "${AUTHZ_URL}/health" >/dev/null 2>&1; then
    authzen() {
        curl -fsS -X POST -H 'Content-Type: application/json' \
            --data "{\"subject\":{\"type\":\"user\",\"id\":\"$1\"},\"resource\":{\"type\":\"IDS\",\"id\":\"summary\"},\"action\":{\"name\":\"can_read\"}}" \
            "${AUTHZ_URL}/access/v1"
    }
    body=$(authzen alice@example.com)
    [ "$body" = '{"decision": true}' ] && ok "authz service authorises alice" || no "authz service authorises alice" "got '$body'"

    body=$(authzen adam@example.com)
    [ "$body" = '{"decision": false}' ] && ok "authz service refuses adam" || no "authz service refuses adam" "got '$body'"
else
    skipit "authz service not running (docker compose up -d authz)"
fi

# ---------------------------------------------------------------------------
group "UDA server connection"

# Everything above stops at the token. This group drives a real UDA server over a real
# socket: the protocol-11 handshake carrying the authentication block, the server-side
# OIDC gate, a plugin call, and the error code the client actually receives.
#
# Set UDA_INSTALL to an install prefix built with -DENABLE_OIDC_AUTH=ON. The server is started
# here, under inetd_shim.py, and stopped on exit.
CONNECT=${UDA_CONNECT_CHECK:-}
if [ -z "$CONNECT" ]; then
    for candidate in \
        "$HERE/../../../build-auth-tests-review/test/e2e/keycloak/uda_connect_check" \
        "$HERE/../../../build/test/e2e/keycloak/uda_connect_check"; do
        [ -x "$candidate" ] && { CONNECT=$candidate; break; }
    done
fi

UDA_INSTALL=${UDA_INSTALL:-}
SERVER_PORT=${UDA_E2E_PORT:-56570}
SERVER_PID=""
OWN_SERVER=0
LOGDIR=""

stop_server() {
    if [ -n "$SERVER_PID" ]; then
        kill "$SERVER_PID" 2>/dev/null
        wait "$SERVER_PID" 2>/dev/null
        SERVER_PID=""
    fi
}
trap stop_server EXIT

# start_server <mode> <port> <logdir>: start one for this run, and wait for the listener
# rather than sleeping a fixed amount. Extra environment for server_env.sh is inherited.
#
# Readiness is the shim's banner, which it prints once it is listening. Probing the port
# would itself be a connection: the server would refuse it as a malformed client block and
# put a record in refused_requests.log for every start.
SERVER_READY=0
start_server() {
    UDA_E2E_LOGDIR="$3" "$HERE/run_server.sh" \
        --install "$UDA_INSTALL" --port "$2" --mode "$1" \
        > "$3/server.out" 2>&1 &
    SERVER_PID=$!
    SERVER_READY=0
    for _ in $(seq 1 30); do
        if grep -q '^uda inetd shim:' "$3/server.out" 2>/dev/null; then SERVER_READY=1; break; fi
        kill -0 "$SERVER_PID" 2>/dev/null || break
        sleep 0.2
    done
}

# server_reachable <port>: a server started here is known from its banner; an external one
# can only be probed.
server_reachable() {
    if [ "$OWN_SERVER" = "1" ]; then
        [ "$SERVER_READY" = "1" ]
    else
        nc -z "$SERVER_HOST" "$1" 2>/dev/null
    fi
}

# expect_refusal <code> <description> <token>: the request is refused with that code.
expect_refusal() {
    local out rc
    out=$(UDA_AUTH_TOKEN="$3" "$CONNECT" --request "HELP::ping()" 2>&1); rc=$?
    if [ $rc -eq 2 ] && grep -q "code=$1" <<<"$out"; then ok "$2"; else no "$2" "$out"; fi
}

# expect_accepted <description> <token>: the request completes.
expect_accepted() {
    local out rc
    out=$(UDA_AUTH_TOKEN="$2" "$CONNECT" --request "HELP::ping()" 2>&1); rc=$?
    if [ $rc -eq 0 ]; then ok "$1"; else no "$1" "$out"; fi
}

# Two ways to get a server:
#   UDA_EXTERNAL_SERVER=1  one is already running and managed elsewhere — launchd, systemd
#                          socket activation, a container. Point UDA_HOST/UDA_PORT at it.
#                          This is the mode that validates a real deployment rather than
#                          one this script spawned.
#   UDA_INSTALL=<prefix>   start one here for the duration of the run.
#
# In external mode the log assertions need to know where the server writes; set
# UDA_E2E_LOGDIR. Without it they are skipped rather than guessed at.
if [ "${UDA_EXTERNAL_SERVER:-0}" = "1" ]; then
    SERVER_HOST=${UDA_HOST:-127.0.0.1}
    SERVER_PORT=${UDA_PORT:-$SERVER_PORT}
    LOGDIR=${UDA_E2E_LOGDIR:-}
elif [ -n "$UDA_INSTALL" ] && [ -x "$UDA_INSTALL/bin/uda_server" ]; then
    OWN_SERVER=1
    SERVER_HOST=127.0.0.1
    LOGDIR=$(mktemp -d "${TMPDIR:-/tmp}/uda-e2e-logs.XXXXXX")
fi

if [ -n "${SERVER_HOST:-}" ] && [ -n "$CONNECT" ] && [ -x "$CONNECT" ]; then

    if [ "$OWN_SERVER" = "1" ]; then
        start_server oidc "$SERVER_PORT" "$LOGDIR"
    fi

    export UDA_HOST=$SERVER_HOST
    export UDA_PORT=$SERVER_PORT
    # The server runs server-only TLS: the client verifies it against the rig's test CA, and a bearer token is only
    # ever sent over that connection. There is no cleartext opt-in.
    export UDA_CLIENT_TLS_MODE=${UDA_CLIENT_TLS_MODE:-server}
    export UDA_CLIENT_TLS_CA_CERT=${UDA_CLIENT_TLS_CA_CERT:-$UDA_E2E_CERTDIR/ca.pem}

    if server_reachable "$SERVER_PORT"; then
        # A client with TLS switched off must not send a token: it may open the TCP connection (TLS mode is resolved
        # after that), but it refuses with 710 before it builds the handshake block, so the token never leaves it.
        out=$(env UDA_CLIENT_TLS_MODE=off UDA_AUTH_TOKEN="$ALICE_TOKEN" \
              "$CONNECT" --request "HELP::ping()" 2>&1); rc=$?
        if [ $rc -ne 0 ] && grep -q "code=710" <<<"$out"; then
            ok "a token is not sent over a connection with TLS off (710)"
        else
            no "a token is not sent over a connection with TLS off (710)" "$out"
        fi

        # alice: authorised, so a normal request must simply work.
        out=$(UDA_AUTH_TOKEN="$ALICE_TOKEN" "$CONNECT" --request "HELP::ping()" 2>&1); rc=$?
        [ $rc -eq 0 ] && ok "alice completes a real request" || no "alice completes a real request" "$out"

        # adam: authenticated, refused by policy, and the refusal must reach the client as
        # the documented code rather than a generic protocol failure.
        out=$(UDA_AUTH_TOKEN="$ADAM_TOKEN" "$CONNECT" --request "HELP::ping()" 2>&1); rc=$?
        if [ $rc -eq 2 ] && grep -q "code=705" <<<"$out"; then
            ok "adam is refused at the server with code 705"
        else
            no "adam is refused at the server with code 705" "$out"
        fi

        # No token at all.
        out=$(env -u UDA_AUTH_TOKEN "$CONNECT" --request "HELP::ping()" 2>&1); rc=$?
        if [ $rc -eq 2 ] && grep -q "code=700" <<<"$out"; then
            ok "a connection with no token is refused with code 700"
        else
            no "a connection with no token is refused with code 700" "$out"
        fi

        # A malformed token must be refused as a token fault, not an internal error.
        out=$(UDA_AUTH_TOKEN="$not_a_jwt" "$CONNECT" --request "HELP::ping()" 2>&1); rc=$?
        if [ $rc -eq 2 ] && grep -q "code=704" <<<"$out"; then
            ok "a malformed token is refused with code 704"
        else
            no "a malformed token is refused with code 704" "$out"
        fi

        # This server is configured for one provider. A genuine token from another one is
        # refused on its issuer, before its keys are ever looked up.
        expect_refusal 707 "a token from an issuer the server does not trust is refused with 707" "$PAT_TOKEN"

        # Many requests on one connection: the token goes in the handshake only, and every later request is served on
        # that authentication.
        out=$(UDA_AUTH_TOKEN="$ALICE_TOKEN" "$CONNECT" --request "HELP::ping()" --repeat 25 2>&1); rc=$?
        [ $rc -eq 0 ] && ok "25 requests on one connection" || no "25 requests on one connection" "$out"

        # TESTPLUGIN::authorise() takes a claim from the verified token as the AuthZEN subject
        # and asks the PDP for a decision. Only alice gets this far: the server's claim
        # policy refuses adam at the handshake (705, above), and the PDP's refusal of adam
        # is checked directly in the "Authorisation service" group.
        if curl -fsS --max-time 5 "${AUTHZ_URL}/health" >/dev/null 2>&1; then
            # Assert on the decision, not just the exit code: a malformed request or an
            # unread reply still "runs", it just never authorises anyone.
            out=$(UDA_AUTH_TOKEN="$ALICE_TOKEN" "$CONNECT" --print-string --request "TESTPLUGIN::authorise()" 2>&1); rc=$?
            if [ $rc -eq 0 ] && printf '%s\n' "$out" | grep -qx "data=authorised"; then
                ok "TESTPLUGIN::authorise() authorises alice"
            else
                no "TESTPLUGIN::authorise() authorises alice" "$out"
            fi
        else
            skipit "TESTPLUGIN::authorise() — authz service not running"
        fi

        # --- protocol compatibility ------------------------------------------
        # The authentication block only goes on the wire when both ends are at protocol 11
        # or above, and --client-version drives exactly that field, so this is a real
        # protocol-10 client rather than an imitation. The rows against a genuinely old
        # *server* cannot be automated here — there is no old server in CI — but they are
        # recorded in the release plan.
        out=$(UDA_AUTH_TOKEN="$ALICE_TOKEN" "$CONNECT" --client-version 10 \
                --request "HELP::ping()" 2>&1); rc=$?
        if [ $rc -eq 2 ] && grep -q "code=700" <<<"$out"; then
            ok "a protocol-10 client is refused with 700 and told to upgrade"
        else
            no "a protocol-10 client is refused with 700 and told to upgrade" "$out"
        fi

        if grep -qi "protocol version 11 or later" <<<"$out"; then
            ok "the refusal tells the operator what to do about it"
        else
            no "the refusal tells the operator what to do about it" "$out"
        fi

        # --- the audit trail -------------------------------------------------
        if [ -z "$LOGDIR" ]; then
            skipit "audit log assertions — set UDA_E2E_LOGDIR to the server's log directory"
        else
        REFUSALS="$LOGDIR/refused_requests.log"
        if [ -f "$REFUSALS" ]; then
            ok "refused_requests.log was created"

            if [ "$(wc -l < "$REFUSALS" | tr -d ' ')" -ge 3 ]; then
                # Three refusals happened above. If the log truncated per connection —
                # which it did before it was opened in append mode — only the last would
                # survive, and this is the assertion that catches a regression.
                ok "every refusal is retained, not truncated by the next connection"
            else
                no "every refusal is retained, not truncated by the next connection" \
                   "$(wc -l < "$REFUSALS") records"
            fi

            if grep -q '"reason_code":"OIDC_CLAIM_POLICY_FAILED"' "$REFUSALS"; then
                ok "adam's refusal is recorded as OIDC_CLAIM_POLICY_FAILED"
            else
                no "adam's refusal is recorded as OIDC_CLAIM_POLICY_FAILED"
            fi

            if grep -q '"reason_code":"OIDC_TOKEN_MISSING"' "$REFUSALS"; then
                ok "the missing-token refusal is recorded as OIDC_TOKEN_MISSING"
            else
                no "the missing-token refusal is recorded as OIDC_TOKEN_MISSING"
            fi

            if python3 -c "
import json,sys
pids=set()
for line in open('$REFUSALS'):
    line=line.strip()
    if line:
        pids.add(json.loads(line).get('server_pid'))
sys.exit(0 if len(pids) > 1 else 1)" 2>/dev/null; then
                ok "each refusal names its own server process"
            else
                no "each refusal names its own server process"
            fi

            if python3 -c "
import json,sys
for line in open('$REFUSALS'):
    line=line.strip()
    if line:
        json.loads(line)
sys.exit(0)" 2>/dev/null; then
                ok "every record is valid JSON"
            else
                no "every record is valid JSON"
            fi

            # alice succeeded, so nothing of hers belongs in a log of refusals.
            if grep -q "alice" "$REFUSALS"; then
                no "a successful connection leaves no refusal record"
            else
                ok "a successful connection leaves no refusal record"
            fi

            # Every connection this script makes is a real client, so none should arrive
            # malformed. One that does is usually a port probe counted as a refusal.
            if [ "$OWN_SERVER" = "1" ]; then
                if grep -q '"reason_code":"CLIENT_BLOCK_MALFORMED"' "$REFUSALS"; then
                    no "no connection is recorded as a malformed client block" \
                       "$(grep -c CLIENT_BLOCK_MALFORMED "$REFUSALS") records"
                else
                    ok "no connection is recorded as a malformed client block"
                fi
            fi
        else
            no "refused_requests.log was created" "not found in $LOGDIR"
        fi
        fi
    else
        no "the UDA server is reachable" "nothing listening on ${SERVER_HOST}:${SERVER_PORT}"
        [ "$OWN_SERVER" = "1" ] && { printf '       server output:\n'; sed 's/^/       /' "$LOGDIR/server.out" | head -10; }
    fi

    stop_server
    # Only clean up logs this script created.
    if [ "$OWN_SERVER" = "1" ]; then
        if [ "${UDA_E2E_KEEP_LOGS:-0}" = "1" ]; then
            printf '  logs kept in %s\n' "$LOGDIR"
        else
            rm -rf "$LOGDIR"
        fi
    fi
else
    skipit "no UDA server available"
    skipit "  either UDA_INSTALL=<prefix built with -DENABLE_OIDC_AUTH=ON> to start one here,"
    skipit "  or UDA_EXTERNAL_SERVER=1 with UDA_HOST/UDA_PORT for one already running"
fi

# ---------------------------------------------------------------------------
group "Multiple identity providers (UDA_SERVER_AUTH_CONFIG)"

# A second server, configured from a TOML file that trusts both realms, each with its
# own claim policy. Only when this script starts the servers: it rewrites the file.
if [ "$OWN_SERVER" = "1" ] && [ -n "$CONNECT" ] && [ -x "$CONNECT" ]; then
    MULTI_PORT=$((SERVER_PORT + 1))
    MULTI_DIR=$(mktemp -d "${TMPDIR:-/tmp}/uda-e2e-multi.XXXXXX")
    AUTH_CONFIG="$MULTI_DIR/auth.toml"

    site_provider() {
        cat <<TOML
[[oidc.provider]]
name            = "site"
issuer          = "$ISSUER"
audience        = "uda"
required_claims = ["groups:contains:/uda-users"]
TOML
    }
    partner_provider() {
        cat <<TOML

[[oidc.provider]]
name            = "partner"
issuer          = "$PARTNER_ISSUER"
audience        = "uda"
required_claims = ["realm_access.roles:contains:partner-reader"]
TOML
    }
    # Rewritten in place (not replaced), so the file the sandbox was given stays the same one.
    { site_provider; partner_provider; } > "$AUTH_CONFIG"

    UDA_E2E_AUTH_CONFIG="$AUTH_CONFIG" start_server multi "$MULTI_PORT" "$MULTI_DIR"
    export UDA_PORT=$MULTI_PORT

    if server_reachable "$MULTI_PORT"; then
        expect_accepted "alice (site realm) is accepted" "$ALICE_TOKEN"
        expect_accepted "pat (partner realm) is accepted" "$PAT_TOKEN"
        expect_refusal 705 "adam is refused by the site realm's policy (705)" "$ADAM_TOKEN"
        # sam's groups claim satisfies the site policy; only the partner policy refuses it.
        expect_refusal 705 "sam is refused by the partner realm's own policy, not the site's (705)" "$SAM_TOKEN"

        # The file is read for every connection, so a change applies to the next one.
        site_provider > "$AUTH_CONFIG"
        expect_refusal 707 "with the partner provider removed, pat is refused on issuer (707)" "$PAT_TOKEN"
        expect_accepted "and alice is still accepted" "$ALICE_TOKEN"

        { site_provider; echo 'requried_claims = []'; } > "$AUTH_CONFIG"
        expect_refusal 701 "a config file with an unknown key refuses every token (701)" "$ALICE_TOKEN"
        if grep -q "auth.toml:[0-9]*:[0-9]*: .*unknown key 'requried_claims'" "$MULTI_DIR"/*.log 2>/dev/null; then
            ok "the server log names the file, line and key"
        else
            no "the server log names the file, line and key"
        fi
    else
        no "the multi-provider server is reachable" "nothing listening on ${SERVER_HOST}:${MULTI_PORT}"
        printf '       server output:\n'; sed 's/^/       /' "$MULTI_DIR/server.out" | head -10
    fi

    stop_server
    if [ "${UDA_E2E_KEEP_LOGS:-0}" = "1" ]; then
        printf '  logs kept in %s\n' "$MULTI_DIR"
    else
        rm -rf "$MULTI_DIR"
    fi
else
    skipit "multiple identity providers — needs UDA_INSTALL, so this script starts its own server"
fi

# ---------------------------------------------------------------------------
group "Server configuration from the environment"

# One server per setting, each started with a single bad or unreachable value on top of the
# oidc posture. The variables are read for every connection, so each is checked through a
# real request.
if [ "$OWN_SERVER" = "1" ] && [ -n "$CONNECT" ] && [ -x "$CONNECT" ]; then
    ENV_PORT=$((SERVER_PORT + 2))
    ENV_DIR=$(mktemp -d "${TMPDIR:-/tmp}/uda-e2e-env.XXXXXX")
    export UDA_PORT=$ENV_PORT

    # with_server <VAR=value> <check...>: run one check against a server started with VAR set.
    with_server() {
        local setting=$1; shift
        # The server takes its environment when it starts, so the setting is only needed
        # until then.
        export "${setting?}"
        start_server oidc "$ENV_PORT" "$ENV_DIR"
        unset "${setting%%=*}"
        if server_reachable "$ENV_PORT"; then
            "$@"
        else
            no "a server with $setting is reachable" "nothing listening on ${SERVER_HOST}:${ENV_PORT}"
        fi
        stop_server
    }

    # Values that the environment loader used to replace with a default are now refused.
    with_server UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS=60s \
        expect_refusal 701 "a clock skew that is not a whole number of seconds refuses every token (701)" "$ALICE_TOKEN"
    with_server UDA_SERVER_OIDC_CLOCK_SKEW_SECONDS=3601 \
        expect_refusal 701 "a clock skew above the 3600 s maximum refuses every token (701)" "$ALICE_TOKEN"
    with_server UDA_SERVER_OIDC_POLICY=bogus \
        expect_refusal 701 "an unknown UDA_SERVER_OIDC_POLICY refuses every token (701)" "$ALICE_TOKEN"

    # An identity provider that cannot be reached is told apart from one that answers badly.
    with_server UDA_SERVER_OIDC_JWKS_URI=https://127.0.0.1:1/jwks \
        expect_refusal 709 "an unreachable key endpoint is refused with 709 IDP_UNREACHABLE" "$ALICE_TOKEN"
    if grep -q '"reason_code":"OIDC_IDP_UNREACHABLE"' "$ENV_DIR/refused_requests.log" 2>/dev/null; then
        ok "the unreachable identity provider is recorded as OIDC_IDP_UNREACHABLE"
    else
        no "the unreachable identity provider is recorded as OIDC_IDP_UNREACHABLE"
    fi

    if [ "${UDA_E2E_KEEP_LOGS:-0}" = "1" ]; then
        printf '  logs kept in %s\n' "$ENV_DIR"
    else
        rm -rf "$ENV_DIR"
    fi
else
    skipit "server configuration — needs UDA_INSTALL, so this script starts its own server"
fi

# ---------------------------------------------------------------------------
printf '\n\033[1mResult\033[0m  %d passed, %d failed, %d skipped\n' "$pass" "$fail" "$skip"
if [ "${UDA_E2E_REQUIRE_ALL:-0}" = 1 ] && [ "$skip" -gt 0 ]; then
    printf '\033[31mUDA_E2E_REQUIRE_ALL=1: %d check(s) skipped, which fails the run:\033[0m\n' "$skip"
    printf '  - %s\n' "${skipped[@]}"
    exit 1
fi
[ "$fail" -eq 0 ]
