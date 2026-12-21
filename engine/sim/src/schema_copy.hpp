#pragma once

#include <engine/sim/reflection.hpp>

namespace engine::sim {

class SchemaCopy {
public:
    SchemaCopy(const SchemaDesc& from, const SchemaDesc& to);
    void copy(const byte* source, byte* cleared) const noexcept;

private:
    struct Field {
        usize from, to, size;
    };
    std::vector<Field> fields_;
};

} // namespace engine::sim
