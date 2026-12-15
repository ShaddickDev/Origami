find_package(Qt6 REQUIRED COMPONENTS Concurrent)
# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB origami_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM origami_sources ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
add_library(origami_core STATIC ${origami_sources})
target_include_directories(origami_core PUBLIC src)
target_link_libraries(origami_core PUBLIC
  Qt6::Concurrent Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::Svg Qt6::DBus)
target_compile_options(origami_core PUBLIC -Wall -Wextra)

add_executable(origami src/main.cpp src/resources.qrc)
target_link_libraries(origami PRIVATE origami_core)

if(BUILD_TESTING)
  add_executable(origami_tests tests/origami_tests.cpp src/resources.qrc)
  target_link_libraries(origami_tests PRIVATE origami_core Qt6::Test)
  add_test(NAME origami_tests COMMAND origami_tests)
  set_tests_properties(origami_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1")
endif()

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS origami RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/origami.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/origami.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES ${PROJECT_SOURCE_DIR}/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/origami)
