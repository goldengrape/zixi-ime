#pragma once
#include "common.hpp"
#include <filesystem>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace hl {
inline std::filesystem::path path_from_utf8(const std::string& name) {
    return std::filesystem::u8path(name);
}
inline void unmap_file(const char* ptr, size_t length) noexcept {
#ifdef _WIN32
    (void)length;
    UnmapViewOfFile(ptr);
#else
    munmap(const_cast<char*>(ptr), length);
#endif
}
inline const char* map_file(const std::string& filename, size_t min_length, size_t& length) {
    constexpr u64 limit = std::numeric_limits<size_t>::max();
#ifdef _WIN32
    HANDLE f = CreateFileW(path_from_utf8(filename).c_str(), GENERIC_READ, FILE_SHARE_READ,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    require(f != INVALID_HANDLE_VALUE, "cannot open file: " + filename);
    LARGE_INTEGER bytes{};
    if (GetFileType(f) != FILE_TYPE_DISK || !GetFileSizeEx(f, &bytes) || bytes.QuadPart < 0 ||
        u64(bytes.QuadPart) < min_length || u64(bytes.QuadPart) > limit) {
        CloseHandle(f);
        throw std::runtime_error("invalid file size: " + filename);
    }
    HANDLE mapping = CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr);
    CloseHandle(f);
    require(mapping != nullptr, "cannot create file mapping: " + filename);
    auto p = static_cast<const char*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
    CloseHandle(mapping);
    require(p != nullptr, "cannot map file: " + filename);
    length = static_cast<size_t>(bytes.QuadPart);
#else
    int fd = open(filename.c_str(), O_RDONLY | O_CLOEXEC);
    require(fd >= 0, "cannot open file: " + filename);
    struct stat st{};
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 0 ||
        u64(st.st_size) < min_length || u64(st.st_size) > limit) {
        close(fd);
        throw std::runtime_error("invalid file size: " + filename);
    }
    void* mem = mmap(nullptr, size_t(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    require(mem != MAP_FAILED, "cannot map file: " + filename);
    const char* p = static_cast<const char*>(mem);
    length = static_cast<size_t>(st.st_size);
#endif
    return p;
}
} // namespace hl
