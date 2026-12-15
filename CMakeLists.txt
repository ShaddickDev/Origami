cmake_minimum_required(VERSION 3.21)
project(Origami VERSION 0.1.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# The app is C++ only: Qt Widgets, every control drawn by hand. No QML.
find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Network Svg DBus Test OpenGL)

enable_testing()
add_subdirectory(app)
add_subdirectory(shell)

# origamid, the Rust backend: built by cargo, installed beside the app, and
# started by D-Bus on the first call to its name.
include(GNUInstallDirs)
# Origami's SDDM theme, and the narrow helper that picks it (through pkexec).
install(DIRECTORY data/sddm/origami DESTINATION ${CMAKE_INSTALL_DATADIR}/sddm/themes)
install(PROGRAMS data/login/origami-login DESTINATION lib/origami)
option(ORIGAMI_DEV_BUILD "Build personal Origami Dev with the context-aware AI Prompter" OFF)
option(ORIGAMI_BUILD_ORIGAMID "Build and install origamid with cargo" ON)
if(ORIGAMI_BUILD_ORIGAMID)
  find_program(CARGO cargo REQUIRED)
  set(origamid_target ${CMAKE_BINARY_DIR}/cargo)
  set(origamid_features "")
  if(ORIGAMI_DEV_BUILD)
    list(APPEND origamid_features --features dev-ai)
  endif()
  add_custom_target(origamid ALL
    COMMAND ${CMAKE_COMMAND} -E env CARGO_TARGET_DIR=${origamid_target}
            ${CARGO} build --release --locked ${origamid_features} --manifest-path ${PROJECT_SOURCE_DIR}/Cargo.toml -p origamid
    COMMENT "origamid"
    USES_TERMINAL)
  install(PROGRAMS ${origamid_target}/release/origamid DESTINATION ${CMAKE_INSTALL_BINDIR})
  set(ORIGAMID_EXEC ${CMAKE_INSTALL_FULL_BINDIR}/origamid)
  configure_file(data/dbus-1/services/io.github.shaddickdev.Origami.service.in
                 ${CMAKE_BINARY_DIR}/io.github.shaddickdev.Origami.service @ONLY)
  install(FILES ${CMAKE_BINARY_DIR}/io.github.shaddickdev.Origami.service
          DESTINATION ${CMAKE_INSTALL_DATADIR}/dbus-1/services)
endif()

# Origami Liquid, the Hyprland plugin behind liquid glass: built with its own
# Makefile against the installed Hyprland's headers, when they are there.
# A plugin must match the Hyprland it loads into, so it is rebuilt with it.
find_package(PkgConfig)
if(PkgConfig_FOUND)
  pkg_check_modules(HYPRLAND QUIET hyprland)
endif()
if(HYPRLAND_FOUND)
  include(ProcessorCount)
  ProcessorCount(jobs)
  set(ORIGAMI_LIQUID_JOBS "" CACHE STRING "Parallel jobs for building Origami Liquid (defaults to CPU count)")
  if(ORIGAMI_LIQUID_JOBS)
    set(liquid_jobs "${ORIGAMI_LIQUID_JOBS}")
  elseif(jobs AND NOT jobs EQUAL 0)
    set(liquid_jobs "${jobs}")
  else()
    set(liquid_jobs 2)
  endif()
  set(liquid_src ${PROJECT_SOURCE_DIR}/liquid)
  set(liquid_build ${CMAKE_BINARY_DIR}/liquid)
  set(liquid_sync ${CMAKE_BINARY_DIR}/sync-liquid-src.cmake)
  file(WRITE ${liquid_sync} [=[
file(MAKE_DIRECTORY "${DST}")
file(COPY "${SRC}/Makefile" "${SRC}/LICENSE" DESTINATION "${DST}")
file(COPY "${SRC}/protocols" DESTINATION "${DST}")
file(COPY "${SRC}/src" DESTINATION "${DST}"
  FILES_MATCHING
  PATTERN "*.cpp" PATTERN "*.hpp" PATTERN "*.S" PATTERN "*.c" PATTERN "*.h"
  PATTERN "*-protocol.c" EXCLUDE
  PATTERN "*-server-protocol.h" EXCLUDE)
file(COPY "${SRC}/tests" DESTINATION "${DST}"
  FILES_MATCHING
  PATTERN "*.cpp" PATTERN "*.hpp" PATTERN "*.c" PATTERN "*.h"
  PATTERN "build" EXCLUDE)
]=])
  # Build out-of-tree in ${CMAKE_BINARY_DIR}/liquid so source checkouts (like
  # ~/.config/omarchy/plugins/omagami, watched live by omarchy-shell) are never
  # mutated during a build.
  add_custom_target(origami-liquid ALL
    COMMAND ${CMAKE_COMMAND} -DSRC=${liquid_src} -DDST=${liquid_build} -P ${liquid_sync}
    COMMAND ${CMAKE_COMMAND} -E env MAKEFLAGS= make -C ${liquid_build} -j${liquid_jobs} --no-print-directory
    COMMENT "Origami Liquid for Hyprland ${HYPRLAND_VERSION}"
    USES_TERMINAL)
  add_test(NAME origami_liquid_tests COMMAND make -C ${liquid_build} --no-print-directory test)
  install(FILES ${liquid_build}/origami-liquid.so ${liquid_build}/origami-liquid.so.hyprland DESTINATION lib/origami)
else()
  message(STATUS "Hyprland's headers aren't installed: Origami Liquid is skipped, and liquid glass falls back to a bright frost.")
endif()

# Liquid's source, so origamid can build it against the Hyprland it runs
# with, and rebuild it when Hyprland updates. Release builds ship it without
# building Liquid, as a plugin must match the user's own Hyprland.
option(ORIGAMI_SHIP_LIQUID_SOURCE "Install Origami Liquid's source even where it isn't built" OFF)
if(HYPRLAND_FOUND OR ORIGAMI_SHIP_LIQUID_SOURCE)
  set(liquid ${PROJECT_SOURCE_DIR}/liquid)
  install(FILES ${liquid}/Makefile ${liquid}/LICENSE DESTINATION share/origami/liquid-src)
  install(DIRECTORY ${liquid}/protocols DESTINATION share/origami/liquid-src)
  install(DIRECTORY ${liquid}/src/ DESTINATION share/origami/liquid-src/src
          FILES_MATCHING PATTERN "*.cpp" PATTERN "*.hpp" PATTERN "*.S" PATTERN "*.c" PATTERN "*.h"
          PATTERN "*-protocol.c" EXCLUDE PATTERN "*-server-protocol.h" EXCLUDE)
  install(FILES ${liquid}/LICENSE DESTINATION share/licenses/origami RENAME LICENSE.origami-liquid)
endif()
