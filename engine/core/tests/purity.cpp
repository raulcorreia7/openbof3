// Compiled with tests/base/poison ahead of the system include path: any host or OS header reached
// from a primitive or io header resolves to a poison header and stops the build.
#include <engine/core/bytes.hpp>
#include <engine/core/checked.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/io/name_table.hpp>
#include <engine/core/io/packages.hpp>
#include <engine/core/io/path.hpp>
#include <engine/core/io/read_queue.hpp>
#include <engine/core/io/save_archive.hpp>
#include <engine/core/io/source.hpp>
#include <engine/core/io/vfs.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
