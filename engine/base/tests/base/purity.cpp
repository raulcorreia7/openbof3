// Compiled with tests/base/poison ahead of the system include path: any host or OS header reached
// from a primitive or io header resolves to a poison header and stops the build.
#include <engine/base/bytes.hpp>
#include <engine/base/checked.hpp>
#include <engine/base/hash.hpp>
#include <engine/base/io/name_table.hpp>
#include <engine/base/io/packages.hpp>
#include <engine/base/io/path.hpp>
#include <engine/base/io/read_queue.hpp>
#include <engine/base/io/save_archive.hpp>
#include <engine/base/io/source.hpp>
#include <engine/base/io/vfs.hpp>
#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>
