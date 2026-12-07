#pragma once
/// The JD9365 command bytes for the Guition JC8012P4A1, batches below 2624.
///
/// Packed as command, length, then that many parameter bytes. Pixel format, sleep-out and display-on are not in the table: the bring-up appends them, so one table serves RGB565 and RGB888.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/// The packed command bytes.
const uint8_t* jd9365Commands(void);
/// The number of bytes at jd9365Commands().
size_t jd9365CommandBytes(void);

#ifdef __cplusplus
}
#endif
