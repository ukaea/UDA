cdef extern from *:
    """
    #ifdef _WIN32
    #include <process.h>
    #define pyuda_getpid _getpid
    #else
    #include <unistd.h>
    #define pyuda_getpid getpid
    #endif
    """
    long pyuda_getpid() noexcept


cdef long _client_pid = 0


cdef void check_client_pid() except *:
    global _client_pid
    cdef long pid = pyuda_getpid()
    if _client_pid == 0:
        _client_pid = pid
    elif _client_pid != pid:
        raise ClientException(
            "PyUDA native client state was initialized in another process. "
            "Use the 'spawn' start method and configure PyUDA in the worker. "
            "With 'fork', initialize the native client only inside the workers."
        )


include "handle.pyx"
include "client.pyx"
include "dim.pyx"
include "exceptions.pyx"
include "result.pyx"
include "tree_node.pyx"
include "types.pyx"
IF CAPNP:
    include "capnp_tree.pyx"
