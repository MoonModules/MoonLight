cmake_minimum_required(VERSION 3.20)
# A compiler cache where one is installed: a rebuild after a clean, or of a configuration built before, reuses every identical compile (build-system.md, The compiler cache).
find_program(CCACHE_PROGRAM ccache)
if(CCACHE_PROGRAM)
    set(CMAKE_C_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
    set(CMAKE_CXX_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
endif()
project(MoonLight LANGUAGES CXX)

# `uv` is the project's Python launcher (see CLAUDE.md / moondeck/MoonDeck.md).
# The build invokes Python helpers for build_id.h generation and UI embedding;
# resolving them through `uv run python …` keeps Windows (where `python3` isn't
# on PATH) on the same path as macOS / Linux without a `find_package(Python3)`
# detour and without per-host scaffolding.
find_program(UV_EXECUTABLE NAMES uv REQUIRED
             HINTS "$ENV{USERPROFILE}/.local/bin" "$ENV{HOME}/.local/bin")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Emit build/<host>/compile_commands.json — the compilation database clangd reads to give
# real diagnostics in the editor (it needs the actual include paths and flags, not guesses).
# On by default because it costs nothing, is ignored by every consumer that doesn't want it,
# and a missing database is the single most common reason clangd reports phantom errors.
# `.clangd` at the repo root points at it; see docs/contributing/coding-standards.md § Editor setup.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Windows builds with clang-cl (`-T ClangCL`, from build_host.py), which takes MSVC's command line: CMake's
# MSVC branch below is that command line, and /W4 /WX is clang-cl's spelling of -Wall -Wextra -Werror.
if(MSVC)
    add_compile_options(/W4 /WX)
    # Microsoft's headers mark the standard C library (strcpy, sprintf, fopen, localtime, …)
    # as deprecated, and /WX makes that fatal. Silence the family:
    # the code uses these standard functions deliberately and consistently with
    # the POSIX side, and the "secure" `_s` variants are a Microsoft extension.
    # NOMINMAX: windows.h otherwise defines min and max macros, which break every std::min and std::max call after it.
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS
                            _WINSOCK_DEPRECATED_NO_WARNINGS NOMINMAX)
    # Static MSVC runtime so the Windows binary doesn't need vcredist.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
    # Tier zero on top of -Wall -Wextra: five warnings that catch real defects the base set
    # misses. -Wdouble-promotion is the one that earns its place here specifically — the Xtensa
    # has no FPU, so an accidental float->double promotion is a silent softfloat call in the
    # render path, and it enforces the integer-math rule the coding standards ask for.
    add_compile_options(-Wall -Wextra -Werror
                        -Wshadow -Wnon-virtual-dtor -Wdouble-promotion
                        -Wimplicit-fallthrough -Wnull-dereference)

    # GCC decides seven warnings from what its optimizer inlined, so whether one fires depends on the build type: GCC 16.1 in Release
    # raises 937 across 120 files that GCC 13 in Debug, CI's build, never sees, nearly all on a pointer GCC cannot follow through an
    # inlined call, some inside libstdc++, glibc and miniaudio, where no source change reaches. In an optimized build they print, to be
    # read, and stop failing it; in Debug, where they fire only on a real fault, they stay fatal. Clang reports -Wnull-dereference only
    # for a provable null, so there it stays fatal everywhere.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_compile_options("$<$<NOT:$<CONFIG:Debug>>:-Wno-error=null-dereference;-Wno-error=array-bounds;-Wno-error=stringop-overflow;-Wno-error=stringop-overread;-Wno-error=restrict;-Wno-error=maybe-uninitialized;-Wno-error=format-truncation>")
    endif()

    # Hot-path discipline, enforced by the compiler. MM_NONBLOCKING marks tick/tick20ms/tick1s
    # (platform.h); -Wfunction-effects then checks TRANSITIVELY that nothing they reach
    # allocates or blocks, through the whole call graph. Clang 20+ only; the flag does not
    # exist on GCC, so the ESP32 build gets no hot-path check — src/platform/esp32/ is
    # analyzed only where the host build reaches it (docs/reference/testing.md § Static analysis).
    # Probe for the flag instead of inferring it from a version: AppleClang reports its own
    # version line (the CI macos-14 runner reads >= 20 while predating the warning), so a version
    # comparison enables -Wfunction-effects on toolchains that reject it — and it is -Werror.
    include(CheckCXXCompilerFlag)
    check_cxx_compiler_flag(-Wfunction-effects MM_HAS_WFUNCTION_EFFECTS)
    if(MM_HAS_WFUNCTION_EFFECTS)
        # -Wno-error is PERMANENT: check_code counts these sites (docs/reference/metrics/code.json)
        # and that count may only fall, while each site stays a judgment (a driver may have to wait
        # on hardware), so failing the build on them would block every other gate.
        add_compile_options(-Wfunction-effects -Wno-error=function-effects)
        # A stack frame over 512 bytes, counted the same way: a task's stack is sized for its deepest call, so one large frame costs every task that reaches it.
        # Here rather than for every compiler: the code check reads this build's saved findings, and the frame a Release build lays out is the one a task pays for.
        add_compile_options(-Wframe-larger-than=512 -Wno-error=frame-larger-than)
        # Each file's findings are kept beside its object, so the code check reads the whole tree after an incremental build instead of a clean one.
        # Chained in front of ccache when it is there: a cached compile replays the compiler's output, so its findings are kept too.
        # Through uv like every build helper: a configure run under `uv run --script` would otherwise cache that run's temporary Python.
        list(PREPEND CMAKE_CXX_COMPILER_LAUNCHER "${UV_EXECUTABLE}" run --no-project python "${CMAKE_SOURCE_DIR}/moondeck/build/diag_launcher.py")
    endif()
endif()

# MM_MOONLIVE_NO_HOST_JIT builds this machine the way a host with NO MoonLive backend sees the
# code. Every x86-64 host is one (Windows, Linux, Intel macOS ship no backend), so a test that
# wrongly presumes a compile succeeds passes on the arm64 bench and fails only once CI runs it.
# A compile DEFINITION rather than a CMAKE_CXX_FLAGS entry: this file configures warnings through
# add_compile_options, which does not consume that variable, so a flag passed there would reach the
# cache and never the compiler.
option(MM_MOONLIVE_NO_HOST_JIT "Build as a host with no MoonLive backend" OFF)
if(MM_MOONLIVE_NO_HOST_JIT)
    add_compile_definitions(MM_MOONLIVE_FORCE_NO_HOST_JIT=1)
endif()

# Core library. Most modules ship header-only; the ones that bridge to the platform (HTTP server,
# filesystem, …) ship as .h + .cpp, listed once in src/core/sources.cmake for every build.
include(src/core/sources.cmake)
add_library(mm_core STATIC
    ${MM_CORE_SOURCES}
)
# Core sees only core, the platform and the UI: its include root links those three folders of src/ and not light/, so a core file including
# light fails to compile (architecture: core without light). The links are symbolic, which Windows grants only in Developer Mode, so Windows
# keeps src/ as the root and the other hosts and CI hold the boundary. A target that also builds light adds src/ itself.
set(MM_CORE_ROOT ${CMAKE_SOURCE_DIR}/src)
if(NOT WIN32)
    set(MM_CORE_ROOT ${CMAKE_BINARY_DIR}/mm_core_root)
    file(MAKE_DIRECTORY ${MM_CORE_ROOT})
    foreach(dir core platform ui)
        file(CREATE_LINK ${CMAKE_SOURCE_DIR}/src/${dir} ${MM_CORE_ROOT}/${dir} SYMBOLIC)
    endforeach()
endif()
target_include_directories(mm_core PUBLIC ${MM_CORE_ROOT})
target_link_libraries(mm_core PUBLIC mm_platform)
# Every core header compiles on its own through that root (CMake's header set verification), since most of core is header-only and
# the sources above include only part of it. mm_tests depends on the check, so a test build fails on a crossing.
if(NOT WIN32 AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.24)
    # Named through the root, since a header set's base directory joins the include path, and src/ there would show light again.
    file(GLOB_RECURSE MM_CORE_HEADERS CONFIGURE_DEPENDS RELATIVE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/src/core/*.h)
    list(TRANSFORM MM_CORE_HEADERS PREPEND "${MM_CORE_ROOT}/")
    target_sources(mm_core PUBLIC FILE_SET HEADERS BASE_DIRS ${MM_CORE_ROOT} FILES ${MM_CORE_HEADERS})
    set_target_properties(mm_core PROPERTIES VERIFY_INTERFACE_HEADER_SETS ON)
    set(MM_CORE_HEADER_CHECK ON)   # the check's target exists only at generate time, so test/ reads this
endif()
# `add_dependencies(mm_core ui_embed)` is below, after the ui_embed target is defined.

# The computed semver (compute_version.py): the core for a stable tag, <core>-dev.<N> for a
# moving latest build. Only the release pipeline sets it (package_host.py --version); a local
# build falls through to build_info.cpp's #ifndef default, the same <core>-dev.<N> computed into
# build_id.h, so a host built from main reports the version latest carries. The same override the
# ESP32 build has (esp32/main/CMakeLists.txt), so a host binary reports the same precise
# version its release assets are named with, which is what lets the UI's update badge compare
# a running host against the `latest` channel at all. On build_info.cpp alone, so a new
# version leaves every other unit a compiler-cache hit (build_info.h).
if(MM_VERSION)
    set_property(SOURCE src/core/util/build_info.cpp APPEND PROPERTY COMPILE_DEFINITIONS MM_VERSION="${MM_VERSION}")
endif()
# A host build names its firmware as the release names its program, firmware-host-<os>-<arch>-v<version>.bin (package_host.py),
# so the Firmware card, the map and Home Assistant install it as they install a board, which takes its name from esp32/main/CMakeLists.txt.
if(ANDROID)   # before the Linux default: Android is Linux underneath, and the NDK's toolchain sets ANDROID
    set(MM_HOST_OS android)
elseif(APPLE)
    set(MM_HOST_OS macos)
elseif(WIN32)
    set(MM_HOST_OS windows)
else()
    set(MM_HOST_OS linux)
endif()
# The processor the program is built for: on Apple, CMAKE_OSX_ARCHITECTURES when it names one, since CMAKE_SYSTEM_PROCESSOR may name the host's.
set(MM_HOST_CPU "${CMAKE_SYSTEM_PROCESSOR}")
list(LENGTH CMAKE_OSX_ARCHITECTURES MM_OSX_ARCH_COUNT)
if(APPLE AND MM_OSX_ARCH_COUNT EQUAL 1)
    set(MM_HOST_CPU "${CMAKE_OSX_ARCHITECTURES}")
endif()
string(TOLOWER "${MM_HOST_CPU}" MM_HOST_CPU)
if(MM_HOST_CPU MATCHES "^(arm64|aarch64)$")
    set(MM_HOST_CPU arm64)
elseif(MM_HOST_CPU MATCHES "^(x86_64|amd64)$")
    set(MM_HOST_CPU x64)
else()
    unset(MM_HOST_CPU)   # a processor the release packages no program for: the name stays unknown
endif()
if(MM_HOST_CPU)
    set_property(SOURCE src/core/util/build_info.cpp APPEND PROPERTY COMPILE_DEFINITIONS MM_FIRMWARE_NAME="host-${MM_HOST_OS}-${MM_HOST_CPU}")
endif()

# Platform library (host). moonlive_emit.cpp is the host MoonLive backend (host-ISA
# codegen) — it lives here because emitted machine code is platform/ISA-specific.
add_library(mm_platform
    src/platform/host/platform_host.cpp
    src/platform/host/platform_host_audio.cpp
    src/platform/host/platform_host_hdmi.cpp
    src/platform/host/platform_host_dsi.cpp
    src/platform/host/platform_host_hdmi_linux.cpp
    src/platform/host/platform_host_video.cpp
    src/platform/host/platform_host_update.cpp
    src/platform/host/platform_host_machine.cpp
    src/platform/host/platform_host_threads.cpp
    src/platform/host/platform_host_pio.cpp
    src/platform/host/platform_host_gpio.cpp
    src/platform/rpi/hub75_pio_options.cpp
    src/platform/rpi/hub75_gpio_options.cpp
    src/platform/host/moonlive_emit_noarch.cpp
    src/platform/host/moonlive_asm_noarch.cpp
    src/platform/host/moonlive_emit_arm64.cpp
    src/platform/host/moonlive_emit_x86_64.cpp
    src/platform/host/moonlive_asm_arm64.cpp
    src/platform/host/moonlive_asm_x86_64.cpp
)
target_include_directories(mm_platform PUBLIC ${MM_CORE_ROOT} src/platform/host/)
# Winsock for the host socket surface; IPHLPAPI for real Ethernet link state and negotiated
# speed (PanelCardDriver warns below gigabit, and a ColorLight card tears rather than erroring).
# Npcap is deliberately NOT linked: platform_host.cpp resolves wpcap.dll at run time so the
# build needs no SDK and the binary runs without it.
# `dl` on Linux: miniaudio (platform_host_audio.cpp) runtime-links ALSA/PulseAudio via
# dlopen, so no audio SDK is a build requirement, the same no-SDK rule as Npcap above.
# `winhttp` on Windows: the one outbound HTTPS call (MoonCloud). It is the OS's own client, in the
# SDK Visual Studio already installs, so Windows needs no libcurl and no vendored TLS. The other
# platforms use libcurl for the same reason, each taking the stack its OS ships.
target_link_libraries(mm_platform PUBLIC $<$<PLATFORM_ID:Windows>:ws2_32> $<$<PLATFORM_ID:Windows>:iphlpapi>
                                          $<$<PLATFORM_ID:Windows>:winhttp>
                                          $<$<PLATFORM_ID:Linux>:dl> $<$<PLATFORM_ID:Linux>:pthread>
                                          $<$<PLATFORM_ID:Windows>:user32> $<$<PLATFORM_ID:Windows>:gdi32>
                                          $<$<PLATFORM_ID:Windows>:setupapi>)
# The HDMI output's window on macOS: AppKit for the window, Core Graphics for the displays and their modes, Core Animation
# for the layer showing the frame, IOKit for the monitor's EDID, all frameworks the OS ships, so the no-SDK rule holds.
# Objective-C++ with ARC for that one file, on Apple's clang only: GCC's Objective-C++ reads neither blocks nor ARC, so the
# GCC compile-proof build (build_host.py --gcc) has no macOS screen and the driver says so. On Windows the same window
# takes user32, gdi32 and setupapi (the EDID), all in the SDK.
# mDNS on macOS: the system's mDNSResponder through dns_sd, part of libSystem, and the machine's Bonjour name from SystemConfiguration, a framework the OS ships.
# On Linux, avahi-daemon through Avahi's client library, opened at runtime with the `dl` linked above, so the build needs no Avahi package.
# On Windows, the system's own responder through `DnsServiceRegister` in dnsapi, part of the SDK.
if(APPLE)
    target_sources(mm_platform PRIVATE src/platform/host/platform_host_mdns_mac.cpp)
    target_link_libraries(mm_platform PUBLIC "-framework SystemConfiguration" "-framework CoreFoundation")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(mm_platform PRIVATE src/platform/host/platform_host_mdns_linux.cpp)
elseif(WIN32)
    target_sources(mm_platform PRIVATE src/platform/host/platform_host_mdns_windows.cpp)
    target_link_libraries(mm_platform PUBLIC dnsapi)
endif()
if(APPLE AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    enable_language(OBJCXX)
    target_sources(mm_platform PRIVATE src/platform/host/platform_host_hdmi_mac.mm)
    target_compile_definitions(mm_platform PUBLIC MM_MAC_SCREEN=1)
    target_link_libraries(mm_platform PUBLIC "-framework AppKit" "-framework CoreGraphics" "-framework QuartzCore" "-framework IOKit")
    set_source_files_properties(src/platform/host/platform_host_hdmi_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    # The C++ files' launcher, so the code check reads this file's saved findings with the rest.
    set_target_properties(mm_platform PROPERTIES OBJCXX_COMPILER_LAUNCHER "${CMAKE_CXX_COMPILER_LAUNCHER}")
endif()

# The two libraries genuinely need each other: mm_core calls into the platform surface, and the
# platform's MoonLive backend calls back into core's target-independent IR passes (lowerWith ->
# spillToBudget, MoonLiveSpill.cpp). Declaring the cycle makes CMake repeat both archives on the
# link line until the symbols resolve. Apple's linker and MSVC search archives repeatedly and
# never noticed; GNU ld makes ONE left-to-right pass, so the reference from mm_platform back into
# mm_core is unresolved unless the cycle is declared.
# libcurl for the one outbound HTTPS call (MoonCloud Stats). The OS's own TLS rather than a
# vendored stack: present on macOS and every Linux distribution, and carrying its own certificate
# verification, so nothing about TLS lives in this repository.
#
# OPTIONAL on purpose. A machine without it still builds and MM_HAVE_CURL stays undefined, in which
# case httpsPost returns false and a report is simply not sent: a build must never fail over an
# opt-in statistic. The build prints which way it went, since "why did my device never report"
# would otherwise be invisible.
find_package(CURL QUIET)
if(CURL_FOUND)
    message(STATUS "libcurl ${CURL_VERSION_STRING}: MoonCloud reporting enabled")
    target_compile_definitions(mm_platform PRIVATE MM_HAVE_CURL)
    target_link_libraries(mm_platform PUBLIC CURL::libcurl)
elseif(DEFINED ENV{MM_PACKAGING} AND NOT WIN32)
    # A PACKAGED build is the one case where absent is not acceptable: the binary would ask for
    # consent and then be structurally unable to honor it, and nobody would find out. Optional
    # stays optional for a contributor's machine; a published artifact must be able to report.
    #
    # Keyed on MM_PACKAGING, which package_host.py exports and nothing else sets. Two earlier
    # signals were both wrong. MM_RELEASE reaches the build as a CMake -D from build_esp32.py and
    # is never an environment variable, so that branch could not fire and three of the four
    # published host binaries shipped with the feature compiled out. CI is set by every runner,
    # including the sanitizer lanes that configure CMake directly and legitimately have no libcurl,
    # so keying on it failed builds that produce no artifact at all.
    #
    # Windows is exempt, and for a reason that is now permanent rather than pending: it sends
    # through WinHTTP (httpsPost), so libcurl being absent there costs it nothing. Failing a
    # Windows build over a library it does not use would block a binary that reports perfectly.
    message(FATAL_ERROR
        "libcurl not found while packaging a release. A published build with the client compiled "
        "out asks for consent it can never honor. Install it in the job "
        "(Linux: libcurl4-openssl-dev, Windows: vcpkg install curl).")
else()
    message(STATUS "libcurl not found: MoonCloud reporting disabled (install libcurl to enable)")
endif()

# The Raspberry Pi 5 PIO output: MoonLight's own engine (src/platform/rpi) behind the PIO seam (platform_host_pio.cpp).
#
# The engine needs GCC or Clang: it uses [[gnu::always_inline]] and POSIX threads and signals. Windows builds the seam alone, which keeps the
# recorder and the refusal ("needs a Raspberry Pi 5 build (Linux aarch64)") and nothing else, so a Windows build offers the PIO card to the tests
# and never to a panel. MM_HUB75_PIO_HAS_ENGINE says which: it is PUBLIC so the tests read it.
if(NOT MSVC)
    target_sources(mm_platform PRIVATE
        src/platform/rpi/hub75_pio_engine.cpp
        src/platform/rpi/hub75_pio_repack.cpp
        src/platform/rpi/hub75_pio_backend.cpp
        src/platform/rpi/hub75_pio_backend_rp1.cpp
        src/platform/rpi/hub75_pio_backend_stub.cpp)
    target_compile_definitions(mm_platform PUBLIC MM_HUB75_PIO_HAS_ENGINE)
    # The rp1 backend speaks /dev/pio0's ioctls itself, so it needs no library: its logic builds on every host (the tests run it against a fake kernel),
    # the real device wherever the platform has the Linux headers, and createPioBackend picks it on Linux aarch64, the one place the RP1 PIO exists.
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_sources(mm_platform PRIVATE src/platform/rpi/hub75_pio_rp1_device.cpp)
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
            target_compile_definitions(mm_platform PUBLIC MM_HUB75_PIO_HAVE_RP1)
        endif()
    endif()
    set(MM_HUB75_PIO_ENGINE ON)   # test/ reads this, as it reads MM_CORE_HEADER_CHECK
endif()

# The Raspberry Pi 3/4 GPIO output: MoonLight's own engine (src/platform/rpi) behind the GPIO seam (platform_host_gpio.cpp), built where the PIO engine is for the same reasons.
#
# Windows builds the seam alone, which keeps the recorder and the refusal ("this build has no GPIO engine"). MM_HUB75_GPIO_HAS_ENGINE says which: it is PUBLIC so the tests read it.
# The hardware backend maps /dev/mem and the PWM registers itself, so it needs no library: it builds on Linux aarch64, the one place a Pi 3 or 4 runs 64-bit code
# (a 32-bit off_t cannot hold the Pi 4's 0xFE000000 peripheral base), and createGpioBackend picks it there; every other build runs the stub in the tests and refuses a real open.
if(NOT MSVC)
    target_sources(mm_platform PRIVATE
        src/platform/rpi/hub75_gpio_engine.cpp
        src/platform/rpi/hub75_gpio_repack.cpp
        src/platform/rpi/hub75_gpio_pwm.cpp
        src/platform/rpi/hub75_gpio_backend.cpp
        src/platform/rpi/hub75_gpio_backend_stub.cpp)
    target_compile_definitions(mm_platform PUBLIC MM_HUB75_GPIO_HAS_ENGINE)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
        target_sources(mm_platform PRIVATE src/platform/rpi/hub75_gpio_backend_hw.cpp)
        target_compile_definitions(mm_platform PUBLIC MM_HUB75_GPIO_HAVE_HW)
    endif()
    set(MM_HUB75_GPIO_ENGINE ON)   # test/ reads this, as it reads MM_HUB75_PIO_ENGINE
endif()

target_link_libraries(mm_platform PUBLIC mm_core)
set_target_properties(mm_core     PROPERTIES LINK_INTERFACE_MULTIPLICITY 3)
set_target_properties(mm_platform PROPERTIES LINK_INTERFACE_MULTIPLICITY 3)
# GNU ld reads an archive once, so the core and platform cycle repeats on the link line; Apple's linker resolves the cycle itself and warns on the repeat, which its own switch silences.
if(APPLE)
    include(CheckLinkerFlag)
    check_linker_flag(CXX "LINKER:-no_warn_duplicate_libraries" MM_HAS_NO_WARN_DUPLICATE_LIBRARIES)
    if(MM_HAS_NO_WARN_DUPLICATE_LIBRARIES)
        add_link_options(LINKER:-no_warn_duplicate_libraries)
    endif()
endif()

# Generate build_id.h from library.json + git: the build id and the default version, for build_info.cpp alone.
# ALWAYS out-of-date on purpose — see the same rule in esp32/main/CMakeLists.txt for why: MM_BUILD_ID
# must track the git hash on every build, and pinning this to library.json's mtime is what made the
# reported build stamp go stale, which reads as a failed flash and sends debugging at the wrong binary. The generator
# rewrites the header only when its content changes, so an unchanged tree recompiles build_info.cpp alone, the one unit
# holding the clock, and relinks.
add_custom_target(build_info_gen ALL
    COMMAND ${UV_EXECUTABLE} run python ${CMAKE_SOURCE_DIR}/moondeck/build/generate_build_info.py
    BYPRODUCTS ${CMAKE_SOURCE_DIR}/src/core/util/build_id.h ${CMAKE_SOURCE_DIR}/src/core/util/build_date.stamp
    COMMENT "Generating build_id.h (git build id)"
    VERBATIM
)
# The one unit holding the clock recompiles on every build, the generator touching its stamp.
set_source_files_properties(${CMAKE_SOURCE_DIR}/src/core/util/build_info.cpp PROPERTIES
    OBJECT_DEPENDS ${CMAKE_SOURCE_DIR}/src/core/util/build_date.stamp)

# Embed UI files as C arrays. Pass UV_EXECUTABLE through as a single value
# (no semicolons on the command line — those would either get split by `make`
# on POSIX hosts or land as literals in the value on MSBuild) and let
# embed_ui.cmake assemble the `<uv> run python` list internally.
# Every UI file, by glob, so a file added to src/ui re-embeds without a second edit here: the hand-kept list had already missed migrate.js, semver.js and preview-adapt.js.
file(GLOB UI_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/ui/*.js ${CMAKE_SOURCE_DIR}/src/ui/*.html
     ${CMAKE_SOURCE_DIR}/src/ui/*.css ${CMAKE_SOURCE_DIR}/src/ui/*.png ${CMAKE_SOURCE_DIR}/src/ui/vendor/*.js)
add_custom_command(
    OUTPUT ${CMAKE_SOURCE_DIR}/src/ui/ui_embedded.h
    COMMAND ${CMAKE_COMMAND} -DUI_DIR=${CMAKE_SOURCE_DIR}/src/ui -DOUT=${CMAKE_SOURCE_DIR}/src/ui/ui_embedded.h -DUV_EXECUTABLE=${UV_EXECUTABLE} -P ${CMAKE_SOURCE_DIR}/src/ui/embed_ui.cmake
    DEPENDS ${UI_SOURCES} ${CMAKE_SOURCE_DIR}/src/ui/embed_ui.cmake ${CMAKE_SOURCE_DIR}/moondeck/build/bundle_ui.py
    COMMENT "Embedding UI files"
)
add_custom_target(ui_embed DEPENDS ${CMAKE_SOURCE_DIR}/src/ui/ui_embedded.h)

# The MoonLive script catalog: names of every factory script, so the picker can offer the whole
# library while the device holds only what someone actually picked. Globbed, so the DEPENDS is the
# directory contents rather than a file list that would drift; CONFIGURE_DEPENDS re-globs when a
# script is added or removed.
file(GLOB_RECURSE MOONLIVE_SCRIPTS CONFIGURE_DEPENDS
     ${CMAKE_SOURCE_DIR}/moonlive/*.mle ${CMAKE_SOURCE_DIR}/moonlive/*.mll ${CMAKE_SOURCE_DIR}/moonlive/*.mlm
     ${CMAKE_SOURCE_DIR}/moonlive/*.mls ${CMAKE_SOURCE_DIR}/moonlive/*.mlp)
# The file LIST itself is a dependency, not just each file's timestamp: DEPENDS notices an edited
# script but not a DELETED one, so removing a script left it in the catalog and the device went on
# offering a name that no longer exists upstream. The stamp is written at configure time from the
# glob, so a removal changes it and the command re-runs.
string(REPLACE ";" "\n" MOONLIVE_SCRIPT_LIST "${MOONLIVE_SCRIPTS}")
set(MOONLIVE_STAMP ${CMAKE_BINARY_DIR}/moonlive_scripts.stamp)
file(CONFIGURE OUTPUT ${MOONLIVE_STAMP} CONTENT "${MOONLIVE_SCRIPT_LIST}\n")
# The rule's OUTPUT is a stamp in the build tree, not the header: a clean deletes every OUTPUT, and the header is a tracked source.
# Deleted and rewritten, it takes a new timestamp with the same bytes, and check_esp32_built then calls every ESP32 build stale.
# The generator writes the header only when its content changes, so an unchanged catalog keeps its timestamp.
set(MOONLIVE_CATALOG_STAMP ${CMAKE_BINARY_DIR}/moonlive_catalog.stamp)
add_custom_command(
    OUTPUT ${MOONLIVE_CATALOG_STAMP}
    COMMAND ${CMAKE_COMMAND} -DSCRIPT_DIR=${CMAKE_SOURCE_DIR}/moonlive -DOUT=${CMAKE_SOURCE_DIR}/src/core/moonlive/script_catalog.h -DUV_EXECUTABLE=${UV_EXECUTABLE} -P ${CMAKE_SOURCE_DIR}/src/core/moonlive/catalog_scripts.cmake
    COMMAND ${CMAKE_COMMAND} -E touch ${MOONLIVE_CATALOG_STAMP}
    DEPENDS ${MOONLIVE_SCRIPTS} ${MOONLIVE_STAMP} ${CMAKE_SOURCE_DIR}/src/core/moonlive/catalog_scripts.cmake ${CMAKE_SOURCE_DIR}/src/core/moonlive/catalog_scripts.py
    COMMENT "Generating MoonLive script catalog"
)
add_custom_target(moonlive_catalog DEPENDS ${MOONLIVE_CATALOG_STAMP})

# mm_core's HttpServerModule.cpp consumes ui_embedded.h and build_info.cpp
# consumes build_id.h, so both generated files must exist before any mm_core
# compile unit starts. CI's parallel clean build exposes
# the race (test/ compiles SystemModule.h while build_info_gen is still
# running); wiring the dep here makes the ordering explicit on every consumer.
add_dependencies(mm_core ui_embed build_info_gen moonlive_catalog)
# That ordering does not recompile an object when the embed changes, so HttpServerModule.o depends on the embed itself.
set_source_files_properties(${CMAKE_SOURCE_DIR}/src/core/system/HttpServerModule.cpp PROPERTIES OBJECT_DEPENDS ${CMAKE_SOURCE_DIR}/src/ui/ui_embedded.h)

# Windows: give the exe its own icon, so it is recognizable in Explorer, the taskbar and the Start
# menu whether it was installed or just unzipped. Generated from the same mooninstaller/favicon.png
# the macOS .icns comes from, so the mark has one source rather than a checked-in binary per
# platform. Nothing here runs on macOS or Linux, which carry their icon in the .app and the .deb.
set(MM_WIN_RESOURCES "")
if(WIN32)
    set(MM_ICON "${CMAKE_BINARY_DIR}/MoonLight.ico")
    set(MM_RC   "${CMAKE_BINARY_DIR}/MoonLight.rc")
    add_custom_command(
        OUTPUT "${MM_ICON}"
        # `uv run <script>` rather than the usual `uv run python <script>`: make_ico.py declares
        # Pillow inline (PEP 723), and only the script form makes uv honor that declaration.
        COMMAND ${UV_EXECUTABLE} run "${CMAKE_SOURCE_DIR}/moondeck/ci/make_ico.py"
                "${CMAKE_SOURCE_DIR}/mooninstaller/favicon.png" "${MM_ICON}"
        DEPENDS "${CMAKE_SOURCE_DIR}/mooninstaller/favicon.png"
                "${CMAKE_SOURCE_DIR}/moondeck/ci/make_ico.py"
        COMMENT "Generating MoonLight.ico from favicon.png"
        VERBATIM)
    # Forward slashes: rc.exe accepts them, and a backslash here would be an escape.
    file(WRITE "${MM_RC}"
         "// Generated by CMake from mooninstaller/favicon.png. Do not edit.\n"
         "IDI_ICON1 ICON \"${MM_ICON}\"\n")
    # The .ico rides along as a source so the custom command runs, but it is data, not something to
    # compile; the .rc recompiles whenever the icon is regenerated.
    set_source_files_properties("${MM_ICON}" PROPERTIES HEADER_FILE_ONLY TRUE)
    set_source_files_properties("${MM_RC}" PROPERTIES OBJECT_DEPENDS "${MM_ICON}")
    set(MM_WIN_RESOURCES "${MM_RC}" "${MM_ICON}")
endif()

# The shared type registry, one list for the app, the unit tests and the scenario runner (src/module_types.cpp carries the reason). It includes every module, the heaviest file of the build, so it compiles once as an object library the three link, where each compiled its own copy.
add_library(mm_module_types OBJECT src/module_types.cpp)
target_include_directories(mm_module_types PRIVATE src/)
target_link_libraries(mm_module_types PRIVATE mm_core mm_platform)
add_dependencies(mm_module_types ui_embed build_info_gen moonlive_catalog)

# The light domain's .cpp files (src/light/sources.cmake), compiled once for the app, the unit tests and the scenario runner.
include(src/light/sources.cmake)
add_library(mm_light OBJECT ${MM_LIGHT_SOURCES})
target_include_directories(mm_light PRIVATE src/)
target_link_libraries(mm_light PRIVATE mm_core mm_platform)
add_dependencies(mm_light ui_embed build_info_gen moonlive_catalog)

# Application
add_executable(MoonLight src/main.cpp src/platform/host/main_host.cpp ${MM_WIN_RESOURCES})
target_include_directories(MoonLight PRIVATE src/)
target_link_libraries(MoonLight PRIVATE mm_module_types mm_light mm_core mm_platform)
add_dependencies(MoonLight ui_embed build_info_gen moonlive_catalog)
# macOS 27 answers the address table's sysctl with nothing unless the binary is signed with an identifier: the linker's own signature names it "MoonLight", so the build signs it as the release bundle is named (package_host.py).
if(APPLE)
    add_custom_command(TARGET MoonLight POST_BUILD
        COMMAND codesign --force --sign - --identifier org.moonmodules.moonlight $<TARGET_FILE:MoonLight>
        COMMENT "Signing MoonLight as org.moonmodules.moonlight" VERBATIM)
endif()

# The Android app's library: the same program as MoonLight, entered through main_android.cpp's JNI calls rather than main(), written where the app's Gradle build packs it (android/app/build.gradle.kts).
if(ANDROID)
    add_library(moonlight SHARED src/main.cpp src/platform/host/main_android.cpp)
    target_include_directories(moonlight PRIVATE src/)
    target_link_libraries(moonlight PRIVATE mm_module_types mm_light mm_core mm_platform log)
    add_dependencies(moonlight ui_embed build_info_gen moonlive_catalog)
    set_target_properties(moonlight PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/jniLibs/${ANDROID_ABI}")
endif()

# Tests
enable_testing()
add_subdirectory(test)
