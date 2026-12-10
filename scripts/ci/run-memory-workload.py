"""Run repeated requests against one Linux UDA server worker."""

import argparse
import os
from pathlib import Path
import socket
import subprocess


STANDARD = (
    "HELP::help()",
    "TESTPLUGIN::scalartest()",
    "TESTPLUGIN::array1dtest()",
    "TESTPLUGIN::test9()",
)
CAPNP = (
    "TESTPLUGIN::capnp()",
    "TESTPLUGIN::capnp_complex()",
    "TESTPLUGIN::capnp_nested()",
    "TESTPLUGIN::capnp_long()",
)


def run(build, output, requests, tool):
    source = build / "source"
    server = source / "server" / "uda_server"
    cli = source / "bin" / "uda_cli"
    plugins = source / "plugins"
    output.mkdir(parents=True, exist_ok=True)
    scratch = output / "scratch"
    scratch.mkdir(exist_ok=True)

    config = output / "plugins.conf"
    config.write_text(
        "HELP,function,helpPlugin,help/libhelp_plugin.so,*,1,0,1,Help,HELP::help()\n"
        "TESTPLUGIN,function,testplugin,testplugin/libtestplugin_plugin.so,*,1,0,1,"
        "Test data,TESTPLUGIN::scalartest()\n"
    )
    batch = output / "requests.txt"
    batch.write_text("".join(f"{request}\n" for request in requests))

    libraries = [str(source / "client"), str(plugins)]
    if os.environ.get("LD_LIBRARY_PATH"):
        libraries.append(os.environ["LD_LIBRARY_PATH"])
    env = {key: value for key, value in os.environ.items() if not key.startswith("UDA_")}
    env.update(
        LD_LIBRARY_PATH=":".join(libraries),
        UDA_LOG=str(output),
        UDA_LOG_LEVEL="ERROR",
        UDA_LOG_MODE="a",
        UDA_PLUGIN_CONFIG=str(config),
        UDA_PLUGIN_DIR=str(plugins),
        UDA_PLUGIN_FAIL_ON_LOAD="1",
        UDA_PLUGIN_REDIRECT_DIR=str(scratch),
        UDA_SERVER_SSL_AUTHENTICATE="OFF",
        UDA_CLIENT_SSL_AUTHENTICATE="OFF",
    )
    command = [server]
    if tool == "memcheck":
        command[:0] = [
            "valgrind", "--tool=memcheck", "--leak-check=full", "--show-leak-kinds=all",
            "--errors-for-leak-kinds=definite,possible", "--error-exitcode=99",
            "--keep-debuginfo=yes", f"--log-file={output / 'memcheck.log'}",
        ]
    elif tool == "massif":
        command[:0] = [
            "valgrind", "--tool=massif", "--time-unit=B", "--detailed-freq=1",
            "--peak-inaccuracy=0.0", "--keep-debuginfo=yes",
            f"--massif-out-file={output / 'massif.out'}",
        ]

    client_log = output / "client.log"
    client_error_log = output / "client.stderr.log"
    server_log = output / "server.log"
    with (socket.socket() as listener, client_log.open("w") as client_stdout,
          client_error_log.open("w") as client_stderr,
          server_log.open("w") as server_stderr):
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        listener.settimeout(15)
        port = listener.getsockname()[1]
        client = subprocess.Popen(
            [cli, "--host", "127.0.0.1", "--port", str(port), "--batch-file", batch],
            env=env, stdout=client_stdout, stderr=client_stderr,
        )
        worker = None
        try:
            connection, _ = listener.accept()
            with connection:
                worker = subprocess.Popen(
                    command, env=env, stdin=connection, stdout=subprocess.DEVNULL, stderr=server_stderr,
                )
            client_status = client.wait(timeout=180)
            server_status = worker.wait(timeout=30)
        except (TimeoutError, subprocess.TimeoutExpired) as error:
            raise RuntimeError(f"Timed out waiting for the workload. See {output} for logs.") from error
        finally:
            for process in (client, worker):
                if process is not None and process.poll() is None:
                    process.kill()
                    process.wait()

    # The CLI's batch mode can exit successfully after individual requests fail.
    with client_log.open(errors="replace") as log:
        attempted = 0
        errors = []
        for line in log:
            if line.startswith("request: "):
                attempted += 1
            if line.startswith(("error: ", "UDA error: ", "Cap'n Proto not enabled")):
                errors.append(line.rstrip())
    if client_status or server_status or errors or attempted != len(requests):
        request_errors = "".join(f"\n{error}" for error in errors[:5])
        raise RuntimeError(
            f"Client exited {client_status}, server exited {server_status}, attempted {attempted}/{len(requests)}"
            f"{request_errors}\nSee {output} for logs."
        )
    print(f"Completed {len(requests)} requests on one UDA connection using {tool}. Reports in {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--tool", choices=("native", "memcheck", "massif"), default="native")
    parser.add_argument("--workload", choices=("mixed", "standard", "capnp"), default="mixed")
    parser.add_argument("--rounds", type=int, default=25)
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("--rounds must be positive")
    requests = {"mixed": STANDARD + CAPNP, "standard": STANDARD, "capnp": CAPNP}[args.workload]
    run(args.build.resolve(), args.output.resolve(), requests * args.rounds, args.tool)


if __name__ == "__main__":
    main()
