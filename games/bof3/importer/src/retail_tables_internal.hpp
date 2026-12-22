#pragma once

#include <bof3/content/retail/encounters.hpp>
#include <bof3/importer/retail_tables.hpp>

#include "catalog.hpp"

namespace bof3::importer {

void apply_retail_equipment_modifiers(Item& item);

void lower_encounters(const CatalogSource& disc, sim::PrototypeDb& db, RetailTableCounts& counts);

} // namespace bof3::importer
