#cython: language_level=3

cimport numpy as np
from cpython.bytes cimport PyBytes_FromStringAndSize
from cpython.ref cimport Py_INCREF


np.import_array()


cdef class Dim:
    cdef Handle _handle
    cdef int _num
    cdef int _data_type

    def __init__(self, Handle handle, int num, int data_type):
        self._handle = handle
        self._num = num
        self._data_type = data_type

    def label(self):
        cdef const char* label = uda.getIdamDimLabel(checked_handle_id(self._handle), self._num)
        return label.decode(errors='replace')

    def units(self):
        cdef const char* units = uda.getIdamDimUnits(checked_handle_id(self._handle), self._num)
        return units.decode(errors='replace')

    def type(self):
        cdef int handle_id = checked_handle_id(self._handle)
        if self._data_type == DataType.DATA:
            return uda.getIdamDimType(handle_id, self._num)
        return uda.getIdamDimErrorType(handle_id, self._num)

    cdef const char* _data(self, int handle_id):
        if self._data_type == DataType.DATA:
            return uda.getIdamDimData(handle_id, self._num)
        return uda.getIdamDimError(handle_id, self._num)

    def data(self):
        cdef int handle_id = checked_handle_id(self._handle)
        cdef const char* data = self._data(handle_id)
        cdef np.npy_intp shape[1]
        shape[0] = uda.getIdamDimNum(handle_id, self._num)
        cdef int numpy_type = uda_type_to_numpy_type(self.type())    # after _data(), which can set the error type
        arr = np.PyArray_SimpleNewFromData(1, shape, numpy_type, <void*> data)
        np.PyArray_SetBaseObject(arr, self._handle)
        Py_INCREF(self._handle)
        return arr

    def bytes(self):
        cdef int handle_id = checked_handle_id(self._handle)
        cdef const char* data = self._data(handle_id)
        cdef int size = uda.getIdamDimNum(handle_id, self._num)
        return PyBytes_FromStringAndSize(data, size)
