/// @module platform

/// Pins the host's file streams to the platform contract: a stream answers from the handle it holds, as a device's filesystem does.

#include "doctest.h"
#include "platform/platform_fs.h"
#include "platform/host/host_fs.h"   // hostFsPath: the file under the test's data root

#include <filesystem>

#ifndef _WIN32   // Windows refuses to remove a file that is open, which is the case this pins
TEST_CASE("A read stream sizes its file from the handle it holds, after the file's name is gone") {
    REQUIRE(mm::platform::fsWriteAtomic("/stream-size.txt", "1234567", 7));
    mm::platform::FsReadStream h;
    REQUIRE(mm::platform::fsReadStreamOpen(h, "/stream-size.txt"));
    std::error_code ec;
    std::filesystem::remove(mm::platform::hostFsPath("/stream-size.txt"), ec);   // from outside the platform, which refuses it while the stream is open
    REQUIRE_FALSE(ec);
    CHECK(mm::platform::fsReadStreamSize(h) == 7);
    char buf[8] = {};
    CHECK(mm::platform::fsReadStreamRead(h, buf, sizeof(buf)) == 7);
    mm::platform::fsReadStreamClose(h);
}
#endif
