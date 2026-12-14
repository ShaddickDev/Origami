find_package(Qt6 REQUIRED COMPONENTS Concurrent)
# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB origami_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM origami_sources ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
if(ORIGAMI_DEV_BUILD)
  file(GLOB origami_dev_sources CONFIGURE_DEPENDS dev/*.cpp dev/*.h)
  list(APPEND origami_sources ${origami_dev_sources})
endif()
add_library(origami_core STATIC ${origami_sources})
target_include_directories(origami_core PUBLIC src)
if(ORIGAMI_DEV_BUILD)
  target_include_directories(origami_core PUBLIC dev)
  target_compile_definitions(origami_core PUBLIC ORIGAMI_DEV_BUILD=1)
endif()
target_link_libraries(origami_core PUBLIC
  Qt6::Concurrent Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::Svg Qt6::DBus)
target_compile_options(origami_core PUBLIC -Wall -Wextra)

add_executable(origami src/main.cpp src/resources.qrc)
target_link_libraries(origami PRIVATE origami_core)
if(ORIGAMI_DEV_BUILD)
  set_target_properties(origami PROPERTIES OUTPUT_NAME origami-dev)
endif()

add_executable(origami_tests tests/origami_tests.cpp src/resources.qrc)
target_link_libraries(origami_tests PRIVATE origami_core Qt6::Test)
add_test(NAME origami_tests COMMAND origami_tests)
set_tests_properties(origami_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1")

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS origami RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(ORIGAMI_DEV_BUILD)
  install(FILES dev/origami-dev.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
else()
  install(FILES share/origami.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
endif()
install(FILES share/origami.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES ${PROJECT_SOURCE_DIR}/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/origami)
