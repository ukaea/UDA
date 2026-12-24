// Test fixture: signals named by the data attribute of a composite signal, which the bundled plugins do not read.
//   ONE    ten doubles 0..9, with a dimension of doubles 0..9
//   INT    the same as ONE, with integer data
//   EMPTY  the same as ONE, with no points
//   NONE   no points and no dimension
//   SCALAR one double, with no dimension
// and structures with members of several types, by the functions structs() (three of them), struct1() (one)
// and struct0() (one, with no dimension).
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include <clientserver/initStructs.h>
#include <clientserver/udaTypes.h>
#include <plugins/udaPlugin.h>
#include <structures/struct.h>

static char* ramp(int n)
{
    auto values = static_cast<double*>(malloc(n * sizeof(double)));
    for (int i = 0; i < n; ++i) {
        values[i] = i;
    }
    return reinterpret_cast<char*>(values);
}

struct Members {
    double d;
    int i;
    float f;
    short s[4];
    double m[2][3];
    unsigned char c;
    double* p;
};

static void add_member(USERDEFINEDTYPE* type, const char* name, const char* type_name, int type_id, size_t offset,
                       size_t element, std::initializer_list<int> shape = {}, bool pointer = false)
{
    COMPOUNDFIELD field;
    initCompoundField(&field);
    strcpy(field.name, name);
    strcpy(field.type, type_name);
    field.atomictype = type_id;
    field.pointer = pointer;
    field.rank = static_cast<int>(shape.size());
    field.count = 1;
    if (field.rank > 0) {
        field.shape = static_cast<int*>(malloc(field.rank * sizeof(int)));
        int k = 0;
        for (int length : shape) {
            field.shape[k++] = length;
            field.count *= length;
        }
    }
    field.size = static_cast<int>(field.count * element);
    field.offset = static_cast<int>(offset);
    field.offpad = 0;
    field.alignment = static_cast<int>(element);
    addCompoundField(type, field);
}

// n structures; the value of element k of a member of structure j is 100 j + k, plus 1000 times the member's position
static int structures(IDAM_PLUGIN_INTERFACE* plugin_interface, int n, bool scalar = false)
{
    USERDEFINEDTYPE type;
    initUserDefinedType(&type);
    strcpy(type.name, "Members");
    strcpy(type.source, "test fixture");
    type.size = sizeof(Members);
    type.idamclass = UDA_TYPE_COMPOUND;
    add_member(&type, "d", "double", UDA_TYPE_DOUBLE, offsetof(Members, d), sizeof(double));
    add_member(&type, "i", "int", UDA_TYPE_INT, offsetof(Members, i), sizeof(int));
    add_member(&type, "f", "float", UDA_TYPE_FLOAT, offsetof(Members, f), sizeof(float));
    add_member(&type, "s", "short", UDA_TYPE_SHORT, offsetof(Members, s), sizeof(short), {4});
    add_member(&type, "m", "double", UDA_TYPE_DOUBLE, offsetof(Members, m), sizeof(double), {3, 2});
    add_member(&type, "c", "unsigned char", UDA_TYPE_UNSIGNED_CHAR, offsetof(Members, c), 1);
    add_member(&type, "p", "double", UDA_TYPE_DOUBLE, offsetof(Members, p), sizeof(double*), {}, true);
    addUserDefinedType(plugin_interface->userdefinedtypelist, type);

    auto data = static_cast<Members*>(calloc(n, sizeof(Members)));
    addMalloc(plugin_interface->logmalloclist, data, n, sizeof(Members), "Members");
    for (int j = 0; j < n; ++j) {
        data[j].d = 100 * j;
        data[j].i = 1000 + 100 * j;
        data[j].f = 2000.0f + 100.0f * j;
        for (int k = 0; k < 4; ++k) {
            data[j].s[k] = static_cast<short>(3000 + 100 * j + k);
        }
        for (int k = 0; k < 6; ++k) {
            data[j].m[k / 3][k % 3] = 4000 + 100 * j + k;
        }
        data[j].p = reinterpret_cast<double*>(ramp(2));
        addMalloc(plugin_interface->logmalloclist, data[j].p, 2, sizeof(double), "double");
    }

    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);
    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->data_n = n;
    data_block->data = reinterpret_cast<char*>(data);
    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = findUserDefinedType(plugin_interface->userdefinedtypelist, "Members", 0);
    if (scalar) {
        return 0;
    }
    data_block->rank = 1;
    data_block->dims = static_cast<DIMS*>(malloc(sizeof(DIMS)));
    initDimBlock(data_block->dims);
    data_block->dims[0].data_type = UDA_TYPE_DOUBLE;
    data_block->dims[0].dim_n = n;
    data_block->dims[0].dim = ramp(n);
    return 0;
}

extern "C" UDA_PLUGIN_API int signalsPlugin(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    plugin_interface->pluginVersion = 1;
    const REQUEST_DATA* request = plugin_interface->request_data;
    if (plugin_interface->housekeeping || strcmp(request->function, "init") == 0) {
        return 0;
    }

    if (strcmp(request->function, "structs") == 0) {
        return structures(plugin_interface, 3);
    }
    if (strcmp(request->function, "struct1") == 0) {
        return structures(plugin_interface, 1);
    }
    if (strcmp(request->function, "struct0") == 0) {
        return structures(plugin_interface, 1, true);
    }

    const bool scalar = strcmp(request->signal, "SCALAR") == 0 || strcmp(request->signal, "NONE") == 0;
    // a signal that the metadata function below resolved has its name in the signal description
    const SIGNAL_DESC* signal_desc = plugin_interface->signal_desc;
    const char* name = signal_desc != nullptr && signal_desc->signal_name[0] != '\0' ? signal_desc->signal_name : request->signal;
    if (strcmp(name, "STRUCTURES") == 0) {
        return structures(plugin_interface, 3);
    }
    const bool model = strcmp(name, "MODEL") == 0;          // its dimension is given by a model, with arrays of its own
    const bool integer = strcmp(name, "INT") == 0;
    const bool empty = strcmp(name, "EMPTY") == 0 || strcmp(request->signal, "NONE") == 0;
    if (!scalar && !integer && !empty && !model && strcmp(name, "ONE") != 0) {
        return 999;
    }
    const int n = empty ? 0 : scalar ? 1 : 10;

    DATA_BLOCK* data_block = plugin_interface->data_block;
    initDataBlock(data_block);
    data_block->data_type = UDA_TYPE_DOUBLE;
    data_block->data_n = n;
    data_block->data = empty ? nullptr : ramp(n);
    if (integer) {
        auto values = static_cast<int*>(malloc(n * sizeof(int)));
        for (int i = 0; i < n; ++i) {
            values[i] = i;
        }
        free(data_block->data);
        data_block->data = reinterpret_cast<char*>(values);
        data_block->data_type = UDA_TYPE_INT;
    }
    if (!scalar) {
        data_block->rank = 1;
        data_block->dims = static_cast<DIMS*>(malloc(sizeof(DIMS)));
        initDimBlock(data_block->dims);
        data_block->dims[0].data_type = UDA_TYPE_DOUBLE;
        data_block->dims[0].dim_n = n;
        data_block->dims[0].dim = empty || model ? nullptr : ramp(n);
        if (model) {
            data_block->dims[0].compressed = 1;
            data_block->dims[0].method = 3;
            data_block->dims[0].udoms = 1;
            data_block->dims[0].offs = ramp(1);
            data_block->dims[0].ints = ramp(1);
        }
    }
    return 0;
}

// The metadata plugin of the test's server: composite signals whose errors are other signals, which a client's own XML
// cannot ask for, and a signal with a calibration
extern "C" UDA_PLUGIN_API int signalsMetadata(IDAM_PLUGIN_INTERFACE* plugin_interface)
{
    plugin_interface->pluginVersion = 1;
    const REQUEST_DATA* request = plugin_interface->request_data;
    if (plugin_interface->housekeeping || strcmp(request->function, "init") == 0) {
        return 0;
    }

    static const struct {
        const char* name;
        const char* composite;
    } composites[] = {
        {"BOTH", "<composite id=\"1\" data=\"ONE\" error=\"ONE\" aserror=\"ONE\"/>"},
        {"LOWER", "<composite id=\"1\" data=\"ONE\" aserror=\"ONE\"/>"},
        {"MIXED", "<composite id=\"1\" data=\"ONE\" error=\"ONE\" aserror=\"INT\"/>"},
        {"BOTH_DIM", "<composite id=\"1\" data=\"ONE\"><composite_dim to_dim=\"0\" error=\"ONE\" aserror=\"ONE\"/></composite>"},
        {"LOWER_DIM", "<composite id=\"1\" data=\"ONE\"><composite_dim to_dim=\"0\" aserror=\"ONE\"/></composite>"},
        {"MIXED_DIM", "<composite id=\"1\" data=\"ONE\"><composite_dim to_dim=\"0\" error=\"ONE\" aserror=\"INT\"/></composite>"},
        {"EMPTY_BOTH", "<composite id=\"1\" data=\"EMPTY\" error=\"EMPTY\" aserror=\"EMPTY\"/>"},
        {"EMPTY_BOTH_DIM", "<composite id=\"1\" data=\"EMPTY\"><composite_dim to_dim=\"0\" error=\"EMPTY\" aserror=\"EMPTY\"/></composite>"},
        {"NO_DIM", "<composite id=\"1\" data=\"ONE\"><composite_dim to_dim=\"1\" error=\"ONE\"/></composite>"},
        {"NESTED", "<composite id=\"1\" data=\"BOTH\" error=\"BOTH\"/>"},
        {"OF_STRUCTURES", "<composite id=\"1\" data=\"ONE\"/>"},
        {"OF_MODEL", "<composite id=\"1\" data=\"ONE\"/>"},
        {"OF_NOTHING", "<composite id=\"1\" data=\"NOSUCH\"/>"},
        {"NO_DIM_LOWER", "<composite id=\"1\" data=\"ONE\"><composite_dim to_dim=\"1\" aserror=\"ONE\"/></composite>"},
    };

    SIGNAL_DESC* signal_desc = plugin_interface->signal_desc;
    DATA_SOURCE* data_source = plugin_interface->data_source;
    signal_desc->type = 'R';
    signal_desc->xml[0] = '\0';
    strcpy(signal_desc->signal_name, request->signal);
    strcpy(data_source->format, "SIGNALS");
    strcpy(data_source->path, "/data");
    strcpy(data_source->filename, "x");
    data_source->exp_number = request->exp_number;
    for (const auto& item : composites) {
        if (strcmp(request->signal, item.name) == 0) {
            signal_desc->type = 'C';
            // also read for the composite signal itself
            strcpy(signal_desc->signal_name, strcmp(item.name, "OF_STRUCTURES") == 0 ? "STRUCTURES"
                                             : strcmp(item.name, "OF_MODEL") == 0    ? "MODEL" : "ONE");
            snprintf(signal_desc->xml, MAXMETA, "<?xml version=\"1.0\"?><action><signal>%s</signal></action>", item.composite);
        }
    }
    // Not a composite: the values of ONE, doubled by a calibration
    if (strcmp(request->signal, "DOUBLED") == 0) {
        strcpy(signal_desc->signal_name, "ONE");
        strcpy(signal_desc->xml, "<?xml version=\"1.0\"?><action><signal>"
               "<calibration id=\"1\" target=\"data\"><factor>2.0</factor></calibration></signal></action>");
    }
    return 0;
}
