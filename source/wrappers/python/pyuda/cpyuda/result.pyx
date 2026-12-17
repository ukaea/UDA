#cython: language_level=3

cimport uda
cimport numpy as np
from cpython.bytes cimport PyBytes_FromStringAndSize
from cpython.ref cimport Py_INCREF

import numpy

np.import_array()



cdef class Result:

    cdef Handle _handle
    cdef int _is_tree
    cdef dict _meta

    def __init__(self, Handle handle):
        cdef int handle_id = checked_handle_id(handle)
        cdef uda.SIGNAL_DESC* signal_desc = NULL
        cdef uda.DATA_SOURCE* source = NULL
        cdef bint get_meta = False
        # All reads through the handle first (signal_desc and source point to separate allocations, not into
        # the client's vector), then the Python objects.
        cdef int is_tree = 1 if uda.setIdamDataTree(handle_id) != 0 else 0
        if handle_id >= 0 and uda.getIdamProperties(handle_id).get_meta:
            get_meta = True
            signal_desc = uda.getIdamSignalDesc(handle_id)
            source = uda.getIdamDataSource(handle_id)
        self._handle = handle
        self._is_tree = is_tree
        self._meta = {}
        if get_meta:
            self._meta["signal_name"] = signal_desc.signal_name
            self._meta["signal_alias"] = signal_desc.signal_alias

            self._meta["path"] = source.path
            self._meta["filename"] = source.filename
            self._meta["format"] = source.format
            self._meta["exp_number"] = source.exp_number
            self._meta["pass"] = source.pass_
            self._meta["pass_date"] = source.pass_date

    def error_message(self):
        cdef char buffer[1024]
        if not copy_inline_string(uda.getIdamErrorMsg(checked_handle_id(self._handle)), buffer):
            return b""
        return <bytes>buffer

    def error_code(self):
        return uda.getIdamErrorCode(checked_handle_id(self._handle))

    def rank(self):
        return uda.getIdamRank(checked_handle_id(self._handle))

    def is_string(self):
        cdef int type = uda.getIdamDataType(checked_handle_id(self._handle))
        return type == 17

    def is_capnp(self):
        cdef int type = uda.getIdamDataType(checked_handle_id(self._handle))
        IF CAPNP:
            return type == 22
        ELSE:
            if type == 22:    
                raise NotImplementedError('UDA built without Capn Proto support.')
            return False

    def capnp_tree(self):
        IF CAPNP:
            return CapnpTreeNode.from_handle(self._handle)
        ELSE:
            raise NotImplementedError('UDA built without Capn Proto support.')

    cdef _data(self, int data_type):
        cdef int handle_id = checked_handle_id(self._handle)
        cdef const char* data
        cdef int type
        if data_type == DataType.DATA:
            data = uda.getIdamData(handle_id)
            type = uda.getIdamDataType(handle_id)
        else:
            data = uda.getIdamError(handle_id)
            type = uda.getIdamErrorType(handle_id)

        cdef int rank = uda.getIdamRank(handle_id)
        cdef int size
        cdef int i
        cdef np.npy_intp shape[1024]
        if rank == 0:
            size = uda.getIdamDataNum(handle_id)
            shape[0] = <np.npy_intp> size
        else:
            for i in range(rank):
                size = uda.getIdamDimNum(handle_id, rank - 1 - i)
                shape[i] = <np.npy_intp> size
        arr = to_python_i(type, rank, shape, <void *>data)
        if isinstance(arr, np.ndarray):
            np.PyArray_SetBaseObject(arr, self._handle)
            Py_INCREF(self._handle)
        return arr

    def data(self):
        return self._data(DataType.DATA)

    def errors(self):
        return self._data(DataType.ERRORS)

    def label(self):
        cdef char buffer[1024]
        cdef int handle_id = checked_handle_id(self._handle)
        if handle_id < 0 or not copy_inline_string(uda.getIdamDataLabel(handle_id), buffer):
            return ""
        return (<bytes>buffer).decode(errors='replace')

    def units(self):
        cdef char buffer[1024]
        cdef int handle_id = checked_handle_id(self._handle)
        if handle_id < 0 or not copy_inline_string(uda.getIdamDataUnits(handle_id), buffer):
            return ""
        return (<bytes>buffer).decode(errors='replace')

    def description(self):
        cdef char buffer[1024]
        cdef int handle_id = checked_handle_id(self._handle)
        if handle_id < 0 or not copy_inline_string(uda.getIdamDataDesc(handle_id), buffer):
            return ""
        return (<bytes>buffer).decode(errors='replace')

    def shape(self):
        cdef int handle_id = checked_handle_id(self._handle)
        cdef int rank = uda.getIdamRank(handle_id)
        cdef int i
        cdef int* sizes = <int*>malloc((rank if rank > 0 else 1) * sizeof(int))  # no Python allocation between reads
        if sizes == NULL:
            raise MemoryError()
        try:
            for i in range(rank):
                sizes[i] = uda.getIdamDimNum(handle_id, rank - 1 - i)
            shape = numpy.zeros(rank, dtype=numpy.int32)
            for i in range(rank):
                shape[i] = sizes[i]
        finally:
            free(sizes)
        return shape

    def dim(self, num, data_type):
        return Dim(self._handle, num, data_type)

    def is_tree(self):
        return bool(self._is_tree)

    def tree(self):
        cdef uda.NTREE* root = uda.getIdamDataTree(checked_handle_id(self._handle))
        return TreeNode.new_(self._handle, root)

    def meta(self):
        return self._meta

    def has_time_dim(self):
        cdef int order = uda.getIdamOrder(checked_handle_id(self._handle))
        return order >= 0

    def time_order(self):
        cdef int order = uda.getIdamOrder(checked_handle_id(self._handle))
        return order

    def time_dim(self, data_type):
        cdef int order = uda.getIdamOrder(checked_handle_id(self._handle))
        return Dim(self._handle, order, data_type)

    def data_block_size(self):
        return uda.getIdamTotalDataBlockSize(checked_handle_id(self._handle))

