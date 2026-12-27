#pragma once

#include "external-data-types.h"

#include <nlohmann/json.hpp>

/* JSON for the external data model, the same as the title store writes, for
 * tools that edit it outside Flux Motion (the Flux Broadcaster Graphics dock,
 * through its title server). Unlike the store, a source carries its request
 * headers and authentication token: they are what is being edited. */
namespace fxm::data_json {

nlohmann::json value_to_json(const ExternalDataValue &value);
ExternalDataValue value_from_json(const nlohmann::json &j,
                                  ExternalDataType fallback = ExternalDataType::String);
nlohmann::json source_to_json(const ExternalDataSourceDefinition &source);
ExternalDataSourceDefinition source_from_json(const nlohmann::json &j);
nlohmann::json binding_to_json(const ExternalPropertyBinding &binding);
ExternalPropertyBinding binding_from_json(const nlohmann::json &j);
nlohmann::json table_binding_to_json(const LiveTextTableBinding &mapping);
LiveTextTableBinding table_binding_from_json(const nlohmann::json &j);

} // namespace fxm::data_json
