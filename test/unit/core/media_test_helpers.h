#pragma once

#include "doctest.h"
#include "platform/platform_fs.h"
#include "unit/system_temp_dir.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace mm::test {

/// Scoped temporary filesystem root mounted for GIF and video service tests.
struct TempMediaFs {
    /// The root before this one, put back when the fixture leaves.
    std::string prev;
    /// Host path to the mounted temporary root directory.
    std::string dir;

    /// Create and mount a fresh temporary filesystem root prefixed with `prefix`.
    explicit TempMediaFs(const char* prefix)
        : prev(mm::platform::fsRootPath() ? mm::platform::fsRootPath() : ""), dir(mm::uniqueTempDir(prefix)) {
        std::filesystem::create_directories(dir);
        mm::platform::fsUnmount();
        mm::platform::fsSetRoot(dir.c_str());
        REQUIRE(mm::platform::fsMount());
    }

    /// Unmount, put the earlier root back, and delete the temporary directory.
    ~TempMediaFs() {
        mm::platform::fsUnmount();
        mm::platform::fsSetRoot(prev.c_str());
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }

    /// Write raw `bytes` atomically to `path` inside the mounted filesystem.
    void writeBytes(const char* path, const std::vector<uint8_t>& bytes) const {
        REQUIRE(mm::platform::fsWriteAtomic(path, reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    }

    /// Return the host OS path for relative path `rel`.
    std::string osPath(const char* rel) const {
        return dir + "/" + rel;
    }
};

/// Emit `packed` LZW bytes as length-prefixed GIF sub-blocks terminated by 0x00.
inline void appendGifSubBlocks(std::vector<uint8_t>& out, const std::vector<uint8_t>& packed) {
    for (size_t off = 0; off < packed.size(); off += 255) {
        const size_t chunk = (packed.size() - off) < 255 ? (packed.size() - off) : 255;
        out.push_back(static_cast<uint8_t>(chunk));
        out.insert(out.end(), packed.begin() + static_cast<ptrdiff_t>(off),
                   packed.begin() + static_cast<ptrdiff_t>(off + chunk));
    }
    out.push_back(0x00);
}

}  // namespace mm::test
