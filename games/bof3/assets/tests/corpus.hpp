#pragma once

#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/mounted.hpp>
#include <engine/core/platform/directory_mount.hpp>

#include <cstdlib>
#include <stdexcept>
#include <string>

namespace corpus {

using core::usize;

inline void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <class Operation> void Reject(Operation operation) {
    try {
        operation();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("accepted malformed input");
}

struct Disc {
    io::Vfs files;
    std::string prefix;

    explicit Disc(const char* root) {
        auto mount = platform::MakeDirectoryMount(root);
        Require(mount.has_value(), "cannot mount BOF3_DISC_DIR");
        files.Add(*mount);
        if (files.List("bin")) prefix = "bin/";
    }

    std::vector<std::byte> Read(const std::string& path) const {
        auto bytes = bof3::assets::formats::ReadAsset(files, prefix + path, 64 * 1024 * 1024);
        if (!bytes) throw std::runtime_error("cannot read " + path);
        return std::move(*bytes);
    }

    void Collect(std::vector<std::string>& paths, const std::string& directory = {}) const {
        auto entries = files.List(prefix + directory);
        if (!entries) throw std::runtime_error("cannot list " + directory);
        for (const auto& entry : *entries) {
            auto path = directory + entry.name;
            if (entry.directory)
                Collect(paths, path + "/");
            else if (path.ends_with(".emi"))
                paths.push_back(path);
        }
    }
};

template <class Visit> void VisitArchives(const Disc& bin, Visit visit) {
    std::vector<std::string> paths;
    bin.Collect(paths);
    Require(paths.size() == 880, "expected 880 USA archives");
    usize count = 0;
    for (const auto& path : paths) {
        auto bytes = bin.Read(path);
        try {
            auto archive = bof3::assets::formats::ParseEmi(bytes);
            count += archive.entries.size();
            visit(bytes, archive);
        } catch (const std::exception& e) {
            throw std::runtime_error(path + " " + e.what());
        }
    }
    Require(count == 6344, "expected 6344 USA archive entries");
}

template <class Check> void Archives(const Disc& bin, Check check) {
    VisitArchives(bin, [&](const auto& bytes, bof3::assets::formats::EmiArchive& archive) {
        if (check(archive)) Require(bof3::assets::formats::EncodeEmi(archive) == bytes, "archive bytes changed");
    });
}

inline const char* Directory() noexcept {
    const auto* path = std::getenv("BOF3_DISC_DIR");
    return path && *path ? path : nullptr;
}

inline const Disc& OpenDisc() {
    const auto* root = Directory();
    Require(root != nullptr, "set BOF3_DISC_DIR to the extracted disc root");
    static const Disc mounted(root);
    return mounted;
}

} // namespace corpus
