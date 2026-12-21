#include <bof3/menu_labels.hpp>
#include <bof3/types.hpp>

#include "session_labels.h"

#include <cstring>

// The classic interface font shares only letters, digits and spaces with
// plain text. Never pass UTF-8 bytes or punctuation through as control codes.
bof3::u8* session_menu_label(bof3::u32 group, bof3::u32 index, bof3::u8* text, bof3::u32 capacity) {
    if (!text || !capacity) return nullptr;
    const auto kind = static_cast<bof3::MenuLabels::Group>(group);
    auto label = session_labels().get(kind, index);
    if (label.size() >= capacity || !bof3::MenuLabels::fits_classic(kind, index, label))
        label = bof3::MenuLabels::original(kind, index);
    std::memset(text, 0, capacity);
    if (!label.empty() && label.size() < capacity) std::memcpy(text, label.data(), label.size());
    return text;
}
