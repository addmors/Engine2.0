#pragma once

#include <Windows.h>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>

namespace engine {
inline void writeAtomicFile(const std::filesystem::path& file, const std::string& text,
                            const std::string& uniqueSuffix)
{
    const auto check = [](bool condition, const char* message) {
        if (!condition) { throw std::runtime_error(message); }
    };
    std::filesystem::path temporary;
    bool ownsTemporary = false;
    try {
        const auto destination = std::filesystem::absolute(file).lexically_normal();
        temporary = destination;
        temporary += ".tmp-" + uniqueSuffix;
        // Unique sibling, exclusively created. Never truncate the destination.
        const auto handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
            CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        check(handle != INVALID_HANDLE_VALUE, "Cannot create temporary file");
        ownsTemporary = true;
        DWORD written = 0;
        const bool wrote = text.size() <= std::numeric_limits<DWORD>::max()
            && WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &written, nullptr)
            && written == text.size() && FlushFileBuffers(handle);
        const bool closed = CloseHandle(handle) != 0;
        check(wrote && closed, "Cannot write/flush temporary file");
        // Atomic same-volume replacement. An error leaves the old file intact.
        if (!MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Cannot replace file");
        }
        temporary.clear();
    } catch (...) {
        if (ownsTemporary && !temporary.empty()) {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
        }
        throw;
    }
}
} // namespace engine
