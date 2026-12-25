from __future__ import (division, print_function, absolute_import)

import cpyuda

from ._signal import Signal
from ._string import String
from ._structured import StructuredData
from ._video import Video
from ._tree import Tree
from ._version import __library_version__, __version__

from six import with_metaclass
import logging
import math
from progress.bar import Bar
from collections import deque, namedtuple
from collections.abc import Iterable
import json
import os
import queue
import socket
import subprocess
import sys
import threading
import time
try:
    from enum import Enum
except ImportError:
    Enum = object
from warnings import warn


# The outcome of one request of get_batch(errors="collect"): exactly one of data and error is not None.
# The request's metadata, if the get_meta property is set, is data.meta.
BatchItem = namedtuple("BatchItem", "data error")

# Client.test_connection: the longest to wait for the helper interpreter to start and import pyuda
_TEST_CONNECTION_START_TIMEOUT = 60

# The program run by Client.test_connection in a fresh interpreter (argv: sys.path as JSON, host, port). It runs with -I
# (no current directory or user site on the path, no PYTHON* variables), so the path is set from the caller's before
# anything is imported.
_TEST_CONNECTION_SCRIPT = (
    "import json, sys\n"
    "sys.path[:] = json.loads(sys.argv[1])\n"
    "import cpyuda, pyuda\n"
    "pyuda.Client.server = sys.argv[2]\n"
    "pyuda.Client.port = int(sys.argv[3])\n"
    "print('ready', flush=True)\n"
    "try:\n"
    "    print('answer', bool(cpyuda.get_data('help::help()', '').is_string()), flush=True)\n"
    "except BaseException:\n"
    "    print('answer', False, flush=True)\n"
)


class ClientMeta(type):
    """
    Metaclass used to add class level properties
    """
    def __init__(cls, what, bases=None, dict=None):
        type.__init__(cls, what, bases, dict)

    @property
    def port(cls):
        return cpyuda.get_server_port()

    @port.setter
    def port(cls, value):
        cpyuda.set_server_port(value)

    @property
    def interruptible(cls):
        """
        When Ctrl-C aborts a blocked request: False (default) never, "main" when Ctrl-C would
        raise KeyboardInterrupt in the requesting thread, True on any thread.
        See cpyuda.set_interrupt_cancel; PYUDA_INTERRUPT_CANCEL sets the initial mode.
        """
        return cpyuda.get_interrupt_cancel()

    @interruptible.setter
    def interruptible(cls, value):
        cpyuda.set_interrupt_cancel(value)

    @property
    def server(cls):
        return cpyuda.get_server_host_name()

    @server.setter
    def server(cls, value):
        cpyuda.set_server_host_name(value)
        ClientMeta._server_as_set = value

    # The name last given to `server`. After a connection, `server` has it without an SSL:// prefix
    _server_as_set = None

    def _server_for_new_process(cls):
        """The server name with which another process asks for TLS if this one does"""
        name = cls.server
        given = ClientMeta._server_as_set or os.environ.get("UDA_HOST", "")
        return given if given.lower() == "ssl://" + name.lower() else name


class Client(with_metaclass(ClientMeta, object)):
    """
    A class representing the UDA client.

    This is a pythonic wrapper around the low level c_uda.Client class which contains the wrapped C++ calls to
    UDA.
    """
    __metaclass__ = ClientMeta

    def __init__(self, debug_level=logging.ERROR):
        self.version = __version__
        assert __library_version__ == cpyuda.get_build_version().decode(), "mismatching pyuda and c-library versions"

        logging.basicConfig(level=debug_level)
        self.logger = logging.getLogger(__name__)

        self._registered_subclients = {}

        try:
            from mast.geom import GeomClient
            from mast import MastClient
            self._registered_subclients['geometry'] = GeomClient(self)
            self._registered_subclients['geometry_signal_mapping'] = GeomClient(self)
            self._registered_subclients['get_images'] = MastClient(self)
            self._registered_subclients['get_shot_date_time'] = MastClient(self)
            self._registered_subclients['latest_shot'] = MastClient(self)
            self._registered_subclients['latest_source_pass'] = MastClient(self)
            self._registered_subclients['latest_source_pass_in_range'] = MastClient(self)            
            self._registered_subclients['listGeomSignals'] = GeomClient(self)
            self._registered_subclients['listGeomGroups'] = GeomClient(self)
            self._registered_subclients['list'] = MastClient(self)
            self._registered_subclients['list_archive_files'] = MastClient(self)
            self._registered_subclients['list_archive_file_info'] = MastClient(self)
            self._registered_subclients['list_archive_directories'] = MastClient(self)
            self._registered_subclients['list_file_signals'] = MastClient(self)            
            self._registered_subclients['list_signals'] = MastClient(self)
            self._registered_subclients['put'] = MastClient(self)
            self._registered_subclients['list_shots'] = MastClient(self)
        except ImportError:
            pass

    def get_file(self, source_file, output_file=None, chunk_size=1):
        """
        Retrieve file using bytes plugin and write to file
        :param str      source_file: the full path to the file
        :param str|None output_file: the name of the output file
        :param int      chunk_size: download chunk size in MB, set to 0 to download the file in one chunk
        :return:
        """
        if chunk_size < 0:
            raise ValueError("chunk_size must not be negative")

        # bytes::size() function won't exist in some old servers,
        # check for compatible plugin version.
        # automatic versioning was introduced for bytes plugin
        # in release 2.8.1, this changed the return type from int to str
        result = cpyuda.get_data("bytes::version()", "")
        if not result.is_string():
            chunk_size = 0

        if chunk_size:
            result = cpyuda.get_data("bytes::size(path={path})".format(path=source_file), "")
            size = result.data()
            chunk_size = int(chunk_size * 1024 * 1024)
            count = 0
            steps = math.ceil(size / chunk_size)
            bar = Bar('Downloading', max=steps, suffix='%(percent)d%%')
            with open(output_file, 'wb') as f_out:
                while count < size:
                    result = cpyuda.get_data("bytes::read(path={path}, max_bytes={max_bytes}, offset={offset}, /opaque)".format(path=source_file, max_bytes=chunk_size, offset=count), "")
                    data = result.data()
                    count += data.size
                    data.tofile(f_out)
                    bar.next()
            print(flush=True)
        else:
            result = cpyuda.get_data("bytes::read(path={path}, /opaque)".format(path=source_file), "")

            with open(output_file, 'wb') as f_out:
                result.data().tofile(f_out)

        return

    def get_text(self, source_file):
        """
        Retrive a text file using the bytes plugin and decode as string
        :param source_file: the full path to the file
        :return:
        """

        result = cpyuda.get_data("bytes::read(path=%s)" % source_file, "")

        if sys.version_info[0] <= 2:
            result_str = result.data().tobytes()
        else:
            result_str = result.data().tobytes().decode('utf-8')
        return result_str

    @classmethod
    def _unpack(cls, result, time_first, time_last):
        if result.error_code() != 0:
            if result.error_message():
                raise cpyuda.ServerException(result.error_message().decode())
            else:
                raise cpyuda.ServerException("Unknown server error")

        if result.is_tree():
            tree = result.tree()
            if tree.data()['type'] == 'VIDEO':
                return Video(StructuredData(tree))
            else:
                return StructuredData(tree.children()[0])
        elif result.is_string() and result.rank() <= 1:
            return String(result)
        elif result.is_capnp():
            return Tree(result.capnp_tree())

        signal = Signal(result)

        if time_first:
            signal.set_time_first()
        elif time_last:
            signal.set_time_last()

        return signal

    def get_batch(self, signals, sources, time_first=False, time_last=False, cancellable=False, errors=None,
                  **kwargs):
        """
        Get several signals in a single request to the server.

        :param errors: what to do when a request fails; applies to this call only
            None (default): the original all-or-nothing batch, unchanged: the same reply layout, results and exceptions
            as before, with any server. With get_meta, every result has the metadata of the last request.
            "raise": all or nothing, as None, but a failed request raises a BatchServerError or BatchClientError, a
            ServerException or ClientException (as get() would raise for it) that also says which request failed: its
            index, signal and source; and with get_meta each result has its own request's metadata. Without get_meta
            it works with older servers, as None does; with get_meta and more than one request it needs protocol
            version 11 on client and server, and otherwise raises ServerException with code UDA_BATCH_UNSUPPORTED
            (18006).
            "collect": returns a BatchItem(data, error) for every request, in order; a failed request has the
            exception it would have raised, not raised, in error. Needs protocol version 11 or later on client and
            server, and otherwise raises ServerException with code UDA_BATCH_UNSUPPORTED (18006).
        :param cancellable: see get(); cancel() aborts the whole batch, whichever the policy
        :raises CancelledException: if the batch was aborted with Client.cancel()
        """
        if errors not in (None, "raise", "collect"):
            raise ValueError("errors must be None, 'raise' or 'collect'")
        if not isinstance(signals, Iterable) or isinstance(signals, str):
            raise ValueError("first argument must be a non-string iterable collection")
        if isinstance(sources, str):
            sources = [sources] * len(signals)
        else:
            try:
                sources = [str(s) for s in sources]
            except TypeError:
                sources = [str(sources)] * len(signals)
        if len(signals) != len(sources):
            raise ValueError("arguments must have the same number of elements")
        results = cpyuda.get_data_batch(signals, sources, collect=None if errors is None else errors == "collect",
                                         cancellable=cancellable)
        if errors != "collect":
            return [self._unpack(result, time_first, time_last) for result in results]
        batch = []
        for result in results:
            if isinstance(result, cpyuda.BatchError):
                batch.append(BatchItem(None, result))
            else:
                data = self._unpack(result, time_first, time_last)
                batch.append(BatchItem(data, None))
        return batch

    def get(self, signal, source="", time_first=False, time_last=False, cancellable=False, **kwargs):
        """
        UDA get data method.

        :param signal: the name of the signal to get
        :param source: the source of the signal
        :param cancellable: allow another thread to abort this request with Client.cancel();
            while it runs, other threads must not use pyuda except to call Client.cancel()
        :param kwargs: additional optional keywords for geometry data
        :return: a subclass of pyuda.Data
        :raises CancelledException: if the request was aborted with Client.cancel()
        """
        # Standard signal
        result = cpyuda.get_data(str(signal), str(source), cancellable=cancellable)
        return self._unpack(result, time_first, time_last)

    def __getattr__(self, item):
        if item in self._registered_subclients:
            return getattr(self._registered_subclients[item], item)

        raise AttributeError("%s method not found in registered subclients" % item)

    @classmethod
    def get_property(cls, prop):
        return cpyuda.get_property(prop)

    @classmethod
    def set_property(cls, prop, value=None):
        cpyuda.set_property(prop, value)

    @classmethod
    def cancel(cls):
        """
        Abort the server session that a cancellable get() in another thread is using.

        That get() raises CancelledException and the next request reconnects. The
        whole session is aborted, including every request of a batch. The server
        is stopped promptly when it runs per connection (xinetd or systemd), but
        not through SSH tunnels or proxies that drop TCP urgent data.

        A request whose reply had already been read when the cancel arrived returns its data.

        :return: True if an abort was initiated, False if there was nothing to abort
        """
        return cpyuda.cancel() == 1

    @classmethod
    def close_connection(cls):
        cpyuda.close_connection()

    @classmethod
    def reset_connection(cls):
        cpyuda.close_connection()

    @classmethod
    def test_connection(cls, timeout=1):
        """Check that the configured server answers a UDA request (``help::help()``) within ``timeout`` seconds.

        The request is made by a fresh Python interpreter, so this neither uses nor changes the native client of the
        calling process and is safe before or after forking. The time it takes to start that interpreter and import
        pyuda is not counted against ``timeout`` (starting is limited separately to 60 seconds); ``timeout`` covers
        connecting to the server and its reply, which includes TLS and authentication if the server needs them.
        Returns True if the server answered and False if the request failed (protocol or authentication failure, a
        server without the HELP plugin). Raises TimeoutError if there was no reply in time. The native client keeps
        retrying a refused connection for several seconds, so a server that is down normally shows as a TimeoutError
        here: use test_tcp_connection() for a quick reachability check.

        Needs a Python interpreter to run: in a frozen application (PyInstaller and the like) or an embedded host
        where sys.executable is not Python it returns False with a warning (embedded hosts such as uWSGI or
        mod_wsgi are not supported). The helper runs isolated (-I), so user-site .pth hooks such as those of
        ``pip install --user -e`` are not processed; the caller's sys.path is passed to it instead.
        """
        if getattr(sys, "frozen", False):
            warn("Client.test_connection is not supported in a frozen application (sys.executable is the application)")
            return False
        if not sys.executable:
            warn("Client.test_connection needs a Python interpreter to run (sys.executable is empty)")
            return False
        # The helper's sys.path is the caller's, so a pyuda made importable at run time (sys.path.insert) is found; an
        # empty entry means the caller's current directory. It is not reordered: a directory moved ahead of the
        # standard library could let a file there shadow a stdlib module in the helper but not here.
        path = [entry or os.getcwd() for entry in sys.path]
        # env is passed explicitly as a copy of os.environ. Left to default, the child would inherit the process's C
        # environment, where the native client has setenv()'d variables such as UDA_SSL_INITIALISED; a child that
        # inherited that would believe SSL was already initialised and skip it. os.environ does not see those.
        try:
            proc = subprocess.Popen([sys.executable, "-I", "-c", _TEST_CONNECTION_SCRIPT, json.dumps(path),
                                     str(cls._server_for_new_process()), str(cls.port)],
                                    stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                    text=True, env=dict(os.environ))
        except OSError as ex:
            warn("Client.test_connection could not start %r: %s" % (sys.executable, ex))
            return False
        tail = deque(maxlen=20)
        lines = queue.Queue()

        def pump():
            for line in proc.stdout:
                line = line.strip()
                if line.startswith(("ready", "answer")):
                    lines.put(line)
                else:
                    tail.append(line)
            lines.put(None)

        threading.Thread(target=pump, daemon=True).start()

        def wait_for(expected, limit):
            deadline = time.monotonic() + limit
            while True:
                line = lines.get(timeout=max(0.0, deadline - time.monotonic()))
                if line is None:
                    return None
                if line.startswith(expected):
                    return line

        try:
            try:
                if wait_for("ready", _TEST_CONNECTION_START_TIMEOUT) is None:
                    # the interpreter could not start or import pyuda
                    warn("Client.test_connection: the helper interpreter exited before connecting: %s"
                         % " | ".join(tail))
                    return False
            except queue.Empty:
                raise TimeoutError("Connection test could not start a Python interpreter in %d seconds"
                                   % _TEST_CONNECTION_START_TIMEOUT) from None
            try:
                answer = wait_for("answer", timeout)
            except queue.Empty:
                raise TimeoutError("Connection test timed out after %1.2f seconds" % timeout) from None
            return answer == "answer True"
        finally:
            if proc.poll() is None:
                proc.kill()
            proc.wait()
            proc.stdout.close()

    @classmethod
    def test_tcp_connection(cls, timeout=1):
        """Check that the configured server accepts TCP connections within ``timeout`` seconds.

        This only tests that the server is reachable: it does not exercise the UDA protocol, TLS or
        authentication, and it does not use the native client. Returns False if the connection fails and raises
        TimeoutError if it times out. See also test_connection().
        """
        try:
            with socket.create_connection((cls.server, cls.port), timeout=timeout):
                return True
        except socket.timeout:
            raise TimeoutError("Connection test timed out after %1.2f seconds" % timeout) from None
        except OSError:
            return False

    @classmethod
    def query_server_version(cls):
        result = cpyuda.get_data("help::version()", "")
        if not result.is_string():
            warn("Server versions before 2.8.1 do not report their software version through this interface")
            return None
        return result.data()

    @classmethod
    def query_server_info(cls):
        software_version = cls.query_server_version()
        protocol_version = cpyuda.get_server_protocol_version()
        uuid = cpyuda.get_server_uuid()
        return {"software_version": software_version, "protocol_version": protocol_version,
                "uuid": uuid, "server": cls.server, "port": cls.port}
