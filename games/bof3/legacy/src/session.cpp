#include <bof3/session.hpp>
#include <engine/core/dynlib.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include "session_media.hpp"

#include <filesystem>
#include <memory>

#if defined(__linux__)
  #include <dlfcn.h>
#endif

namespace {
namespace fs = std::filesystem;
using OpenSession = decltype(&bof3_open_session);

const char* startup_message(bof3::Session::OpenError failure) noexcept {
    using enum bof3::Session::OpenError;
    switch (failure) {
    case Media:
        return "Cannot open game media. Select the USA CUE, data track or extracted disc folder "
               "(SYSTEM.CNF, SLUS_004.22, BIN and LOGO).";
    case Verification:
        return "Disc verification failed. This campaign requires the USA PlayStation release (SLUS-00422).";
    case Startup:
        return "Cannot initialize the campaign runtime.";
    case None:
    case Incompatible:
        break;
    }
    return "Incompatible campaign modules. Rebuild them together with make game.";
}

// The provider holds one active machine per loaded image. Destroy the machine
// and its suspended fibers before DynLib releases the session's private image.
struct OwnedSession final : bof3::Session {
    engine::core::DynLib provider;
    ~OwnedSession() {
        if (valid()) destroy(instance);
    }
};

engine::core::Expected<OpenSession, engine::core::Str> open_provider(engine::core::DynLib& provider) {
#if defined(__linux__)
    Dl_info source{};
    if (!dladdr(reinterpret_cast<const void*>(&bof3_open_session), &source) || !source.dli_fname)
        return std::unexpected("Cannot locate the campaign runtime.");
    auto directory = engine::core::create_private_temp_dir("openbof_session_");
    if (!directory) return std::unexpected(directory.error());
    // Linux keeps the image mapped after unlink. Remove the copy on every
    // return path, including a failed disc check or a missing entry point.
    struct Temporary {
        fs::path path;
        ~Temporary() {
            std::error_code ignored;
            fs::remove_all(path, ignored);
        }
    } temporary{*directory};
    const fs::path original(source.dli_fname);
    const auto copy = temporary.path / original.filename();
    std::error_code error;
    if (!fs::copy_file(original, copy, error))
        return std::unexpected("Cannot copy the campaign runtime: " + error.message());
    if (!provider.open(copy.string()))
        return std::unexpected(
            "Cannot load the private campaign runtime. Check that TMPDIR allows executable mappings.");
    const auto open = reinterpret_cast<OpenSession>(provider.symbol("bof3_open_session"));
    if (!open || open == &bof3_open_session) return std::unexpected("Cannot isolate the campaign runtime.");
    return open;
#else
    (void)provider;
    return &bof3_open_session;
#endif
}
} // namespace

extern "C" bool engine_load_content(const char* source, engine::sim::ContentPackage* package,
                                    engine::core::Str* error) {
    if (!source || !package) return false;
    auto session = std::make_shared<OwnedSession>();
    const auto open = open_provider(session->provider);
    if (!open) {
        if (error) *error = open.error();
        return false;
    }
    if (!(*open)(source, session.get()) || !session->valid()) {
        if (error) *error = startup_message(session->open_error);
        return false;
    }
    session->load_media = bof3::legacy::load_session_media;
    *package = {bof3::Session::schema, std::static_pointer_cast<const bof3::Session>(std::move(session))};
    return true;
}
