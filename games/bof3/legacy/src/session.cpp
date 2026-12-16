#include <bof3/session.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include <memory>

extern "C" bool engine_load_content(const char* source, engine::sim::ContentPackage* package,
                                    engine::core::Str* error) {
    if (!source || !package) return false;
    struct OwnedSession final : bof3::Session {
        ~OwnedSession() {
            if (valid()) destroy(instance);
        }
    };
    auto session = std::make_shared<OwnedSession>();
    if (!bof3_open_session(source, session.get()) || !session->valid()) {
        if (error)
            *error =
                "Expected the USA CUE, data track, or extracted disc folder (SYSTEM.CNF, SLUS_004.22, BIN and LOGO).";
        return false;
    }
    *package = {bof3::Session::schema, std::static_pointer_cast<const bof3::Session>(std::move(session))};
    return true;
}
