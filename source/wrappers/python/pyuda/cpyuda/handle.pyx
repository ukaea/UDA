# cython: language_level=3
"""
Handle class, a thin wrapper around a handle integer that is refcounted.
"""
cimport uda
from libcpp.vector cimport vector
from libc.string cimport strncpy


# Deferred free. A cancellable request runs the C client without the GIL, holding the client's
# (non-recursive) mutex, and may grow its global handle table. udaFree reads and writes that table
# without the mutex, so it must not run meanwhile. While a nogil call is in flight (_nogil_inflight > 0)
# Handle.__dealloc__ queues the handle instead; the last call to finish frees the queue.
# Both variables are only touched with the GIL held, so the GIL is their lock. The counter only ensures
# that frees are never run while any nogil call is in flight; concurrent requests remain unsupported
# (see the docs). A C++ vector is used because __dealloc__ must not allocate Python objects or raise.
cdef int _nogil_inflight = 0
cdef vector[int] _deferred_handles


cdef void _nogil_enter() noexcept:
    global _nogil_inflight
    _nogil_inflight += 1


cdef void _nogil_exit() noexcept:
    # Called with the GIL re-held, immediately after the nogil call returns.
    global _nogil_inflight
    _nogil_inflight -= 1
    if _nogil_inflight == 0 and not _deferred_handles.empty():
        _drain_deferred()


cdef void _drain_deferred() noexcept:
    cdef size_t i
    # Never reached in a forked child: check_client_pid() raises before any request, and __dealloc__ does
    # not queue there.
    for i in range(_deferred_handles.size()):
        uda.udaFree(_deferred_handles[i])
    _deferred_handles.clear()


cdef void free_handle(int handle) noexcept:
    """udaFree, deferred while a nogil client call is in flight. The GIL must be held."""
    if _nogil_inflight > 0:
        try:
            _deferred_handles.push_back(handle)
            return
        except Exception:
            return  # out of memory: leak the handle rather than race with the in-flight call
    uda.udaFree(handle)


def _deferred_free_state():
    """Private test hook: (nogil calls in flight, handles queued for freeing)."""
    return _nogil_inflight, _deferred_handles.size()


cdef class Handle:
    cdef int _handle

    def __init__(self, handle):
        self._handle = handle

    def __int__(self):
        return self._handle

    def __dealloc__(self):
        if _client_pid == pyuda_getpid():
            free_handle(self._handle)


cdef int checked_handle_id(Handle handle) except? -1:
    if handle is None:
        raise TypeError('expected a UDA handle')
    check_client_pid()
    # Reads of client memory are refused, not made safe, while a nogil call may be reallocating it. Callers
    # must read what they need into C locals straight after this check, before any Python allocation
    # (which can run a GC finalizer or switch threads). The requesting thread's own results are built after
    # _nogil_exit(), so they never see this. __dealloc__ does not come through here.
    if _nogil_inflight > 0:
        raise ClientException(
            "a cancellable request is in flight on another thread: results cannot be read until it returns "
            "(numpy arrays already obtained remain usable)")
    return handle._handle


# Strings stored inline in a DATA_BLOCK (data_label, error_msg, ...) live inside the client's global vector, so
# copy them to the stack before any Python allocation.
cdef enum:
    _INLINE_STRING = 1024  # STRING_LENGTH; callers declare char buffer[1024]


cdef bint copy_inline_string(const char* source, char* buffer) noexcept:
    if source == NULL:
        return False
    strncpy(buffer, source, _INLINE_STRING - 1)
    buffer[_INLINE_STRING - 1] = 0
    return True
