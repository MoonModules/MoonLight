# Guition JC8012P4A1

The 10.1 inch Guition JC8012P4A1C-I-W-Y. An ESP32-P4, 16 MB flash, 32 MB of hex PSRAM, and an ESP32-C6 for Wi-Fi on the same SDIO pins as the other P4 boards: clock 18, command 19, data 14 to 17, reset 54. There is no Ethernet PHY. The boot log names the chip revision, and the image is `esp32p4rev1` or `esp32p4rev3` for that revision. The P4 image reads flash as quad I/O at 80 MHz.

The glass is a JD9365 over two MIPI-DSI lanes. It scans 800 by 1280. [Dsi](../../moonmodules/light/drivers.md#dsi) turns that by 90 or 270 degrees and fits the grid onto a 1280 by 800 mount. A grid that divides the mount keeps an integer scale. A larger grid is scaled down so the picture stays inside the scan. The scan keeps two framebuffers. The enlargement writes the one the glass is not reading, and the scan takes it at its next restart. Batch 2602, and any batch below 2624, uses the JD9365 v1 table. The 16-bit scan uses that table's 60 MHz pixel clock. The 24-bit scan uses 40 MHz, which reads the same number of bytes a second. At 60 MHz the bridge cannot fetch the 24-bit frame from PSRAM, and the glass flashes white over part of the picture. A batch of 2624 or higher is a different table and is not driven here.

These grids divide that mount, so each light stays a whole number of panel pixels. The device model starts at 160 by 100. A local effect can use a larger one. Every grid is fitted onto the same glass.

| Grid | Lights | Enlarged by |
|---|---|---|
| 160x100 | 16,000 | 8 |
| 320x200 | 64,000 | 4 |
| 640x400 | 256,000 | 2 |
| 1280x800 | 1,024,000 | 1 |

The [Guition JC8012P4A1 v1](../device-models.md#guition-jc8012p4a1-v1) device model adds that driver with the JD9365 v1 panel, reset pin 27, backlight pin 23, a turn of 270 and a 160 by 100 grid.

| Signal | GPIO |
|---|---|
| LCD reset | 27 |
| Backlight | 23, on while the driver runs |
| DSI PHY | the on-chip 2.5 V regulator, channel 3 |

The backlight pin is held on while the driver runs. The HDMI output uses this same DSI PHY. A second open is refused, and the status names the output that holds it.

The touch controller is a GSL3680 at I2C address `0x40`, SDA 7, SCL 8, reset 22, interrupt 21. The driver does not read it.
