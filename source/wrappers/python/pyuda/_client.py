from __future__ import (division, print_function, absolute_import)

import cpyuda

from ._signal import Signal
from ._string import String
from ._structured import StructuredData
from ._video import Video
from ._tree import Tree
from ._version import __version__

from six import with_metaclass
import logging
import math
from progress.bar import Bar
from collections.abc import Iterable
import sys
try:
    from enum import Enum
except ImportError:
    Enum = object
from warnings import warn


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
    def server(cls):
        return cpyuda.get_server_host_name()

    @server.setter
    def server(cls, value):
        cpyuda.set_server_host_name(value)


def _probe_connection(server, port):
    try:
        Client.server = server
        Client.port = port
        result = cpyuda.get_data("help::help()", "")
        return result.error_code() == 0 and result.is_string()
    except cpyuda.UDAException:
        return False


def _send_connection_result(server, port, sender):
    with sender:
        sender.send(_probe_connection(server, port))


class Client(with_metaclass(ClientMeta, object)):
    """
    A class representing the UDA client.

    This is a pythonic wrapper around the low level c_uda.Client class which contains the wrapped C++ calls to
    UDA.
    """
    __metaclass__ = ClientMeta

    def __init__(self, debug_level=logging.ERROR):
        self.version = __version__
        assert self.version == cpyuda.get_build_version().decode(), "mismatching pyuda and c-library versions"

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
            result_str = result.data().tostring()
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

    def get_batch(self, signals, sources, time_first=False, time_last=False, **kwargs):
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
        results = cpyuda.get_data_batch(signals, sources)
        signals = []
        for result in results:
            signals.append(self._unpack(result, time_first, time_last))
        return signals

    def get(self, signal, source="", time_first=False, time_last=False, **kwargs):
        """
        UDA get data method.

        :param signal: the name of the signal to get
        :param source: the source of the signal
        :param kwargs: additional optional keywords for geometry data
        :return: a subclass of pyuda.Data
        """
        # Standard signal
        result = cpyuda.get_data(str(signal), str(source))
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
    def close_connection(cls):
        cpyuda.close_connection()

    @classmethod
    def reset_connection(cls):
        cpyuda.close_connection()

    @classmethod
    def test_connection(cls, timeout=1):
        """Probe the configured endpoint in a fresh process, raising on timeout."""
        import multiprocessing
        import subprocess

        server, port = cls.server, cls.port
        main = sys.modules['__main__']
        if getattr(main, '__spec__', None) is None and (getattr(main, '__file__', None) or '').startswith('<'):
            # Python cannot re-import a script read from stdin when spawning a worker.
            try:
                probe = subprocess.run(
                    [sys.executable, '-c',
                     'import sys; from pyuda._client import _probe_connection; '
                     'sys.exit(0 if _probe_connection(sys.argv[1], int(sys.argv[2])) else 1)',
                     server, str(port)],
                    timeout=timeout,
                )
                return probe.returncode == 0
            except subprocess.TimeoutExpired:
                raise TimeoutError("Connection test timed out after %1.2f seconds" % timeout) from None

        context = multiprocessing.get_context('spawn')
        receiver, sender = context.Pipe(duplex=False)
        with receiver, sender:
            worker = context.Process(target=_send_connection_result, args=(server, port, sender))
            worker.start()
            sender.close()
            try:
                worker.join(timeout)
                if worker.is_alive():
                    raise TimeoutError("Connection test timed out after %1.2f seconds" % timeout)
                if worker.exitcode != 0:
                    return False
                # The worker sends only one boolean, which fits in the pipe before it exits.
                try:
                    return receiver.poll() and receiver.recv() is True
                except EOFError:
                    return False
            finally:
                if worker.is_alive():
                    worker.kill()
                    worker.join()
                worker.close()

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
