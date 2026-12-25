#pragma once

// Umbrella header exposing core primitives, utilities, FnView, RAII, format, memory, and 1:1 subsystem namespaces.

#include <engine/core/base.hpp>
#include <engine/core/fn_view.hpp>
#include <engine/core/format/format.hpp>
#include <engine/core/memory/memory.hpp>
#include <engine/core/raii/raii.hpp>
#include <engine/core/save/vfs_save_store.hpp>

namespace core::jobs {
using core::JobSystem;
} // namespace core::jobs

namespace core::log {
using core::ApplyLogFilter;
using core::LogChannel;
using core::LogEmit;
using core::LogLevel;
using core::LogRecord;
using core::SetLogLevel;
} // namespace core::log

namespace core::random {
using core::RNGHub;
using core::Xoshiro256PlusPlus;
} // namespace core::random

namespace core::vfs {
using io::AsyncVFS;
using io::ByteSource;
using io::DirEntry;
using io::EntryInfo;
using io::Mount;
using io::Vfs;
using io::VfsError;
using io::WritableMount;
} // namespace core::vfs

namespace core::save {
using io::DecodeSaveArchive;
using io::EncodeSaveArchive;
using io::ISaveSlotStore;
using io::MemorySaveSlotStore;
using io::SaveArchive;
using io::SaveArchiveError;
using io::SaveSection;
using io::SaveSlotRecord;
using io::SectionKind;
using io::VFSSaveStore;
using io::VFSSaveStoreOptions;
} // namespace core::save

namespace core::image {
using core::format::image::AsyncTextureCacheStats;
using core::format::image::AsyncTextureDecoder;
using core::format::image::BackendName;
using core::format::image::Decode;
using core::format::image::DecodedImage;
using core::format::image::DecodedKTX2Header;
using core::format::image::EncodePNG;
using core::format::image::ImageDecodeLimits;
} // namespace core::image

namespace core::gltf {
using core::format::gltf::BackendName;
using core::format::gltf::DecodedGLTFTextures;
using core::format::gltf::DecodedModelSummary;
using core::format::gltf::DecodeTextures;
} // namespace core::gltf

namespace core::video {
using core::format::video::IMovieSource;
using core::format::video::MovieCodec;
using core::format::video::OpenMovie;
} // namespace core::video

namespace core::markdown {
using core::format::markdown::MarkdownDocument;
using core::format::markdown::MarkdownOptions;
using core::format::markdown::Parse;
} // namespace core::markdown

namespace core::zstd {
using core::format::zstd::Compress;
using core::format::zstd::Decompress;
using core::format::zstd::ZstdError;
} // namespace core::zstd
