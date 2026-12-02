FROM quay.io/keycloak/keycloak:26.7.4

COPY uda-test-realm.json /opt/keycloak/data/import/uda-test-realm.json
# A second, independent realm: the other identity provider in the multi-provider tests.
COPY uda-partner-realm.json /opt/keycloak/data/import/uda-partner-realm.json

EXPOSE 8080

CMD ["start-dev", "--import-realm"]
