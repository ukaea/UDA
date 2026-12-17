#!/usr/bin/env bash
set -euo pipefail

# Mint an access token from the disposable uda-test realm.
# Prints only the token, so it can be captured directly into UDA_AUTH_TOKEN.
#
#   ./mint-token.sh alice     # authorised: in the uda-user role and the /uda-users group
#   ./mint-token.sh adam      # authenticated but NOT authorised: in neither
#   ./mint-token.sh service   # client-credentials service account
#   ./mint-token.sh pat       # uda-partner realm: has the partner-reader role
#   ./mint-token.sh sam       # uda-partner realm: in that realm's /uda-users group, no role

mode=${1:-alice}
base_url=${KEYCLOAK_URL:-https://${KEYCLOAK_HOST:-localhost}:${KEYCLOAK_PORT:-8443}}
# Keycloak is served over HTTPS with the rig's test CA: curl trusts it through CURL_CA_BUNDLE when the caller has not set one.
_certdir=${UDA_E2E_CERTDIR:-$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/certs}
[ -z "${CURL_CA_BUNDLE:-}" ] && [ -s "$_certdir/ca.pem" ] && export CURL_CA_BUNDLE="$_certdir/ca.pem"
realm=${KEYCLOAK_REALM:-uda-test}
client_id=${KEYCLOAK_CLIENT_ID:-uda-client}
client_secret=${KEYCLOAK_CLIENT_SECRET:-uda-test-secret}

case "$mode" in
  alice)
    grant_args=(
      --data-urlencode grant_type=password
      --data-urlencode "username=${KEYCLOAK_USERNAME:-alice}"
      --data-urlencode "password=${KEYCLOAK_PASSWORD:-alice-test-password}"
    )
    ;;
  adam)
    grant_args=(
      --data-urlencode grant_type=password
      --data-urlencode username=adam
      --data-urlencode password=adam-test-password
    )
    ;;
  user)
    # Backwards-compatible alias for alice.
    grant_args=(
      --data-urlencode grant_type=password
      --data-urlencode "username=${KEYCLOAK_USERNAME:-alice}"
      --data-urlencode "password=${KEYCLOAK_PASSWORD:-alice-test-password}"
    )
    ;;
  service)
    grant_args=(--data-urlencode grant_type=client_credentials)
    ;;
  pat|sam)
    # The second identity provider: a separate realm, so a separate issuer and keys.
    realm=${KEYCLOAK_PARTNER_REALM:-uda-partner}
    client_secret=${KEYCLOAK_PARTNER_CLIENT_SECRET:-partner-test-secret}
    grant_args=(
      --data-urlencode grant_type=password
      --data-urlencode "username=$mode"
      --data-urlencode "password=$mode-test-password"
    )
    ;;
  *)
    printf 'Usage: %s [alice|adam|service|pat|sam]\n' "$0" >&2
    exit 2
    ;;
esac

curl --fail-with-body --silent --show-error --max-time 30 \
  --user "$client_id:$client_secret" \
  "${grant_args[@]}" \
  "${base_url%/}/realms/$realm/protocol/openid-connect/token" \
  | jq --exit-status --raw-output '.access_token | select(type == "string" and length > 0)'
