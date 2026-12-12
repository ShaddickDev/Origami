qt_policy(SET QTP0004 NEW)

qt_add_executable(origami main.cpp)

qt_add_qml_module(origami
    URI Origami
    VERSION 1.0
    QML_FILES
        qml/Main.qml
    RESOURCES
        icons/origami.svg
)

target_link_libraries(origami PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg)

include(GNUInstallDirs)
install(TARGETS origami RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
