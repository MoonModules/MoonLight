# The headers every build generates before it compiles, the one list the host, ESP32 and Teensy projects include.
# It defines three targets a project orders its own targets after: build_info_gen (build_id.h), ui_embed (ui_embedded.h) and moonlive_catalog (script_catalog.h).
# The interpreter is the including project's: MM_PYTHON, a path (the ESP-IDF's own Python, since the IDF's container carries no uv), or else UV_EXECUTABLE.
# Each reaches the two scripts as one value, a list on a command line being split by make or passed whole by MSBuild.
get_filename_component(MM_REPO ${CMAKE_CURRENT_LIST_DIR}/.. ABSOLUTE)
if(MM_PYTHON)
    set(MM_PYTHON_CMD ${MM_PYTHON})
    set(MM_PYTHON_ARG -DPYTHON_CMD=${MM_PYTHON})
else()
    set(MM_PYTHON_CMD ${UV_EXECUTABLE} run python)
    set(MM_PYTHON_ARG -DUV_EXECUTABLE=${UV_EXECUTABLE})
endif()

# build_id.h, from library.json and git: the build id and the default version, for build_info.cpp alone.
# Out of date on purpose, so it runs on every build: MM_BUILD_ID is the git hash the binary is built from, the one answer to "which code is on this board?",
# and a rule pinned to library.json's timestamp left it stale, which reads as a failed flash. The generator rewrites the header only when its content changes,
# so an unchanged tree recompiles build_info.cpp alone, the one unit holding the clock (its stamp is touched on every run), and relinks.
add_custom_target(build_info_gen ALL
    COMMAND ${MM_PYTHON_CMD} ${MM_REPO}/moondeck/build/generate_build_info.py
    BYPRODUCTS ${MM_REPO}/src/core/util/build_id.h ${MM_REPO}/src/core/util/build_date.stamp
    COMMENT "Generating build_id.h (git build id)"
    VERBATIM)
set_source_files_properties(${MM_REPO}/src/core/util/build_info.cpp PROPERTIES OBJECT_DEPENDS ${MM_REPO}/src/core/util/build_date.stamp)

# ui_embedded.h, every UI file as a C array. The files are globbed, so one added to src/ui re-embeds with no edit here.
file(GLOB MM_UI_SOURCES CONFIGURE_DEPENDS ${MM_REPO}/src/ui/*.js ${MM_REPO}/src/ui/*.html ${MM_REPO}/src/ui/*.css
     ${MM_REPO}/src/ui/*.png ${MM_REPO}/src/ui/vendor/*.js)
add_custom_command(
    OUTPUT ${MM_REPO}/src/ui/ui_embedded.h
    COMMAND ${CMAKE_COMMAND} -DUI_DIR=${MM_REPO}/src/ui -DOUT=${MM_REPO}/src/ui/ui_embedded.h ${MM_PYTHON_ARG} -P ${MM_REPO}/src/ui/embed_ui.cmake
    DEPENDS ${MM_UI_SOURCES} ${MM_REPO}/src/ui/embed_ui.cmake ${MM_REPO}/moondeck/build/bundle_ui.py
    COMMENT "Embedding UI files")
add_custom_target(ui_embed DEPENDS ${MM_REPO}/src/ui/ui_embedded.h)
# Ordering a target after ui_embed does not recompile an object when the embed changes, so the one unit that includes it depends on the file itself.
set_source_files_properties(${MM_REPO}/src/core/system/HttpServerModule.cpp PROPERTIES OBJECT_DEPENDS ${MM_REPO}/src/ui/ui_embedded.h)

# script_catalog.h, the name of every factory script, so the picker offers the whole library while the device holds only what someone picked.
file(GLOB_RECURSE MM_MOONLIVE_SCRIPTS CONFIGURE_DEPENDS
     ${MM_REPO}/moonlive/*.mle ${MM_REPO}/moonlive/*.mll ${MM_REPO}/moonlive/*.mlm ${MM_REPO}/moonlive/*.mls ${MM_REPO}/moonlive/*.mlp)
# The file list is a dependency beside each file's timestamp: DEPENDS sees an edited script and misses a deleted one, which then stayed in the catalog.
# The list is written at configure time from the glob, so a removal changes it and the command runs again.
string(REPLACE ";" "\n" MM_MOONLIVE_SCRIPT_LIST "${MM_MOONLIVE_SCRIPTS}")
file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/moonlive_scripts.stamp CONTENT "${MM_MOONLIVE_SCRIPT_LIST}\n")
# The rule's OUTPUT is a stamp in the build tree: a clean deletes every OUTPUT, and the header is a tracked source whose new timestamp
# with the same bytes makes check_esp32_built call every ESP32 build stale. The generator writes the header only when its content changes.
add_custom_command(
    OUTPUT ${CMAKE_BINARY_DIR}/moonlive_catalog.stamp
    COMMAND ${CMAKE_COMMAND} -DSCRIPT_DIR=${MM_REPO}/moonlive -DOUT=${MM_REPO}/src/core/moonlive/script_catalog.h ${MM_PYTHON_ARG} -P ${MM_REPO}/src/core/moonlive/catalog_scripts.cmake
    COMMAND ${CMAKE_COMMAND} -E touch ${CMAKE_BINARY_DIR}/moonlive_catalog.stamp
    DEPENDS ${MM_MOONLIVE_SCRIPTS} ${CMAKE_BINARY_DIR}/moonlive_scripts.stamp ${MM_REPO}/src/core/moonlive/catalog_scripts.cmake ${MM_REPO}/src/core/moonlive/catalog_scripts.py
    COMMENT "Generating MoonLive script catalog")
add_custom_target(moonlive_catalog DEPENDS ${CMAKE_BINARY_DIR}/moonlive_catalog.stamp)
