#!/usr/bin/env python3
"""Small-request latency of HELP::ping() against a running UDA server (uda-8xg.15 acceptance).

usage: socket_latency.py <libuda_client.{so,dylib}> <port> <samples> <gap-seconds> [host]

Run against a server started under the same environment (for example through test/e2e/keycloak/inetd_shim.py
--server <build>/source/server/uda_server --port <port>), once per build under comparison, alternating, at gap 1.0 (1
request per second) and gap 0 (back to back). Prints the median, 95th percentile and minimum, in ms. The first three
requests are discarded. Acceptance: the median at 1 request per second is no more than 1 ms above the baseline build.
"""
import ctypes, statistics, sys, time

lib, port, n, gap = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), float(sys.argv[4])
host = sys.argv[5] if len(sys.argv) > 5 else "127.0.0.1"
u = ctypes.CDLL(lib, mode=ctypes.RTLD_GLOBAL)
u.idamGetAPIWithHost.argtypes = [ctypes.c_char_p] * 3 + [ctypes.c_int]
u.getIdamErrorCode.argtypes = [ctypes.c_int]
u.udaFree.argtypes = [ctypes.c_int]
samples = []
for i in range(n + 3):
    t0 = time.perf_counter()
    h = u.idamGetAPIWithHost(b"HELP::ping()", b"", host.encode(), port)
    dt = (time.perf_counter() - t0) * 1000
    if h < 0 or u.getIdamErrorCode(h) != 0:
        sys.exit("request failed")
    u.udaFree(h)
    if i >= 3:
        samples.append(dt)
    if gap:
        time.sleep(gap)
samples.sort()
print("n=%d median=%.3f p95=%.3f min=%.3f ms" % (len(samples), statistics.median(samples), samples[int(len(samples) * 0.95)], samples[0]))
