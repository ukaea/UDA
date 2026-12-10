cimport uda

from libc cimport string
cimport numpy as np

np.import_array()


cdef class _CapnpTree:
    # The handle keeps the packed bytes alive while any node holds the reader.
    cdef Handle _handle
    cdef uda.TreeReader* _tree

    def __dealloc__(self):
        uda.uda_capnp_free_tree_reader(self._tree)


cdef class CapnpTreeNode:

    cdef _CapnpTree _owner
    cdef uda.NodeReader* _node
    cdef list _children
    cdef int _children_init
    cdef int _data_init
    cdef object _data

    def __init__(self):
        self._children_init = 0
        self._children = []
        self._data_init = 0
        self._data = None

    @staticmethod
    cdef from_handle(Handle handle):
        cdef _CapnpTree owner = _CapnpTree()
        cdef int handle_id = checked_handle_id(handle)
        owner._handle = handle
        cdef const char* data = uda.getIdamData(handle_id)
        cdef int num = uda.getIdamDataNum(handle_id)
        owner._tree = uda.uda_capnp_deserialise(data, num)
        return CapnpTreeNode.new_(owner, uda.uda_capnp_read_root(owner._tree))

    @staticmethod
    cdef new_(_CapnpTree owner, uda.NodeReader* node):
        tree_node = CapnpTreeNode()
        tree_node._owner = owner
        tree_node._node = node
        return tree_node

    def _load_children(self):
        check_client_pid()
        cdef size_t num_children = uda.uda_capnp_num_children(self._node)
        cdef uda.NodeReader* child
        for i in range(num_children):
            child = uda.uda_capnp_read_child_n(self._owner._tree, self._node, i)
            self._children.append(CapnpTreeNode.new_(self._owner, child))

    def children(self):
        if not self._children_init:
            self._load_children()
            self._children_init = 1
        return self._children

    def name(self):
        check_client_pid()
        cdef const char* name = uda.uda_capnp_read_name(self._node)
        return name.decode() if name is not NULL else ""

    cdef _import_data(self):
        check_client_pid()
        cdef uda.Optional_Size_t maybe_rank = uda.uda_capnp_read_rank(self._node)
        if not maybe_rank.has_value:
            return

        cdef int type = uda.uda_capnp_read_type(self._node)
        cdef size_t rank = maybe_rank.value
        cdef size_t* shape = <size_t*>malloc(rank * sizeof(size_t))
        uda.uda_capnp_read_shape(self._node, shape)

        cdef np.npy_intp* np_shape = <np.npy_intp*>malloc(rank * sizeof(np.npy_intp))
        cdef size_t size = 1;
        for i in range(0, rank):
            size *= shape[i]
            np_shape[i] = shape[i]

        free(shape)

        cdef int np_type = uda_type_to_numpy_type(type)
        self._data = np.PyArray_SimpleNew(<int>rank, np_shape, np_type)
        np.PyArray_SetBaseObject(self._data, self._owner._handle)
        Py_INCREF(self._owner._handle)

        free(np_shape)

        cdef size_t num_slices = uda.uda_capnp_read_num_slices(self._node)
        cdef char* bytes = NULL
        cdef size_t slice_size = 0
        cdef size_t offset = 0

        if rank == 0:
            if num_slices > 1:
                raise Exception('Invalid scalar data')
            bytes = np.PyArray_BYTES(self._data)
            uda.uda_capnp_read_data(self._node, 0, bytes)
        else:
            for i in range(0, num_slices):
                bytes = np.PyArray_BYTES(self._data)
                slice_size = uda.uda_capnp_read_slice_size(self._node, i)
                uda.uda_capnp_read_data(self._node, i, bytes + offset)
                offset += slice_size

    def data(self):
        if not self._data_init:
            self._import_data()
            self._data_init = 1
        return self._data
