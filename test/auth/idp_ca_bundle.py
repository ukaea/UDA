"""UDA_SERVER_OIDC_CA_BUNDLE (and the per-provider ca_bundle key): the CA that signed the identity provider's HTTPS
certificate, for the server's discovery and key fetches.

A mock issuer serves HTTPS with a certificate signed by a private test CA that no system store trusts. The server runs
once per connection (inetd style) with OIDC on. Checked:

  * no bundle: the request is refused, the identity provider could not be verified (702, discovery failed);
  * UDA_SERVER_OIDC_CA_BUNDLE=<the CA>: the request succeeds;
  * a bundle path that does not exist: refused as a configuration fault (701), and the client's message does not
    contain the path;
  * a provider's ca_bundle in the auth config file overrides the environment variable, in both directions.

usage: idp_ca_bundle.py <uda_server> <client library> <testplugin library>
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from handshake_token import Rig  # noqa: E402


def make_certs(root):
    ca_key, ca = root / "ca.key", root / "ca.pem"
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", str(ca_key), "-out", str(ca),
                    "-days", "2", "-subj", "/CN=uda-idp-test-ca"], check=True, capture_output=True)
    other_key, other = root / "other.key", root / "other.pem"
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", str(other_key), "-out",
                    str(other), "-days", "2", "-subj", "/CN=some-other-ca"], check=True, capture_output=True)
    (root / "san.cnf").write_text("subjectAltName=DNS:localhost,IP:127.0.0.1\n")
    subprocess.run(["openssl", "req", "-newkey", "rsa:2048", "-nodes", "-keyout", str(root / "idp.key"), "-out",
                    str(root / "idp.csr"), "-subj", "/CN=localhost"], check=True, capture_output=True)
    subprocess.run(["openssl", "x509", "-req", "-in", str(root / "idp.csr"), "-CA", str(ca), "-CAkey", str(ca_key),
                    "-CAcreateserial", "-out", str(root / "idp.pem"), "-days", "2", "-extfile", str(root / "san.cnf")],
                   check=True, capture_output=True)
    return ca, other, (str(root / "idp.pem"), str(root / "idp.key"))


def attempt(root, name, server, library, plugin, tls, env, toml=None):
    """One server per connection with this IdP environment; returns the first request's result."""
    work = root / name
    work.mkdir()
    rig = Rig(work, server, library, plugin, idp_tls=tls, extra_server_env=env, auth_toml=toml)
    try:
        return rig.get()
    finally:
        rig.close()


def integration(server, library, plugin):
    with tempfile.TemporaryDirectory(prefix="uda-idp-ca-") as temporary:
        root = Path(temporary)
        ca, other, tls = make_certs(root)
        args = (server, library, plugin, tls)

        result = attempt(root, "unset", *args, env={})
        assert abs(result["error"]) == 702, f"without a bundle the discovery fetch must fail (702): {result}"

        result = attempt(root, "set", *args, env={"UDA_SERVER_OIDC_CA_BUNDLE": str(ca)})
        assert result["error"] == 0, f"with the signing CA as the bundle the request must succeed: {result}"

        result = attempt(root, "other", *args, env={"UDA_SERVER_OIDC_CA_BUNDLE": str(other)})
        assert abs(result["error"]) == 702, f"a bundle that is not the signing CA must not be trusted: {result}"

        missing = str(root / "no-such-dir" / "bundle.pem")
        result = attempt(root, "missing", *args, env={"UDA_SERVER_OIDC_CA_BUNDLE": missing})
        assert abs(result["error"]) == 701, f"a bundle that does not exist is a configuration fault (701): {result}"
        assert "no-such-dir" not in result["message"], f"the client was told the path: {result['message']}"

        def toml(bundle):
            return lambda issuer: (f'[[oidc.provider]]\nname = "idp"\nissuer = "{issuer}"\naudience = "uda"\n'
                                   + (f'ca_bundle = "{bundle}"\n' if bundle else ""))

        result = attempt(root, "toml", *args, env={}, toml=toml(ca))
        assert result["error"] == 0, f"ca_bundle in the auth config file: {result}"

        result = attempt(root, "toml-over-env", *args, env={"UDA_SERVER_OIDC_CA_BUNDLE": str(other)}, toml=toml(ca))
        assert result["error"] == 0, f"the provider's ca_bundle overrides the environment variable: {result}"

        result = attempt(root, "env-default", *args, env={"UDA_SERVER_OIDC_CA_BUNDLE": str(ca)}, toml=toml(None))
        assert result["error"] == 0, f"the environment variable is the default for a provider with none: {result}"

        result = attempt(root, "env-over-toml-wrong", *args, env={"UDA_SERVER_OIDC_CA_BUNDLE": str(ca)}, toml=toml(other))
        assert abs(result["error"]) == 702, f"the provider's own (wrong) bundle must win over the environment: {result}"
    print("ok")
    return 0


if __name__ == "__main__":
    sys.exit(integration(*sys.argv[1:4]))
