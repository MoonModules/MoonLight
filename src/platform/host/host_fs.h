#pragma once

/// The host's one mapping from an API path to a file under the filesystem root, shared by the host's platform files.

#include <filesystem>

namespace mm::platform {

/// `apiPath` mapped onto the filesystem root and normalized; empty when it escapes the root or names an SD card that is not mounted.
std::filesystem::path hostFsPath(const char* apiPath);

}  // namespace mm::platform
