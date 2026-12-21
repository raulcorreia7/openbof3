#pragma once

#include <content/retail/emi.hpp>

#include <cstdlib>
#ifdef CONTENT_DIRECTORY_MOUNT
  #include <content/retail/mounted.hpp>
  #include <foundation/host/directory_mount.hpp>
#endif
#include <iostream>
#include <stdexcept>
#include <string>

namespace corpus {

inline void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <class Operation> void reject(Operation operation) {
    try {
        operation();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("accepted malformed input");
}

struct Disc {
#ifdef CONTENT_DIRECTORY_MOUNT
    foundation::io::vfs files;
    std::string prefix;

    explicit Disc(const char* root) {
        auto mount = foundation::host::make_directory_mount(root);
        require(mount.has_value(), "cannot mount BOF3_DISC_DIR");
        files.add(*mount);
        if (files.list("bin")) prefix = "bin/";
    }

    std::vector<std::byte> read(const std::string& path) const {
        auto bytes = content::retail::read_asset(files, prefix + path, 64 * 1024 * 1024);
        if (!bytes) throw std::runtime_error("cannot read " + path);
        return std::move(*bytes);
    }

    void collect(std::vector<std::string>& paths, const std::string& directory = {}) const {
        auto entries = files.list(prefix + directory);
        if (!entries) throw std::runtime_error("cannot list " + directory);
        for (const auto& entry : *entries) {
            auto path = directory + entry.name;
            if (entry.directory)
                collect(paths, path + "/");
            else if (path.ends_with(".emi"))
                paths.push_back(path);
        }
    }
#else
    explicit Disc(const char*) { throw std::runtime_error("configure CONTENT_FOUNDATION_DIR to mount BOF3_DISC_DIR"); }
    std::vector<std::byte> read(const std::string&) const { throw std::logic_error("no mount"); }
    void collect(std::vector<std::string>&) const { throw std::logic_error("no mount"); }
#endif
};

template <class Visit> void visit_archives(const Disc& bin, Visit visit) {
    std::vector<std::string> paths;
    bin.collect(paths);
    require(paths.size() == 880, "expected 880 USA archives");
    std::size_t count = 0;
    for (const auto& path : paths) {
        auto bytes = bin.read(path);
        try {
            auto archive = content::retail::parse_emi(bytes);
            count += archive.entries.size();
            visit(bytes, archive);
        } catch (const std::exception& e) {
            throw std::runtime_error(path + " " + e.what());
        }
    }
    require(count == 6344, "expected 6344 USA archive entries");
}

template <class Check> void archives(const Disc& bin, Check check) {
    visit_archives(bin, [&](const auto& bytes, content::retail::EmiArchive& archive) {
        if (check(archive)) require(content::retail::encode_emi(archive) == bytes, "archive bytes changed");
    });
}

struct MissingMedia {};

inline int run(void (*retail)(const Disc&), void (*synthetic)() = nullptr) {
    try {
        if (synthetic) {
            synthetic();
            return 0;
        }
        auto root = std::getenv("BOF3_DISC_DIR");
        if (!root || !*root) return 77;
        retail(Disc(root));
        return 0;
    } catch (MissingMedia) {
        return 77;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}

inline int run(int argc, void (*synthetic)(), void (*retail)(const Disc&)) {
    return run(retail, argc == 1 ? synthetic : nullptr);
}

} // namespace corpus
