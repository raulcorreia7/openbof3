# Hot-Path Hash Map Benchmarks (`linux-release`)

Measured with `ankerl::nanobench v4.3.11` (`./build/linux-release/benchmarks/openbof3_benchmarks`, GCC 16.2.1, `RelWithDebInfo`).

## 10,000 `StrId` Lookups (Warm Cache)

| Container                                  |      ns/batch |       batch/s |     cyc/batch |      IPC |   Speedup |
| ------------------------------------------ | ------------: | ------------: | ------------: | -------: | --------: |
| `std::unordered_map<StrId, u32>`           |     30,601.06 |     32,678.61 |    128,437.84 |     2.64 |     1.00x |
| `ankerl::unordered_dense::map<StrId, u32>` | **11,101.46** | **90,078.21** | **47,098.71** | **7.68** | **2.76x** |

## Adopted Hot Paths

Based on the **2.76x** measured lookup speedup and contiguous flat storage:

- `engine::core::StringInterner::Impl::entries`
- `engine::core::FormatAdapterRegistry::adapters_`
- `engine::core::AssetStore::by_id_`
- `engine::sim::RelationStore` (exclusive & multi-target forward/reverse indices)
- `engine::sim::PrototypeDb::categories_`
