#pragma once

#include <engine/client/ui_markdown.hpp>

#include <md4c.h>

namespace client::detail {

[[nodiscard]] Str SanitizeMarkdownUrl(StrView raw);
[[nodiscard]] Str DecodeMarkdownEntity(StrView ent);
[[nodiscard]] Str ExtractMdAttr(const MD_ATTRIBUTE& attr);

} // namespace client::detail
