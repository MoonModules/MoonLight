# Sample Video Fixtures for ESP32-S3, MatrixPortal S3, and Waveshare RGB Matrix Hub

Small, hardware-ready `.mp4` and `.avi` test clips for `PictureService` (`source = video`) and `PictureEffect`. Every file is under LittleFS's 256 KB flash upload cap so it uploads directly to `/videos/` via the Web UI File Manager without requiring an SD card.

| File | Target | Size | Resolution & FPS | Codec / Purpose |
| :--- | :--- | ---: | :--- | :--- |
| `esp32s3_plasma_64x64_mjpeg.mp4` | Generic ESP32-S3 (incl. 4 MB flash) | 33.5 KB | 64×64 @ 15 fps (36 frames) | Faststart baseline MJPEG MP4 (`SOF0` `4:2:0`), ESP32 ROM TJpgDec |
| `matrixportal_s3_128x128_mjpeg.mp4` | Adafruit MatrixPortal S3 (`esp32s3-qspi`) | 170.6 KB | 128×128 @ 15 fps (36 frames) | Faststart baseline MJPEG MP4 (`SOF0` `4:2:0`), neon tunnel + scan bar |
| `waveshare_hub_128x128_mjpeg.mp4` | Waveshare RGB Matrix Hub (`esp32s3-opi`) | 156.2 KB | 128×128 @ 20 fps (40 frames) | Faststart baseline MJPEG MP4 (`SOF0` `4:2:0`), synthwave sunset |
| `waveshare_hub_128x128_mjpeg.avi` | Waveshare Hub / ESP32-S3 | 161.8 KB | 128×128 @ 20 fps (40 frames) | RIFF AVI MJPEG (`SOF0` `4:2:0`) companion for `.mp4` vs `.avi` testing |
| `host_h264_128x128.mp4` | Host / ESP32 diagnostic | 13.5 KB | 128×128 @ 25 fps (60 frames) | Standard H.264 (`avc1`, `yuv420p`) — plays on Host; triggers clean H.264 warning on ESP32 |

Each ESP32-S3 sample includes 4 corner orientation markers (**Red** top-left, **Green** top-right, **Blue** bottom-left, **White** bottom-right) to verify HUB75 panel wiring, rotation, and RGB channel order.

## Encoding Your Own ESP32-S3 MP4s

```bash
ffmpeg -i input.mp4 \
  -vf "scale=128:128:force_original_aspect_ratio=decrease,pad=128:128:(ow-iw)/2:(oh-ih)/2,fps=15" \
  -an -c:v mjpeg -pix_fmt yuvj420p -q:v 7 -movflags +faststart \
  output_esp32s3.mp4
```
