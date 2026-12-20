#include "base/fs.h"
#include "base/os.h"
#include "console/bus/console.h"
#include "console/kernel/vsync.h"

namespace machine {
namespace {
void TraceStack(const OverlayRegistry& registry, const ProgramImage& image, const char* event, bool reset) {
    const char* path = core::GetEnv("BOF3_OVERLAY_TRACE");
    if (path == nullptr || !*path) return;
    const auto output = std::string{path} + "/" TRACE_FILENAME;
    auto file = core::OpenFile(output.c_str(), "ab");
    if (!file) std::abort();
    const auto name = [&](std::optional<std::uint32_t> index) {
        return index && *index < registry.All().size() ? registry.All()[*index].name : "-";
    };
    const auto tick = psx::HasActiveConsole() ? psx::VSyncCount() + 1U : 0U;
    auto line = std::format("{}\t{}\t{}\t{}\t{}\t{}", tick, event, image.name, reset ? 1 : 0,
                            name(registry.ActiveExecImage()), name(registry.PendingTransferImage()));
    for (const auto* entry : registry.Installed()) {
        line += '\t';
        line += entry->name;
    }
    line += '\n';
    if (std::fwrite(line.data(), 1U, line.size(), file.get()) != line.size() || std::fflush(file.get()) != 0)
        std::abort();
}
} // namespace
} // namespace machine
