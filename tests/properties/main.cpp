#include <foundation/base/scalars.hpp>

#include "trial.hpp"

#include <charconv>
#include <cstdio>
#include <optional>
#include <span>
#include <string_view>

namespace {
using foundation::scalars::u64;
using foundation::scalars::usize;

struct Domain {
    const char* name;
    void (*check)(properties::Random&);
};

constexpr Domain domains[] = {
    {"vfs", properties::check_vfs},           {"packs", properties::check_packs}, {"world", properties::check_world},
#ifdef OPENBOF_TEST_CONTENT
    {"emi", properties::check_emi},
#endif
#ifdef OPENBOF_TEST_GAMEPLAY
    {"gameplay", properties::check_gameplay}, {"video", properties::check_video},
#endif
};

struct Options {
    u64 seed = 1;
    u64 trials = 50;
    std::string_view domain;
};

bool number(std::string_view input, u64& result) {
    const auto* first = input.data();
    const auto* end = first + input.size();
    auto parsed = std::from_chars(first, end, result);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

std::optional<Options> parse(std::span<char*> args) {
    Options opts;
    for (; args.size() >= 2; args = args.subspan(2)) {
        const std::string_view option(args[0]);
        if (option == "--domain") {
            opts.domain = args[1];
            if (opts.domain.empty()) return std::nullopt;
        } else if (option == "--seed") {
            if (!number(args[1], opts.seed)) return std::nullopt;
        } else if (option == "--trials") {
            if (!number(args[1], opts.trials) || opts.trials == 0) return std::nullopt;
        } else {
            return std::nullopt;
        }
    }
    if (!args.empty()) return std::nullopt;
    for (const auto& domain : domains)
        if (opts.domain.empty() || domain.name == opts.domain) return opts;
    return std::nullopt;
}

} // namespace

int main(int argc, char** argv) {
    const auto options = parse(std::span(argv, static_cast<usize>(argc)).subspan(1));
    if (!options) {
        std::fprintf(stderr, "usage: property_tests [--seed N] [--trials N] [--domain NAME]\ndomains:");
        for (const auto& domain : domains) std::fprintf(stderr, " %s", domain.name);
        std::fprintf(stderr, "\n");
        return 2;
    }
    for (const auto& domain : domains) {
        if (!options->domain.empty() && domain.name != options->domain) continue;
        for (u64 trial = 0; trial < options->trials; ++trial) {
            const auto seed = options->seed + trial;
            try {
                auto random = properties::Random(seed).split_stream(engine::core::StrId{domain.name});
                domain.check(random);
            } catch (const std::exception& e) {
                std::fprintf(stderr, "%s\nreplay: property_tests --domain %s --seed %llu --trials 1\n", e.what(),
                             domain.name, static_cast<unsigned long long>(seed));
                return 1;
            }
        }
        std::printf("%s: %llu trials from seed %llu passed\n", domain.name,
                    static_cast<unsigned long long>(options->trials), static_cast<unsigned long long>(options->seed));
    }
}
