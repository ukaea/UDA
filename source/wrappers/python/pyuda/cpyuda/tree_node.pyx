cimport uda

from libc cimport string
cimport numpy as np

np.import_array()


# Atomic types that are not transferred in structures (the same rule as structures/untransferredFields.h)
__untransferred_types = {
    5: ("long", "use long long"),
    10: ("unsigned long", "use unsigned long long"),
    13: ("COMPLEX", "use an array of float or double"),
    14: ("DCOMPLEX", "use an array of float or double"),
}

# Those that are: char, short, int, unsigned int, float, double, unsigned char and short, (unsigned) long long, strings
__transferred_types = (1, 2, 3, 4, 6, 7, 8, 9, 11, 12, 17, 99)


cdef object untransferred_reason(uda.NTREE* node, uda.COMPOUNDFIELD* field):
    """Why the field has no data because of its type, or None if its type is transferred"""
    cdef int i
    if string.strcmp(field.type, "void") == 0:
        return None
    untransferred = __untransferred_types.get(field.atomictype)
    if untransferred is None:
        # A structure held by value has a child node, unless its type was not declared
        if field.atomictype in __transferred_types or field.pointer:
            return None
        for i in range(node.branches):
            if string.strcmp(node.children[i].name, field.name) == 0:
                return None
        untransferred = (field.type.decode(), "declare it, or use a type such as long long")
    return ("Field {} has type {}. UDA does not transfer this type in structures: the server plugin should {}"
            .format(field.name.decode(), *untransferred))


class NodeData(dict):
    """The atomic data of a node by field name. not_received has the fields without a value, and why.
    null_strings has the names of those that are None because the string is a null pointer."""

    def __init__(self):
        super().__init__()
        self.not_received = {}
        self.null_strings = set()

    def __missing__(self, name):
        if name in self.not_received:
            raise FieldNotReceivedError(self.not_received[name])
        raise KeyError(name)


cdef class TreeNode:

    cdef Handle _handle
    cdef uda.NTREE* _node
    cdef list _children
    cdef int _children_init
    cdef object _values
    cdef int _values_init

    def __init__(self):
        self._children_init = 0
        self._children = []
        self._values_init = 0
        self._values = NodeData()

    @staticmethod
    cdef new_(Handle handle, uda.NTREE* node):
        tree_node = TreeNode()
        tree_node._handle = handle
        tree_node._node = node
        return tree_node

    def _load_children(self):
        check_client_pid()
        cdef int num_children = uda.getNodeChildrenCount(self._node)
        cdef uda.NTREE* child
        for i in range(num_children):
            child = uda.getNodeChild(self._node, i)
            self._children.append(TreeNode.new_(self._handle, child))

    def children(self):
        if not self._children_init:
            self._load_children()
            self._children_init = 1
        return self._children

    def name(self):
        check_client_pid()
        cdef const char* name = uda.getNodeStructureName(self._node)
        return name.decode() if name is not NULL else ""

    cdef _load_atomic_data(self, int idx, uda.LOGMALLOCLIST* logmalloclist):
        cdef const char** anames = <const char**>uda.getNodeAtomicNames(logmalloclist, self._node)
        cdef const char** atypes = <const char**>uda.getNodeAtomicTypes(logmalloclist, self._node)
        cdef int* apoint = uda.getNodeAtomicPointers(logmalloclist, self._node)
        cdef int* arank = uda.getNodeAtomicRank(logmalloclist, self._node)
        cdef int** ashape = uda.getNodeAtomicShape(logmalloclist, self._node)

        cdef const char* name = anames[idx]
        cdef const char* type = atypes[idx]
        cdef int point = apoint[idx]
        cdef int rank = arank[idx]
        cdef int* shape = ashape[idx]

        cdef void* data = uda.getNodeStructureComponentData(logmalloclist, self._node, name)
        return to_python_c(type, rank, shape, point, data, <PyObject*>self._handle)

    cdef _import_data(self):
        cdef uda.LOGMALLOCLIST* logmalloclist = uda.getIdamLogMallocList(checked_handle_id(self._handle))
        cdef const char** anames = <const char**>uda.getNodeAtomicNames(logmalloclist, self._node)
        cdef const char** atypes = <const char**>uda.getNodeAtomicTypes(logmalloclist, self._node)

        cdef int size = uda.getNodeAtomicCount(self._node)
        cdef int i
        cdef const char* name
        cdef uda.USERDEFINEDTYPE* definition = self._node.userdefinedtype

        for i in range(definition.fieldcount if definition is not NULL else 0):
            reason = untransferred_reason(self._node, &definition.compoundfield[i])
            if reason is not None:
                self._values.not_received[definition.compoundfield[i].name.decode()] = reason

        for i in range(size):
            name = anames[i]
            if name.decode() in self._values.not_received:
                continue
            data = self._load_atomic_data(i, logmalloclist)
            self._values[name.decode()] = data
            if data is None and string.strstr(atypes[i], "STRING"):
                self._values.null_strings.add(name.decode())

    def data(self):
        if not self._values_init:
            self._import_data()
            self._values_init = 1
        return self._values
