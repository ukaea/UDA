#pragma once

#include <plugins/udaPlugin.h>

#include "read_netcdf.hpp"

namespace uda::plugins::netcdf {

/**
 * Return a netCDF tree to the client as UDA structured data.
 *
 * Fills in the plugin interface's data block with a single UDA structure (data_type UDA_TYPE_COMPOUND) which is
 * registered in the plugin interface's user defined type list, with all heap data logged in its malloc log.
 *
 * The structure layout is:
 *
 *   Group:     dimensions (struct: one long long scalar per dimension)
 *              attributes (struct: one field per attribute)
 *              variables  (struct: one Variable struct per variable)
 *              groups     (struct: one Group struct per sub-group)
 *   Variable:  dimensions (STRING *: dimension names, rank > 0 only)
 *              shape      (long long array, rank > 0 only)
 *              attributes (struct: one field per attribute)
 *              data       (array of the variable's type with the variable's shape)
 *   Attribute: scalar/array of the attribute's type; NC_CHAR attributes are returned as a STRING
 *
 * Empty containers are omitted. Variables and attributes of unsupported types (compound, vlen, opaque) are skipped,
 * as is NC_UINT64 data on Apple platforms where UDA cannot serialise unsigned long long.
 * If the node is an Attribute, the returned structure has a single field named after the attribute.
 *
 * @param node the tree returned by read_netcdf_tree
 * @param plugin_interface the interface of the plugin call to return the data through
 * @return 0 on success
 * @throws std::runtime_error if the node has nothing that can be returned, or cannot be represented in UDA
 */
int write_node_to_uda(const Node& node, IDAM_PLUGIN_INTERFACE* plugin_interface);

} // namespace uda::plugins::netcdf
