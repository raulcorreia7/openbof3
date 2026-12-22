// Compiled with tests/base/poison ahead of the system include path: any host or OS header reached
// from a base or io header resolves to a poison header and stops the build.
#include <foundation/base/bytes.hpp>
#include <foundation/base/checked.hpp>
#include <foundation/base/hash.hpp>
#include <foundation/base/strings.hpp>
#include <foundation/base/types.hpp>
#include <foundation/io/name_table.hpp>
#include <foundation/io/packages.hpp>
#include <foundation/io/path.hpp>
#include <foundation/io/read_queue.hpp>
#include <foundation/io/save_archive.hpp>
#include <foundation/io/source.hpp>
#include <foundation/io/vfs.hpp>
