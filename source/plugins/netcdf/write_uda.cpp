#include "write_uda.hpp"

#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <clientserver/udaTypes.h>
#include <structures/struct.h>

namespace uda::plugins::netcdf {

namespace {

// Every field of the generated structures is a pointer, so the layout is trivially
// field i at offset i * pointer size, with no alignment padding to worry about.
constexpr int g_PointerSize = static_cast<int>(sizeof(void*));

// UDA's structure serialisation does not support unsigned long long on Apple platforms
#ifdef __APPLE__
constexpr bool g_UnsignedLong64Supported = false;
#else
constexpr bool g_UnsignedLong64Supported = true;
#endif

struct Context {
    USERDEFINEDTYPELIST* types;
    LOGMALLOCLIST* mallocs;
    int next_type_id = 0;
};

struct StructRef {
    void* data = nullptr;
    std::string type_name;
};

void copy_truncated(char* dest, size_t size, const std::string& src) {
    std::strncpy(dest, src.c_str(), size - 1);
    dest[size - 1] = '\0';
}

// Names must not be silently truncated as that could make distinct fields collide
void copy_name(char* dest, size_t size, const std::string& src) {
    if (src.size() >= size) {
        throw std::runtime_error("name '" + src + "' is too long to be used in a UDA structure");
    }
    std::strcpy(dest, src.c_str());
}

int to_int(size_t value, const char* what) {
    if (value > static_cast<size_t>(INT_MAX)) {
        throw std::runtime_error(std::string(what) + " is too large to return via UDA");
    }
    return static_cast<int>(value);
}

template <typename T>
constexpr UDA_TYPE uda_type_of() {
    if constexpr (std::is_same_v<T, int8_t>) {
        return UDA_TYPE_CHAR;
    } else if constexpr (std::is_same_v<T, uint8_t>) {
        return UDA_TYPE_UNSIGNED_CHAR;
    } else if constexpr (std::is_same_v<T, int16_t>) {
        return UDA_TYPE_SHORT;
    } else if constexpr (std::is_same_v<T, uint16_t>) {
        return UDA_TYPE_UNSIGNED_SHORT;
    } else if constexpr (std::is_same_v<T, int32_t>) {
        return UDA_TYPE_INT;
    } else if constexpr (std::is_same_v<T, uint32_t>) {
        return UDA_TYPE_UNSIGNED_INT;
    } else if constexpr (std::is_same_v<T, int64_t>) {
        return UDA_TYPE_LONG64;
    } else if constexpr (std::is_same_v<T, uint64_t>) {
        return UDA_TYPE_UNSIGNED_LONG64;
    } else if constexpr (std::is_same_v<T, float>) {
        return UDA_TYPE_FLOAT;
    } else if constexpr (std::is_same_v<T, double>) {
        return UDA_TYPE_DOUBLE;
    } else {
        static_assert(sizeof(T) == 0, "unsupported element type");
    }
}

/**
 * Allocate `count` elements on the heap and log the allocation so that UDA can find its count, rank and shape
 * when serialising pointer fields. The memory is owned (and freed) by the malloc log.
 *
 * @param shape empty for a scalar, otherwise the shape of the array
 */
void* allocate_logged(Context& ctx, size_t count, size_t element_size, const char* type,
                      const std::vector<size_t>& shape) {
    const int log_count = to_int(count, "array");
    const int rank = to_int(shape.size(), "rank");

    // The log only keeps (and frees) the shape for rank > 1
    int* log_shape = nullptr;
    if (rank > 1) {
        std::vector<int> converted;
        for (size_t dim : shape) {
            converted.push_back(to_int(dim, "dimension"));
        }
        log_shape = static_cast<int*>(std::malloc(rank * sizeof(int)));
        if (log_shape == nullptr) {
            throw std::bad_alloc();
        }
        std::memcpy(log_shape, converted.data(), rank * sizeof(int));
    }

    void* heap = std::malloc(count * element_size);
    if (heap == nullptr) {
        std::free(log_shape);
        throw std::bad_alloc();
    }

    addMalloc2(ctx.mallocs, heap, log_count, element_size, type, rank, log_shape);
    return heap;
}

std::string unique_type_name(Context& ctx, const std::string& prefix) {
    while (true) {
        std::string name = prefix + "_" + std::to_string(ctx.next_type_id++);
        if (findUserDefinedType(ctx.types, name.c_str(), 0) == nullptr) {
            return name;
        }
    }
}

/**
 * Collects the fields of a UDA structure, then creates the structure definition and instance in build().
 */
class StructBuilder {
public:
    StructBuilder(Context& ctx, std::string type_prefix) : ctx_(ctx), type_prefix_(std::move(type_prefix)) {}

    [[nodiscard]] bool empty() const { return fields_.empty(); }

    void add_numeric(const std::string& name, const std::string& desc, UDA_TYPE type, size_t element_size,
                     const void* values, size_t count, const std::vector<size_t>& shape) {
        void* heap = nullptr;
        if (count > 0) {
            heap = allocate_logged(ctx_, count, element_size, udaNameType(type), shape);
            std::memcpy(heap, values, count * element_size);
        }
        add_field(name, desc, type, udaNameType(type), heap);
    }

    void add_string(const std::string& name, const std::string& desc, const std::string& value) {
        // netCDF char data is often padded with trailing NULs
        const size_t last = value.find_last_not_of('\0');
        const size_t length = (last == std::string::npos) ? 0 : last + 1;
        // A single string is logged as one element whose size is the length of the string (including the NUL)
        auto* heap = static_cast<char*>(allocate_logged(ctx_, 1, length + 1, "char", {}));
        std::memcpy(heap, value.data(), length);
        heap[length] = '\0';
        add_field(name, desc, UDA_TYPE_STRING, "STRING", heap);
    }

    // Note: UDA does not transmit the shape of string arrays, so this is always seen as a flat array
    void add_string_array(const std::string& name, const std::string& desc, const std::vector<std::string>& values) {
        char** heap = nullptr;
        if (!values.empty()) {
            heap = static_cast<char**>(allocate_logged(ctx_, values.size(), sizeof(char*), "STRING *", {}));
            std::memset(heap, 0, values.size() * sizeof(char*));
            for (size_t i = 0; i < values.size(); ++i) {
                const std::string& value = values[i];
                heap[i] = static_cast<char*>(allocate_logged(ctx_, value.size() + 1, sizeof(char), "char", {}));
                std::memcpy(heap[i], value.c_str(), value.size() + 1);
            }
        }
        add_field(name, desc, UDA_TYPE_STRING, "STRING *", heap);
    }

    /**
     * Add a sub-structure as a field. Does nothing if the child has no fields.
     */
    void add_struct(const std::string& name, const std::string& desc, StructBuilder& child) {
        if (child.empty()) {
            return;
        }
        StructRef ref = child.build();
        add_field(name, desc, UDA_TYPE_UNKNOWN, ref.type_name.c_str(), ref.data);
    }

    /**
     * Register the structure definition, and create the structure instance holding the field data.
     */
    StructRef build() {
        if (fields_.empty()) {
            throw std::runtime_error("netCDF node contains no data that can be returned");
        }

        StructRef ref;
        ref.type_name = unique_type_name(ctx_, type_prefix_);

        const size_t size = fields_.size() * g_PointerSize;
        ref.data = allocate_logged(ctx_, 1, size, ref.type_name.c_str(), {});
        std::memcpy(ref.data, values_.data(), size);

        USERDEFINEDTYPE usertype;
        initUserDefinedType(&usertype);
        copy_truncated(usertype.name, sizeof(usertype.name), ref.type_name);
        copy_truncated(usertype.source, sizeof(usertype.source), "netCDF");
        usertype.ref_id = 0;
        usertype.imagecount = 0;
        usertype.image = nullptr;
        usertype.size = static_cast<int>(size);
        usertype.idamclass = UDA_TYPE_COMPOUND;
        for (COMPOUNDFIELD& field : fields_) {
            addCompoundField(&usertype, field);
        }
        addUserDefinedType(ctx_.types, usertype);

        return ref;
    }

private:
    // value is the heap pointer stored in the field (nullptr if there is no data)
    void add_field(const std::string& name, const std::string& desc, UDA_TYPE atomic_type, const char* type_name,
                   void* value) {
        COMPOUNDFIELD field;
        initCompoundField(&field);
        copy_name(field.name, sizeof(field.name), name);
        copy_truncated(field.desc, sizeof(field.desc), desc);
        copy_truncated(field.type, sizeof(field.type), type_name);
        field.atomictype = atomic_type;
        field.pointer = 1;
        field.count = 1;
        field.rank = 0;
        field.shape = nullptr;
        field.size = g_PointerSize;
        field.offset = static_cast<int>(fields_.size()) * g_PointerSize;
        field.offpad = 0;
        field.alignment = g_PointerSize;
        fields_.push_back(field);
        values_.push_back(value);
    }

    Context& ctx_;
    std::string type_prefix_;
    std::vector<COMPOUNDFIELD> fields_;
    std::vector<void*> values_;
};

void add_value(StructBuilder& builder, const std::string& name, const std::string& desc, const Value& value,
               const std::vector<size_t>& shape, bool char_as_string) {
    std::visit(
            [&](const auto& v) {
                using V = std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<V, std::monostate>) {
                    // unsupported type
                } else if constexpr (std::is_same_v<V, std::string>) {
                    if (char_as_string) {
                        builder.add_string(name, desc, v);
                    } else {
                        builder.add_numeric(name, desc, UDA_TYPE_CHAR, sizeof(char), v.data(), v.size(), shape);
                    }
                } else if constexpr (std::is_same_v<V, std::vector<std::string>>) {
                    builder.add_string_array(name, desc, v);
                } else {
                    using T = typename V::value_type;
                    if constexpr (g_UnsignedLong64Supported || !std::is_same_v<T, uint64_t>) {
                        builder.add_numeric(name, desc, uda_type_of<T>(), sizeof(T), v.data(), v.size(), shape);
                    }
                }
            },
            value);
}

void add_attribute(StructBuilder& builder, const Attribute& attribute) {
    const std::vector<size_t> shape =
            attribute.length > 1 ? std::vector<size_t>{attribute.length} : std::vector<size_t>{};
    add_value(builder, attribute.name, "netCDF attribute of type " + attribute.type_name, attribute.value, shape,
              true);
}

void add_attributes(Context& ctx, StructBuilder& parent, const std::vector<Attribute>& attributes) {
    StructBuilder builder(ctx, "NETCDF_ATTRIBUTES");
    for (const Attribute& attribute : attributes) {
        add_attribute(builder, attribute);
    }
    parent.add_struct("attributes", "netCDF attributes", builder);
}

void fill_variable(Context& ctx, StructBuilder& builder, const Variable& variable) {
    if (!variable.shape.empty()) {
        builder.add_string_array("dimensions", "names of the variable's dimensions", variable.dimension_names);

        const std::vector<int64_t> shape(variable.shape.begin(), variable.shape.end());
        builder.add_numeric("shape", "sizes of the variable's dimensions", UDA_TYPE_LONG64, sizeof(int64_t),
                            shape.data(), shape.size(), {});
    }

    add_attributes(ctx, builder, variable.attributes);

    add_value(builder, "data", "netCDF variable data of type " + variable.type_name, variable.data, variable.shape,
              false);
}

void fill_group(Context& ctx, StructBuilder& builder, const Group& group, int depth) {
    // Each group level adds two levels of structures (the 'groups' container and the group itself), and the deepest
    // content below a group (variable attributes) a further two. UDA limits the depth of the structure tree.
    if (2 * depth + 4 > MAXRECURSIVEDEPTH) {
        throw std::runtime_error("netCDF groups are nested too deeply to be returned via UDA");
    }

    StructBuilder dimensions(ctx, "NETCDF_DIMENSIONS");
    for (const Dimension& dimension : group.dimensions) {
        const int64_t size = static_cast<int64_t>(dimension.size);
        dimensions.add_numeric(dimension.name, dimension.unlimited ? "netCDF unlimited dimension" : "netCDF dimension",
                               UDA_TYPE_LONG64, sizeof(int64_t), &size, 1, {});
    }
    builder.add_struct("dimensions", "netCDF dimensions", dimensions);

    add_attributes(ctx, builder, group.attributes);

    StructBuilder variables(ctx, "NETCDF_VARIABLES");
    for (const Variable& variable : group.variables) {
        StructBuilder variable_builder(ctx, "NETCDF_VARIABLE");
        fill_variable(ctx, variable_builder, variable);
        variables.add_struct(variable.name, "netCDF variable", variable_builder);
    }
    builder.add_struct("variables", "netCDF variables", variables);

    StructBuilder groups(ctx, "NETCDF_GROUPS");
    for (const auto& sub_group : group.groups) {
        StructBuilder group_builder(ctx, "NETCDF_GROUP");
        fill_group(ctx, group_builder, *sub_group, depth + 1);
        groups.add_struct(sub_group->name, "netCDF group", group_builder);
    }
    builder.add_struct("groups", "netCDF groups", groups);
}

} // anon namespace

int write_node_to_uda(const Node& node, IDAM_PLUGIN_INTERFACE* plugin_interface) {
    Context ctx{plugin_interface->userdefinedtypelist, plugin_interface->logmalloclist};

    StructRef root;
    std::string name;

    if (const auto* group = std::get_if<Group>(&node)) {
        StructBuilder builder(ctx, "NETCDF_GROUP");
        fill_group(ctx, builder, *group, 0);
        root = builder.build();
        name = group->name;
    } else if (const auto* variable = std::get_if<Variable>(&node)) {
        StructBuilder builder(ctx, "NETCDF_VARIABLE");
        fill_variable(ctx, builder, *variable);
        root = builder.build();
        name = variable->name;
    } else {
        const auto& attribute = std::get<Attribute>(node);
        StructBuilder builder(ctx, "NETCDF_ATTRIBUTE");
        add_attribute(builder, attribute);
        root = builder.build();
        name = attribute.name;
    }

    USERDEFINEDTYPE* root_type = findUserDefinedType(ctx.types, root.type_name.c_str(), 0);
    if (root_type == nullptr) {
        throw std::runtime_error("failed to register UDA structure type '" + root.type_name + "'");
    }

    DATA_BLOCK* data_block = plugin_interface->data_block;
    data_block->data_type = UDA_TYPE_COMPOUND;
    data_block->rank = 0;
    data_block->data_n = 1;
    data_block->data = static_cast<char*>(root.data);

    copy_truncated(data_block->data_desc, sizeof(data_block->data_desc), "netCDF data: " + name);
    copy_truncated(data_block->data_label, sizeof(data_block->data_label), name);
    copy_truncated(data_block->data_units, sizeof(data_block->data_units), "");

    data_block->opaque_type = UDA_OPAQUE_TYPE_STRUCTURES;
    data_block->opaque_count = 1;
    data_block->opaque_block = static_cast<void*>(root_type);

    return 0;
}

} // namespace uda::plugins::netcdf
