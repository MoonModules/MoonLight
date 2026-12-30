# Unit tests, split between core/ and light/ to mirror src/.
# A test stays in the subfolder whose domain its primary @module belongs to;
# cross-domain references travel through the @also list, not the directory.
# The registry the device builds (mm_module_types), which the module contract test walks type by type, is linked below.
add_executable(mm_tests
    # core/
    unit/core/unit_PartitionTables.cpp
    unit/core/unit_PsramRule.cpp
    unit/core/unit_SpscRing.cpp
    unit/core/unit_AnalogService.cpp
    unit/core/unit_AudioCapture.cpp
    unit/core/unit_Buffer.cpp
    unit/core/unit_ScratchBuffer.cpp
    unit/core/unit_Oscillators.cpp
    unit/core/unit_ActiveInstance.cpp
    unit/test_main.cpp
    unit/core/unit_Color.cpp
    unit/core/unit_math8.cpp
    unit/core/unit_math16.cpp
    unit/core/unit_AreaSample.cpp
    unit/core/unit_usbvideo_frames.cpp
    unit/core/unit_edid.cpp
    unit/core/unit_coprocessor_status.cpp
    unit/core/unit_host_address.cpp
    unit/core/unit_stop_signal.cpp
    unit/core/unit_noise.cpp
    unit/core/unit_fields.cpp
    unit/core/unit_crc.cpp
    unit/core/unit_AudioService_codec.cpp
    unit/core/unit_FractionalOctaveBank.cpp
    unit/core/unit_AudioOnsets.cpp
    unit/core/unit_BeatClock.cpp
    unit/core/unit_WorkerPool.cpp
    unit/core/unit_AudioDynamics.cpp
    unit/core/unit_AudioHarmony.cpp
    unit/core/unit_GifDecoder.cpp
    unit/core/unit_VideoDemux.cpp
    unit/core/unit_PictureService.cpp
    unit/core/unit_PictureService_gif.cpp
    unit/core/unit_PictureService_video.cpp
    unit/core/unit_I2cBusModule.cpp
    unit/core/unit_SdCardService.cpp
    unit/core/unit_AudioService_sync.cpp
    unit/core/unit_MoonModulesAudioSyncPacket.cpp
    unit/core/unit_HarmonicSieve.cpp
    unit/core/unit_AudioChords.cpp
    unit/core/unit_WledAudioSyncPacket.cpp
    unit/core/unit_ThreadSlot.cpp
    unit/core/unit_ButtonService.cpp
    unit/core/unit_Demand.cpp
    unit/core/unit_GamepadService.cpp
    unit/core/unit_MoonLiveService.cpp
    unit/core/unit_MoonLiveService_json.cpp
    unit/core/unit_InfraredService.cpp
    unit/core/unit_TcpConnect.cpp
    unit/core/unit_MqttPacket.cpp
    unit/core/unit_MqttModule.cpp
    unit/core/unit_MpegTs.cpp
    unit/core/unit_FileManagerModule.cpp
    unit/core/unit_Control_apply_absent_key.cpp
    unit/core/unit_Control_capacity.cpp
    unit/core/unit_Control_int32.cpp
    unit/core/unit_Control_unit.cpp
    unit/core/unit_Control_filepath.cpp
    unit/core/unit_Control_list.cpp
    unit/core/unit_DeviceIdentify.cpp
    unit/core/unit_DevicesModule_ageout.cpp
    unit/core/unit_DevicesModule_discovery.cpp
    unit/core/unit_DevicesModule_flows.cpp
    unit/core/unit_ClockSync.cpp
    unit/core/unit_FleetClock.cpp
    unit/core/unit_DeviceGroup.cpp
    unit/core/unit_DevicesModule_growth.cpp
    unit/core/unit_DevicesModule_hue.cpp
    unit/core/unit_TaskTable.cpp
    unit/core/unit_PinsModule.cpp
    unit/core/unit_WledPacket.cpp
    unit/core/unit_FilesystemModule_persistence.cpp
    unit/core/unit_FilesystemModule_restore.cpp
    unit/core/unit_ControlModule.cpp
    unit/core/unit_ControlModule_rename.cpp
    unit/core/unit_PlaylistModule.cpp
    unit/core/unit_PlaylistModule_transitions.cpp
    unit/core/unit_PlaylistModule_tags.cpp
    unit/core/unit_PresetPrefetch.cpp
    unit/core/unit_FilesystemModule_subtree.cpp
    unit/core/unit_FirmwareUpdateModule.cpp
    unit/core/unit_FirmwareImage.cpp
    unit/core/unit_TeensyImage.cpp
    unit/core/unit_H264Bitstream.cpp
    unit/core/unit_AllocTracking.cpp
    unit/core/unit_HttpServerModule_apply.cpp
    unit/core/unit_HttpServerModule_walk.cpp
    unit/core/unit_HttpServerWled.cpp
    unit/core/unit_HttpServerModule_connections.cpp
    unit/core/unit_HttpServerModule_head.cpp
    unit/core/unit_HttpServerModule_sdcard.cpp
    unit/core/unit_HttpServerModule_subscribe.cpp
    unit/core/unit_HttpServerModule_upload.cpp
    unit/core/unit_HttpServerModule_routes.cpp
    unit/core/unit_HttpServerModule_wled.cpp
    unit/core/unit_StateDocument.cpp
    unit/core/unit_ImprovFrame.cpp
    unit/core/unit_ImprovOpReassembler.cpp
    unit/core/unit_JsonUtil_members.cpp
    unit/core/unit_JsonUtil_parse.cpp
    unit/core/unit_JsonUtil_parseint.cpp
    unit/core/unit_JsonUtil_pointer.cpp
    unit/core/unit_JsonFetch.cpp
    unit/core/unit_JsonSink_detach.cpp
    unit/core/unit_JsonSink_number.cpp
    unit/core/unit_JsonSink_overflow.cpp
    unit/core/unit_MappingLUT.cpp
    unit/core/unit_ModuleFactory.cpp
    unit/core/unit_moonlive_fill.cpp
    unit/core/unit_moonlive_compiler.cpp
    unit/core/unit_moonlive_ir.cpp
    unit/core/unit_moonlive_spill.cpp
    unit/core/unit_moonlive_codegen_xtensa.cpp
    unit/core/unit_moonlive_codegen_riscv.cpp
    unit/core/unit_moonlive_codegen_thumb2.cpp
    unit/core/unit_moonlive_codegen_x86_64.cpp
    unit/core/unit_moonlive_codegen_arm64.cpp
    unit/core/unit_MoonModule.cpp
    unit/core/unit_MoonModule_control_change_gate.cpp
    unit/core/unit_MoonModule_lifecycle.cpp
    unit/core/unit_MoonModule_movechild.cpp
    unit/core/unit_MoonModule_replacechild.cpp
    unit/core/unit_MoonBaseContract.cpp
    unit/core/unit_WifiFailure.cpp
    unit/core/unit_HttpServerModule_password.cpp
    unit/core/unit_WledNetworks.cpp
    unit/core/unit_Mdns.cpp
    unit/core/unit_EsphomeOta.cpp
    unit/core/unit_NetworkModule_legacy.cpp
    unit/core/unit_IpSettings.cpp
    unit/core/unit_NetworkModule.cpp
    unit/core/unit_NetworkModule_ethernet.cpp
    unit/core/unit_NetworkModule_mdns.cpp
    unit/core/unit_WiFiModule.cpp
    unit/core/unit_AccessPointModule.cpp
    unit/core/unit_Sort.cpp
    unit/core/unit_sanitizeHostname.cpp
    unit/core/unit_platform_clock.cpp
    unit/core/unit_platform_fs.cpp
    unit/core/unit_platform_heap.cpp
    unit/core/unit_platform_hdmi.cpp
    unit/core/unit_platform_worker.cpp
    unit/core/unit_platform_httpfetch.cpp
    unit/core/unit_platform_update.cpp
    unit/core/unit_platform_hub75pio_options.cpp
    unit/core/unit_platform_hub75gpio_options.cpp
    unit/core/unit_platform_machine.cpp
    unit/core/unit_ReceiverList.cpp
    unit/core/unit_Addressing.cpp
    unit/core/unit_NameResolver.cpp
    unit/core/unit_GroupReceivers.cpp
    unit/core/unit_SharedControls.cpp
    unit/core/unit_OscService.cpp
    unit/core/unit_Scheduler_prepareScope.cpp
    unit/core/unit_Scheduler_unique_names.cpp
    unit/core/unit_Scheduler_capacity.cpp
    unit/core/unit_Scheduler_timing.cpp
    unit/core/unit_MoonStatsModule.cpp
    unit/core/unit_MoonTalkModule.cpp
    unit/core/unit_InstallationId.cpp
    unit/core/unit_MoonCloudModule.cpp
    unit/core/unit_sha1.cpp
    unit/core/unit_sha256.cpp
    unit/core/unit_ProgramImage.cpp
    unit/core/unit_MoonStatsReport.cpp
    unit/core/unit_SystemModule.cpp
    unit/core/unit_Services.cpp
    unit/core/unit_ModuleContract.cpp

    # light/
    unit/light/unit_AudioService.cpp
    unit/light/unit_AudioLevel.cpp
    unit/light/unit_AudioBands.cpp
    unit/light/unit_NetworkSendDriver_no_alloc_in_loop.cpp
    unit/light/unit_NetworkSendDriver_packet.cpp
    unit/light/unit_NdiDriver.cpp
    unit/light/unit_HdmiDriver.cpp
    unit/light/unit_DsiDriver.cpp
    unit/light/unit_LayoutPicture.cpp
    unit/light/unit_HlsDriver.cpp
    unit/light/unit_RtspDriver.cpp
    unit/light/unit_RtpH264.cpp
    unit/light/unit_RtspSession.cpp
    unit/light/unit_PanelCardDriver.cpp
    unit/light/unit_PanelCardDriver_packet.cpp
    unit/light/unit_BlendMap.cpp
    unit/light/unit_BeatRipples.cpp
    unit/light/unit_BeatSweep.cpp
    unit/light/unit_DrumKit.cpp
    unit/light/unit_KeyboardEffect.cpp
    unit/light/unit_StringsEffect.cpp
    unit/light/unit_PlayerHands.cpp
    unit/light/unit_ColorTrailsEffect.cpp
    unit/light/unit_SheetMusicEffect.cpp
    unit/light/unit_SoapEffect.cpp
    unit/light/unit_TrailsEffect.cpp
    unit/light/unit_Fluid.cpp
    unit/light/unit_draw.cpp
    unit/light/unit_GameOfLifeEffect.cpp
    unit/light/unit_BreakoutEffect.cpp
    unit/light/unit_PongEffect.cpp
    unit/light/unit_SpriteCast.cpp
    unit/light/unit_MoonLive_api.cpp
    unit/light/unit_MoonInvadersEffect.cpp
    unit/light/unit_BlockModifier.cpp
    unit/light/unit_BlurzEffect.cpp
    unit/light/unit_BouncingBallsEffect.cpp
    unit/light/unit_CircleModifier.cpp
    unit/light/unit_FixedRectangleEffect.cpp
    unit/light/unit_FreqMatrixEffect.cpp
    unit/light/unit_FreqSawsEffect.cpp
    unit/light/unit_FseqFile.cpp
    unit/light/unit_FseqPlayerEffect.cpp
    unit/light/unit_GEQ3DEffect.cpp
    unit/light/unit_GEQEffect.cpp
    unit/light/unit_AudioSpectrumEffect.cpp
    unit/light/unit_WaterfallEffect.cpp
    unit/light/unit_GridBlacksLayout.cpp
    unit/light/unit_LayoutComposition.cpp
    unit/light/unit_GradientEffect.cpp
    unit/light/unit_LissajousEffect.cpp
    unit/light/unit_MirrorModifier.cpp
    unit/light/unit_NoiseMeterEffect.cpp
    unit/light/unit_PaintBrushEffect.cpp
    unit/light/unit_PlanesEffect.cpp
    unit/light/unit_RainEffect.cpp
    unit/light/unit_PictureEffect.cpp
    unit/light/unit_PraxisEffect.cpp
    unit/light/unit_RippleXZModifier.cpp
    unit/light/unit_RubiksCubeEffect.cpp
    unit/light/unit_SolidEffect.cpp
    unit/light/unit_SphereMoveEffect.cpp
    unit/light/unit_StarFieldEffect.cpp
    unit/light/unit_TetrixEffect.cpp
    unit/light/unit_TwinkleEffect.cpp
    unit/light/unit_TransposeModifier.cpp
    unit/light/unit_DemoReelEffect.cpp
    unit/light/unit_TextEffect.cpp
    unit/light/unit_Coord3D.cpp
    unit/light/unit_effects_render.cpp
    unit/light/unit_Effects_gridsweep.cpp
    unit/light/unit_Effects_buffersweep.cpp
    unit/light/unit_Effects_tubesweep.cpp
    unit/core/unit_OscPacket.cpp
    unit/core/unit_UsbMidi.cpp
    unit/core/unit_RtpMidi.cpp
    unit/light/unit_Effects_golden.cpp
    unit/light/unit_SpritePopulation.cpp
    unit/light/unit_Canvas.cpp
    unit/light/unit_Splat.cpp
    unit/light/unit_Sdf.cpp
    unit/light/unit_Bar.cpp
    unit/light/unit_Scroll.cpp
    unit/light/unit_Circle.cpp
    unit/light/unit_Particles.cpp
    unit/light/unit_Shader.cpp
    unit/light/unit_GroupCanvas.cpp
    unit/light/unit_PolarLut.cpp
    unit/light/unit_PolarLut_equivalence.cpp
    unit/light/unit_AuroraEffect.cpp
    unit/light/unit_NoiseEffect.cpp
    unit/light/unit_Effects_framerate.cpp
    unit/light/unit_SineEffect.cpp
    unit/light/unit_DistortionWavesEffect.cpp
    unit/light/unit_Correction.cpp
    unit/light/unit_Correction_whites.cpp
    unit/light/unit_MovingHeadEffect.cpp
    unit/light/unit_FixedPointEffect.cpp
    unit/light/unit_Drivers_container.cpp
    unit/light/unit_Effects_crossfade.cpp
    unit/light/unit_transition.cpp
    unit/light/unit_MoonShineModule.cpp
    unit/light/unit_Drivers_livePalettes.cpp
    unit/light/unit_Drivers_rendersplit.cpp
    unit/light/unit_FixtureProfilesModule.cpp
    unit/light/unit_DriverBase_current.cpp
    unit/light/unit_DriverBase_fixture_persistence.cpp
    unit/light/unit_DriverBase_pixel.cpp
    unit/light/unit_DriverBase_window.cpp
    unit/light/unit_HueDriver.cpp
    unit/light/unit_Palette.cpp
    unit/light/unit_WaveEffect.cpp
    unit/light/unit_FireEffect.cpp
    unit/light/unit_CubeLayout.cpp
    unit/light/unit_GridLayout.cpp
    unit/light/unit_Rings241Layout.cpp
    unit/light/unit_SingleColumnLayout.cpp
    unit/light/unit_SphereLayout.cpp
    unit/light/unit_WheelLayout.cpp
    unit/light/unit_Layer_extrude.cpp
    unit/light/unit_Layer_persistence.cpp
    unit/light/unit_Layer_sparse_mapping.cpp
    unit/light/unit_Layer_modifier_chain.cpp
    unit/light/unit_Layer_live_modifier.cpp
    unit/light/unit_Layer_phase_animation.cpp
    unit/light/unit_Layer_zero_grid.cpp
    unit/light/unit_Effects_container.cpp
    unit/light/unit_MoonLivePalette.cpp
    unit/light/unit_MoonLiveModifier.cpp
    unit/light/unit_MoonLiveDrawing.cpp
    unit/light/unit_MoonLiveParticles.cpp
    unit/light/unit_MoonLiveSinks.cpp
    unit/light/unit_MoonLiveLayout.cpp
    unit/light/unit_MoonLiveLayoutGaps.cpp
    unit/light/unit_MoonLiveScripts.cpp
    unit/light/unit_MoonLiveScripts_ir_golden.cpp
    unit/light/unit_MoonLiveStructs.cpp
    unit/light/unit_MoonLiveScriptResolve.cpp
    unit/light/unit_MoonLiveMotion.cpp
    unit/light/unit_Layouts_container.cpp
    unit/light/unit_Layouts_mutation.cpp
    unit/light/unit_Layouts_toggle_cycle.cpp
    unit/light/unit_MetaballsEffect.cpp
    unit/light/unit_MultiplyModifier.cpp
    unit/light/unit_CheckerboardModifier.cpp
    unit/light/unit_RandomMapModifier.cpp
    unit/light/unit_ProjectionModifier.cpp
    unit/light/unit_RotateModifier.cpp
    unit/light/unit_RegionModifier.cpp
    unit/light/unit_RegionModifier_prepareScope.cpp
    unit/light/unit_PinwheelModifier.cpp
    unit/light/unit_ParticlesEffect.cpp
    unit/light/unit_FlockEffect.cpp
    unit/light/unit_MoonFlockEffect.cpp
    unit/light/unit_ModMatrix.cpp
    unit/light/unit_SwirlEngine.cpp
    unit/light/unit_SwirlEffect.cpp
    unit/light/unit_PlasmaEffect.cpp
    unit/light/unit_PreviewDriver.cpp
    unit/light/unit_PreviewDriver_lists.cpp
    unit/light/unit_RainbowEffect.cpp
    unit/light/unit_NetworkReceiveEffect.cpp
    unit/light/unit_NetworkReceiveEffect_protocols.cpp
    unit/light/unit_I80Peripheral.cpp
    unit/light/unit_MoonI80Peripheral.cpp
    unit/light/unit_Hub75Driver_frame.cpp
    unit/light/unit_Hub75Driver_output.cpp
    unit/light/unit_Hub75Driver_blanking.cpp
    unit/light/unit_Hub75Driver_pins.cpp
    unit/light/unit_Hub75Encode.cpp
    unit/light/unit_Hub75Driver_drive.cpp
    unit/light/unit_Hub75Canvas.cpp
    unit/light/unit_Hub75PiOutput.cpp
    unit/light/unit_Hub75PioOutput.cpp
    unit/light/unit_Hub75GpioOutput.cpp
    unit/light/unit_Hub75Driver_pi.cpp
    unit/light/unit_ParallelSlots.cpp
    unit/light/unit_ParlioPeripheral.cpp
    unit/light/unit_GpioDmaPeripheral.cpp
    unit/light/unit_ParallelLedDriver_doublebuffer.cpp
    unit/light/unit_ParallelLedDriver_pinexpander.cpp
    unit/light/unit_ParallelLedDriver_ring.cpp
    unit/light/unit_ParallelLedDriver_swap.cpp
    unit/light/unit_SpiPeripheral.cpp
    unit/light/unit_RmtLedEncoder.cpp
    unit/light/unit_RmtLedDriver_lifecycle.cpp
    unit/light/unit_RmtLedDriver_pins.cpp
    unit/light/unit_RmtLedDriver_siblings.cpp
    unit/light/unit_Hub75Driver_siblings.cpp
    unit/light/unit_Drivers_combinations.cpp
    unit/light/unit_PwmLightDriver.cpp
)

# The grid-size sweep drives every effect, including ones added after this file was
# written, so its effect list is DERIVED from src/light/effects/ rather than typed here
# (a hand-kept list would silently miss the next effect: the exact gap the sweep closes).
# Always out-of-date on purpose, same rule as build_id.h: adding an effect file must
# regenerate. The generator rewrites only on change, so an unchanged effect set is a no-op.
add_custom_target(effect_sweep_gen ALL
    COMMAND ${UV_EXECUTABLE} run python ${CMAKE_SOURCE_DIR}/moondeck/build/generate_effect_sweep.py ${CMAKE_CURRENT_BINARY_DIR}/generated/effect_sweep.h
    BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/generated/effect_sweep.h
    COMMENT "Generating effect_sweep.h (every effect, for the grid-size sweep)"
    VERBATIM
)

# The PIO engine's tests drive the engine and its stub backend, which Windows does not build (the root CMakeLists.txt, MM_HUB75_PIO_ENGINE).
if(MM_HUB75_PIO_ENGINE)
    target_sources(mm_tests PRIVATE
        unit/core/unit_platform_hub75pio.cpp
        unit/core/unit_platform_hub75pio_engine.cpp
        unit/core/unit_platform_hub75pio_buffer.cpp
        unit/core/unit_platform_hub75pio_stub.cpp
        unit/core/unit_platform_hub75pio_rp1.cpp)
endif()
# The GPIO engine's tests drive the engine and its stub backend, which Windows does not build (the root CMakeLists.txt, MM_HUB75_GPIO_ENGINE).
if(MM_HUB75_GPIO_ENGINE)
    target_sources(mm_tests PRIVATE
        unit/core/unit_platform_hub75gpio.cpp
        unit/core/unit_platform_hub75gpio_engine.cpp
        unit/core/unit_platform_hub75gpio_dump.cpp)
endif()
target_include_directories(mm_tests PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(mm_tests PRIVATE mm_module_types mm_light mm_core mm_platform)

# A precompiled header: doctest and the standard headers most tests include, parsed once for the target rather than by every test object. doctest.h alone measured 249 s of a cold build's 815 s of compiler time. The project's own headers stay out of it, so a core edit leaves it as it is.
target_precompile_headers(mm_tests PRIVATE
    <cstdint> <cstdio> <cstring> <string> <vector> <algorithm> <memory> <filesystem> <thread>
    "${CMAKE_CURRENT_SOURCE_DIR}/doctest.h")
set_source_files_properties(unit/test_main.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)   # it defines DOCTEST_CONFIG_IMPLEMENT before its include, which a header forced in first would precede
# ccache caches a compile that uses a precompiled header only with these sloppiness settings, and Clang only without the header's timestamp (ccache manual, Precompiled headers); scoped to this target.
if(CCACHE_PROGRAM)
    get_target_property(_mm_launcher mm_tests CXX_COMPILER_LAUNCHER)
    list(FIND _mm_launcher "${CCACHE_PROGRAM}" _mm_ccache_at)
    if(_mm_ccache_at GREATER -1)
        list(INSERT _mm_launcher ${_mm_ccache_at} "${CMAKE_COMMAND}" -E env "CCACHE_SLOPPINESS=pch_defines,time_macros,include_file_mtime,include_file_ctime")
        set_target_properties(mm_tests PROPERTIES CXX_COMPILER_LAUNCHER "${_mm_launcher}")
    endif()
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND NOT MSVC)
        target_compile_options(mm_tests PRIVATE "SHELL:-Xclang -fno-pch-timestamp")
    endif()
endif()

# doctest::Approx takes a double, so every CHECK against a float literal promotes: inside
# doctest.h itself, which is vendored. -Wdouble-promotion stays -Werror for the firmware
# (the Xtensa has no FPU, so a stray promotion is a silent softfloat call in the render
# path); it just cannot also police a third-party header. Test-target only, and only the
# error, not the warning. Surfaced by the RTSan lane: clang diagnoses this where GCC does not.
if(NOT MSVC)
    target_compile_options(mm_tests PRIVATE -Wno-error=double-promotion)
endif()
# doctest.h forward-declares `std::tuple`, which the VS 2026 MSVC STL flags as specializing a standard template (C5285): vendored test code, so test target only.
if(MSVC)
    target_compile_options(mm_tests PRIVATE /wd5285)
endif()
# doctest.h includes <ciso646> on Clang to detect libc++ (doctest issues 126 and 356), and a Clang that deprecates the header turns its #warning into a failed build under -Werror. Vendored test code, so test target only.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(mm_tests PRIVATE "-Wno-error=#warnings")   # quoted: a bare # starts a CMake comment
endif()
add_dependencies(mm_tests effect_sweep_gen)
# Every core header compiled on its own, without light (CMakeLists.txt, mm_core): a test build fails on a crossing.
if(MM_CORE_HEADER_CHECK)
    add_dependencies(mm_tests mm_core_verify_interface_header_sets)
endif()

add_test(NAME unit_tests COMMAND mm_tests)

# Pin the host filesystem root into the build tree. ctest runs from the build directory, which
# is not a repo checkout, so the default would resolve to the OS per-user data directory and any
# test touching the default root would write into the developer's real settings.
set_tests_properties(unit_tests PROPERTIES
    ENVIRONMENT "MM_DATA_DIR=${CMAKE_CURRENT_BINARY_DIR}/fs-root")

# Scenario runner (replays scenario JSON files in-process)
# The same shared type registry the app links (mm_module_types), so a scenario can name any module the firmware has: src/module_types.cpp carries the reason.
add_executable(mm_scenarios scenario_runner.cpp)
target_include_directories(mm_scenarios PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})   # src/, and test/ for the helpers named from it
target_link_libraries(mm_scenarios PRIVATE mm_module_types mm_light mm_core mm_platform)
# A write_file step's `from` names a file in the repository, such as a shipped script.
target_compile_definitions(mm_scenarios PRIVATE MM_REPO_ROOT="${CMAKE_SOURCE_DIR}")

# Kernel micro-bench: ns per call for the power-function kernels, on the host. A report, not a
# test (no ctest registration): the numbers go into performance.md and gate a kernel swap.
add_executable(mm_bench bench/bench_kernels.cpp)
target_include_directories(mm_bench PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(mm_bench PRIVATE mm_core mm_platform)

# Effect sweep: each effect and script through six sizes against the hard checks of a reference effect. A report,
# not a test: moondeck/check/bench_effects.py runs it in parallel and writes the table.
add_executable(mm_effects bench/bench_effects.cpp)
target_include_directories(mm_effects PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(mm_effects PRIVATE mm_module_types mm_light mm_core mm_platform)

# Tempo harness: decoded audio through AudioService's block analysis, one line per frame. A report,
# not a test: moondeck/check/bench_tempo.py pipes files through it and scores the tempo.
add_executable(mm_tempo bench/bench_tempo.cpp)
target_include_directories(mm_tempo PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(mm_tempo PRIVATE mm_core mm_platform)
