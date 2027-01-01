cmake_minimum_required(VERSION 3.21)
project(nice_mixer VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Widgets Concurrent)

add_library(mixer_core
    src/cpp/config.cpp
    src/cpp/routing_graph.cpp
)
target_include_directories(mixer_core PUBLIC src/cpp)
target_link_libraries(mixer_core PUBLIC Qt6::Core)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(WIREPLUMBER REQUIRED IMPORTED_TARGET wireplumber-0.5)
    pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
    target_sources(mixer_core PRIVATE
        src/cpp/pipewire_backend.cpp
        src/cpp/pipewire_routing_graph.cpp
        src/cpp/virtual_sinks.cpp
    )
    target_link_libraries(mixer_core PRIVATE PkgConfig::WIREPLUMBER PkgConfig::PIPEWIRE)
endif()

add_executable(nice-mixer
    src/cpp/main.cpp
    src/cpp/mixer_window.cpp
)
target_link_libraries(nice-mixer PRIVATE mixer_core Qt6::Widgets Qt6::Concurrent)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(mixer_tests tests/mixer_tests.cpp src/cpp/mixer_window.cpp)
    target_link_libraries(mixer_tests PRIVATE mixer_core Qt6::Widgets Qt6::Concurrent Qt6::Test)
    add_test(NAME mixer_tests COMMAND mixer_tests)
    set_tests_properties(mixer_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        find_package(Python3 COMPONENTS Interpreter)
        find_program(DBUS_RUN_SESSION dbus-run-session)
        find_program(PIPEWIRE_EXECUTABLE pipewire)
        find_program(WIREPLUMBER_EXECUTABLE wireplumber)
        find_program(PW_CLI_EXECUTABLE pw-cli)
        find_program(PW_DUMP_EXECUTABLE pw-dump)
        find_program(PW_CAT_EXECUTABLE pw-cat)
        find_program(WPCTL_EXECUTABLE wpctl)
        if(Python3_Interpreter_FOUND AND DBUS_RUN_SESSION AND PIPEWIRE_EXECUTABLE
           AND WIREPLUMBER_EXECUTABLE AND PW_CLI_EXECUTABLE AND PW_DUMP_EXECUTABLE
           AND PW_CAT_EXECUTABLE AND WPCTL_EXECUTABLE)
            add_test(NAME isolated_pipewire
                COMMAND ${DBUS_RUN_SESSION} -- ${Python3_EXECUTABLE}
                        ${CMAKE_CURRENT_SOURCE_DIR}/tests/isolated_pipewire.py $<TARGET_FILE:mixer_tests>)
            set_tests_properties(isolated_pipewire PROPERTIES TIMEOUT 75)
        else()
            message(STATUS "Isolated PipeWire integration test unavailable: missing runtime tools")
        endif()
    endif()
endif()
