#pragma once

#include <bof3/assets/formats/encounters.hpp>
#include <bof3/assets/import/retail_tables.hpp>

#include "catalog.hpp"

namespace bof3::assets::import {

void ApplyRetailEquipmentModifiers(Item& item);

void LowerEncounters(const CatalogSource& disc, sim::PrototypeDb& db, RetailTableCounts& counts);

} // namespace bof3::assets::import
