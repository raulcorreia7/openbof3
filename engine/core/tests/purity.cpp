// Compiled with tests/base/poison ahead of the system include path: any host or OS header reached
// from a primitive or io header resolves to a poison header and stops the build.
#include <engine/core/bytes.hpp>
#include <engine/core/checked.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/save/save_archive.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/name_table.hpp>
#include <engine/core/vfs/packages.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/read_queue.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/core/vfs/vfs.hpp>
