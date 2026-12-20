// SPDX-License-Identifier: GPL-2.0-or-later
// What the recompiler of shadPS4 asks of the rest of the emulator. What it complains about becomes an exception, so that a
// shader that cannot be translated does not stop the game. Adapted from switch_log.cpp, switch_fs_stubs.cpp and
// switch_boost_throw.cpp, in switch/gpulib/shim of OlympusPort, by KaueSantosOFC.
#include <new>
#include <stdexcept>
#include <string>
#include "common/assert.h"
#include "common/io_file.h"
#include "common/logging/log.h"
#include "common/path_util.h"
#include "shaders.h"

namespace {
thread_local std::string last_message;
}

namespace Common::Log {
bool ShouldLog(Level level) { return level >= Level::warn; }
void Write(std::string_view log_class, Level, const char*, int, const char* function, std::string&& message) {
    last_message = std::string(log_class) + " " + function + ": " + message;
}
} // namespace Common::Log

void assert_fail_impl() { throw std::runtime_error(last_message.empty() ? "assertion failed" : last_message); }
[[noreturn]] void unreachable_impl() { throw std::runtime_error("unreachable: " + last_message); }
void assert_fail_debug_msg(const char* message) {
    last_message = message;
    assert_fail_impl();
}

namespace Common::FS { /* only for dumps, which are off */
IOFile::IOFile(const std::filesystem::path&, FileAccessMode, FileType, FileShareFlag) {}
IOFile::~IOFile() = default;
const std::filesystem::path& GetUserPath(PathType) {
    static const std::filesystem::path none;
    return none;
}
} // namespace Common::FS

namespace boost::container {
void throw_bad_alloc() { throw std::bad_alloc(); }
void throw_out_of_range(const char* what) { throw std::out_of_range(what); }
void throw_length_error(const char* what) { throw std::length_error(what); }
void throw_logic_error(const char* what) { throw std::logic_error(what); }
void throw_runtime_error(const char* what) { throw std::runtime_error(what); }
} // namespace boost::container

extern "C" int gow3_guest_readable(uint64_t address, uint64_t size) { return shader_can_read(address, size); }
