# Upstream runs from the build tree. Keep both GPU backends together and
# point compiled sprite paths at the source tree after next becomes current.
function(origami_install_tide)
    # GCC flags upstream's ControlCenter fallthrough. Preserve the warning
    # without letting upstream's -Werror abort the entire import.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        set_property(SOURCE src/app/state_manager.cpp APPEND PROPERTY
            COMPILE_OPTIONS -Wno-error=implicit-fallthrough)
    endif()
    foreach(target IN ITEMS Tide-island Tide-island-vulkan tide_settings)
        if(TARGET ${target})
            install(TARGETS ${target} RUNTIME DESTINATION bin)
        endif()
    endforeach()
    foreach(target IN ITEMS tide_app tide_settings)
        if(TARGET ${target})
            get_target_property(defs ${target} COMPILE_DEFINITIONS)
            string(REPLACE "${CMAKE_SOURCE_DIR}/resource" "${ORIGAMI_RESOURCES}" defs "${defs}")
            set_property(TARGET ${target} PROPERTY COMPILE_DEFINITIONS "${defs}")
        endif()
    endforeach()
endfunction()
cmake_language(DEFER CALL origami_install_tide)
