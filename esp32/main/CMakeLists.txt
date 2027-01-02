# Core's and the light domain's sources, the lists every build reads.
include(${CMAKE_CURRENT_LIST_DIR}/../../src/core/sources.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/../../src/light/sources.cmake)

idf_component_register(
    SRCS
        "main.cpp"
        "../../src/main.cpp"
        # The shared type registry, compiled beside main.cpp here and beside the scenario runner on
        # host, so one list serves both: src/module_types.cpp carries the reason.
        "../../src/module_types.cpp"
        ${MM_CORE_SOURCES}
        ${MM_LIGHT_SOURCES}
        "../../src/platform/esp32/platform_esp32.cpp"
        "../../src/platform/esp32/platform_esp32_heap.cpp"
        "../../src/platform/esp32/moonlive_emit_xtensa.cpp"
        "../../src/platform/esp32/moonlive_emit_riscv.cpp"
        "../../src/platform/esp32/moonlive_asm_xtensa.cpp"
        "../../src/platform/esp32/moonlive_asm_riscv.cpp"
        "../../src/platform/esp32/platform_esp32_fs.cpp"
        "../../src/platform/esp32/platform_esp32_sdmmc.cpp"
    "../../src/platform/esp32/platform_esp32_h264.cpp"
        "../../src/platform/esp32/platform_esp32_ota.cpp"
        "../../src/platform/esp32/platform_esp32_improv.cpp"
        "../../src/platform/esp32/platform_esp32_rmt.cpp"
        "../../src/platform/esp32/platform_esp32_pwm.cpp"
        "../../src/platform/esp32/rmt_hi_vector.S"
        "../../src/platform/esp32/platform_esp32_tasks.cpp"
        "../../src/platform/esp32/platform_esp32_worker.cpp"
        "../../src/platform/esp32/platform_esp32_gpio.cpp"
        "../../src/platform/esp32/platform_esp32_i80.cpp"
        "../../src/platform/esp32/platform_esp32_hub75.cpp"
        "../../src/platform/esp32/platform_esp32_lcdcam.cpp"
        "../../src/platform/esp32/platform_esp32_moon_i80.cpp"
        "../../src/platform/esp32/platform_esp32_parlio.cpp"
        "../../src/platform/esp32/platform_esp32_spi_leds.cpp"
        "../../src/platform/esp32/platform_esp32_i2s.cpp"
        "../../src/platform/esp32/platform_esp32_i2c.cpp"
        "../../src/platform/esp32/platform_esp32_ir.cpp"
        "../../src/platform/esp32/platform_esp32_usb_midi.cpp"
        "../../src/platform/esp32/platform_esp32_usbvideo.cpp"
        "../../src/platform/esp32/platform_esp32_video.cpp"
        "../../src/platform/esp32/platform_esp32_es8311.cpp"
        "../../src/platform/esp32/platform_esp32_hdmi.cpp"
        "../../src/platform/esp32/platform_esp32_hdmi_modes.c"
        "../../src/platform/esp32/platform_esp32_dsi.cpp"
    INCLUDE_DIRS
        "../../src"
        "../../src/platform/esp32"
)
# Note: no explicit REQUIRES — the component relies on IDF's default common
# requirements, which already transitively expose driver/, esp_timer, nvs_flash,
# esp_https_ota, esp_driver_rmt, etc. Adding an explicit REQUIRES switches the
# component to strict mode and would hide every implicitly-available component,
# breaking the existing files. esp_driver_rmt's include dir is already on the
# compile line via the common set, so platform_esp32_rmt.cpp finds driver/rmt_*.h.

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)

# The script compiler runs once per script load, never per frame, so it is built for size: the code it emits is the same either way.
set_source_files_properties("../../src/core/moonlive/MoonLiveCompiler.cpp" PROPERTIES COMPILE_OPTIONS "-Os")

# The C3's one 2496 KB app slot: there the domain-neutral core, off the render path, builds for size, and the light domain, the
# module registry and the platform layer, where the frame runs, stay at -O2. All -O2 outgrows the slot; all -Os slows the frame.
if(CONFIG_IDF_TARGET_ESP32C3)
    set_source_files_properties(${MM_CORE_SOURCES} PROPERTIES COMPILE_OPTIONS "-Os")
endif()

# module_types.cpp holds every module's code and sits at GCC's inline-unit-growth cap (40%). At 30, the value read on a board, the inliner stops sooner, leaving the calls that pay least for their size: about 1.5% off the image.
set_source_files_properties("../../src/module_types.cpp" PROPERTIES COMPILE_OPTIONS "--param=inline-unit-growth=30")

# Xtensa: interleave literal pools into the text section (-mauto-litpools). Required by MM_RAMFUNC
# (IRAM_ATTR) on TEMPLATE functions: a comdat instantiation's code lands in `.iram1.*` but its literal
# pool in `.literal._Z…`, which the IDF linker script keeps in flash — out of l32r's backward reach
# ("dangerous relocation: literal placed after use"). Auto-litpools makes each function self-contained.
# RISC-V targets (P4) place constants inline natively and don't know the flag.
if(CONFIG_IDF_TARGET_ARCH_XTENSA)
    target_compile_options(${COMPONENT_LIB} PRIVATE -mauto-litpools)
endif()

# Xtensa chips whose RMT lacks DMA (the classic ESP32 and the S2): the level-5 RMT refill vector (rmt_hi_vector.S) overrides a WEAK default, so
# nothing references its object and the linker would drop it. -u forces the symbol in.
if(CONFIG_IDF_TARGET_ARCH_XTENSA AND CONFIG_SOC_RMT_SUPPORTED AND NOT CONFIG_SOC_RMT_SUPPORT_DMA)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-u ld_include_rmt_hi_vector")
endif()

# Where build_info.cpp and its generated build_id.h live: the build identity's one unit.
set(BUILD_INFO_DIR ${COMPONENT_DIR}/../../src/core/util)

# Firmware-variant defines, set by moondeck/build/build_esp32.py via firmware_cmake_args().
# See docs/explanation/architecture/mooninstaller.md § Firmware vs board — "firmware" is the compiled
# binary variant; the physical "board" is a separate concept the device
# cannot identify on its own.
#
# MM_FIRMWARE_NAME: the firmware variant key (`esp32`, `esp32-lite`,
#                 `esp32-ethonly`, `esp32s3-opi`). Surfaced by
#                 SystemModule.firmware on the device card and used by
#                 FirmwareUpdateModule's release picker to filter to
#                 OTA-compatible binaries. Cache variables in ESP-IDF reach
#                 this CMakeLists but not the component compile line by
#                 default, so we forward it explicitly. Without this,
#                 build_info.cpp's `#ifndef` fallback kicks in and the device
#                 reports "firmware: unknown".
#
# MM_ETH_ONLY: set on `--firmware esp32-ethonly` (no WiFi compiled in).
#                The script also passes EXCLUDE_COMPONENTS for the WiFi libs;
#                this define gates the WiFi source paths in platform_esp32.cpp
#                and the platform::hasWiFi compile-time flag.
#
# MM_NO_ETH: set on firmwares with no Ethernet driver (no EMAC and no SPI PHY fragment)
#                (today: `esp32s3-qspi-lite`, `esp32c3`, `esp32s2`).
#                Without the EMAC headers, the on-chip Ethernet code in
#                platform_esp32.cpp won't compile; this define stubs the
#                eth* platform functions to return false/empty, mirroring
#                the host platform layer.
if(MM_FIRMWARE_NAME)
    # build_esp32.py passes the bare key and the quotes go on here, as the Teensy build does: idf.py
    # strips quotes from a -D value before comparing it with the cache, so a quoted value never
    # matched and re-ran CMake on every build.
    set_property(SOURCE ${BUILD_INFO_DIR}/build_info.cpp APPEND PROPERTY COMPILE_DEFINITIONS MM_FIRMWARE_NAME="${MM_FIRMWARE_NAME}")
endif()
if(MM_MOONBASE_FAMILY)
    # The MoonBase image the board takes (build_esp32.py's migration_family), quoted here as MM_FIRMWARE_NAME above.
    set_property(SOURCE ${BUILD_INFO_DIR}/build_info.cpp APPEND PROPERTY COMPILE_DEFINITIONS MM_MOONBASE_FAMILY="${MM_MOONBASE_FAMILY}")
endif()
if(MM_RELEASE)
    # Quoted here, as MM_FIRMWARE_NAME above. Release-channel tag (latest / vX.Y.Z); only the
    # release workflow sets it, so local builds fall through to build_info.cpp's #ifndef "" default.
    set_property(SOURCE ${BUILD_INFO_DIR}/build_info.cpp APPEND PROPERTY COMPILE_DEFINITIONS MM_RELEASE="${MM_RELEASE}")
endif()
if(MM_VERSION)
    # Quoted here too. The computed semver (compute_version.py): the core
    # for a stable tag, <core>-dev.<N> for a moving latest build. Only the release
    # pipeline sets it; a local build falls through to build_info.cpp's #ifndef
    # default (library.json). Overrides the header's #ifndef so the binary, the
    # release asset names, and the manifest all carry the same version.
    set_property(SOURCE ${BUILD_INFO_DIR}/build_info.cpp APPEND PROPERTY COMPILE_DEFINITIONS MM_VERSION="${MM_VERSION}")
endif()
if(MM_ETH_ONLY)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MM_NO_WIFI)
endif()
if(MM_PANEL_CARDS)
    # Links PanelCardDriver (panel receiver cards over raw L2). Opt-in per firmware because the
    # cards want a gigabit link and no CONFIG_SOC_* macro distinguishes a gigabit board from a
    # 100 Mbit one — see the gate in src/main.cpp.
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MM_PANEL_CARDS)
endif()
if(MM_NO_ETH)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MM_NO_ETH)
endif()

# MM_MAX_GPIO — the highest valid GPIO for this chip, the default clamp for
# Control.h's Pin controls. Derived from the IDF's own per-chip soc-cap
# (CONFIG_SOC_GPIO_PIN_COUNT, exposed as a CMake var after `idf.py set-target`):
# count-1 is the max index (62 on the S31 → 61). Injecting it here keeps Control.h
# core (no platform/IDF include) while the value stays IDF-sourced, not hand-kept.
if(CONFIG_SOC_GPIO_PIN_COUNT)
    math(EXPR MM_MAX_GPIO "${CONFIG_SOC_GPIO_PIN_COUNT} - 1")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MM_MAX_GPIO=${MM_MAX_GPIO})
endif()

# The generated headers (build_id.h, ui_embedded.h, script_catalog.h): the one list every build includes.
# The interpreter is the one CMake finds as the IDF does (PATH, the IDF environment), since the IDF's venv names it `python.exe` on Windows and
# `python3` elsewhere, and its container carries no uv, the host build's route.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(MM_PYTHON ${Python3_EXECUTABLE})
include(${COMPONENT_DIR}/../../src/generated_headers.cmake)

add_dependencies(${COMPONENT_LIB} ui_embed build_info_gen moonlive_catalog)
