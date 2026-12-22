#pragma once

#include <engine/client/ui_markdown.hpp>

#include <md4c.h>

namespace client::detail {

[[nodiscard]] Str sanitize_markdown_url(StrView raw);
[[nodiscard]] Str decode_markdown_entity(StrView ent);
[[nodiscard]] Str extract_md_attr(const MD_ATTRIBUTE& attr);

} // namespace client::detail
