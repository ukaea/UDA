import argparse
import multiprocessing

import pyuda


def request_help(server, port):
    pyuda.Client.server = server
    pyuda.Client.port = port
    client = pyuda.Client()
    print(client.get('help::help()'))


def main():
    parser = argparse.ArgumentParser(description='Request UDA help from a spawned worker.')
    parser.add_argument('server', help='UDA server hostname or IP address')
    parser.add_argument('port', type=int, help='UDA server port')
    parser.add_argument('--timeout', type=float, default=10, help='Worker timeout in seconds')
    args = parser.parse_args()

    context = multiprocessing.get_context('spawn')
    worker = context.Process(target=request_help, args=(args.server, args.port))
    worker.start()
    try:
        worker.join(args.timeout)
        if worker.is_alive():
            raise SystemExit(f'UDA worker timed out after {args.timeout:g} seconds')
        if worker.exitcode != 0:
            raise SystemExit(f'UDA worker exited with status {worker.exitcode}')
    finally:
        if worker.is_alive():
            worker.kill()
            worker.join()
        worker.close()


if __name__ == '__main__':
    main()
