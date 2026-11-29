#pragma once

/// The facts about what this device runs that both its `/api/system` summary and its own row on the network map carry, written in one place so the two cannot differ.

#include <cstddef>

namespace mm {

class JsonSink;

/// Write the board's facts as "<revision> <flashMB> <psramMB> <psramMode>", the line MoonBase reads back from the saved config to answer them while the app is away; empty off an ESP32.
void formatHardware(char* out, size_t len);

/// Append `,"mode":N`, and `,"moonbaseMismatch":"…"` and `,"coprocessorMismatch":"…"` while each image is behind the app: the reader's level, developer following `latest`, and what a peer's map marks.
void writeDeviceFacts(JsonSink& sink);

}  // namespace mm
