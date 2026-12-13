find_package(LayerShellQt REQUIRED)

add_library(origami_shell_core STATIC src/barview.cpp src/barview.h src/hotkey.cpp src/hotkey.h src/snapview.cpp src/snapview.h)
target_include_directories(origami_shell_core PUBLIC src)
target_link_libraries(origami_shell_core PUBLIC origami_core)

add_executable(origami-bar src/main.cpp src/barwindows.cpp src/barwindows.h ../app/src/resources.qrc)
target_link_libraries(origami-bar PRIVATE origami_shell_core LayerShellQt::Interface)

add_executable(origami-spotlight src/spotlight_main.cpp src/spotlightwindow.cpp src/spotlightwindow.h ../app/src/resources.qrc)
target_link_libraries(origami-spotlight PRIVATE origami_shell_core LayerShellQt::Interface)

add_executable(origami-flyout src/flyout_main.cpp src/flyoutwindow.cpp src/flyoutwindow.h ../app/src/resources.qrc)
target_link_libraries(origami-flyout PRIVATE origami_shell_core LayerShellQt::Interface)

add_executable(origami-snap src/snap_main.cpp ../app/src/resources.qrc)
target_link_libraries(origami-snap PRIVATE origami_shell_core LayerShellQt::Interface)

add_executable(origami-prism src/prism_main.cpp src/prismwallpaper.cpp src/prismwallpaper.h src/prism.qrc)
target_link_libraries(origami-prism PRIVATE Qt6::Gui Qt6::Network Qt6::OpenGL LayerShellQt::Interface)

add_executable(origami_bar_tests tests/bar_tests.cpp ../app/src/resources.qrc)
target_link_libraries(origami_bar_tests PRIVATE origami_shell_core Qt6::Test)
add_test(NAME origami_bar_tests COMMAND origami_bar_tests)
set_tests_properties(origami_bar_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1")

install(TARGETS origami-bar origami-spotlight origami-flyout origami-snap origami-prism RUNTIME DESTINATION bin)
install(DIRECTORY ../data/themes/ DESTINATION share/origami/themes)
install(DIRECTORY ../modules/ DESTINATION share/origami/modules FILES_MATCHING PATTERN "*" PATTERN "README.md" EXCLUDE)
install(DIRECTORY ../shells/ DESTINATION share/origami/shells FILES_MATCHING PATTERN "*" PATTERN "README.md" EXCLUDE)
