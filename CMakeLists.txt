cmake_minimum_required(VERSION 3.20)
project(NegativeScreen LANGUAGES CXX)

option(BUILD_TESTING "Build the unit tests" ON)
option(NEGATIVE_SCREEN_ENABLE_HTTP_API
    "Compile the optional loopback-only Windows HTTP command API" OFF)

add_library(negative_screen_core
    src/display_controller.cpp
    src/http_protocol.cpp
    src/negative_screen.cpp
)
add_library(NegativeScreen::Core ALIAS negative_screen_core)
target_include_directories(negative_screen_core PUBLIC include)
target_compile_features(negative_screen_core PUBLIC cxx_std_20)

add_executable(negative_screen_cli main.cpp)
target_link_libraries(negative_screen_cli PRIVATE NegativeScreen::Core)

if(WIN32)
    add_executable(negative_screen WIN32 src/windows_app.cpp)
    target_link_libraries(negative_screen PRIVATE NegativeScreen::Core shell32 dwmapi)
    if(NEGATIVE_SCREEN_ENABLE_HTTP_API)
        target_sources(negative_screen PRIVATE src/windows_http_api.cpp)
        target_compile_definitions(negative_screen PRIVATE NEGATIVE_SCREEN_ENABLE_HTTP_API=1)
        target_link_libraries(negative_screen PRIVATE ws2_32)
    endif()
else()
    add_executable(negative_screen main.cpp)
    target_link_libraries(negative_screen PRIVATE NegativeScreen::Core)
endif()

if(BUILD_TESTING)
    enable_testing()
    add_executable(negative_screen_tests tests/negative_screen_tests.cpp)
    target_link_libraries(negative_screen_tests PRIVATE NegativeScreen::Core)
    add_test(NAME negative_screen_tests COMMAND negative_screen_tests)
    foreach(invalid_component NaN Infinity 1.1)
        string(TOLOWER "${invalid_component}" invalid_component_name)
        add_test(NAME negative_screen_cli_rejects_${invalid_component_name}
            COMMAND "${CMAKE_COMMAND}"
                "-DCLI=$<TARGET_FILE:negative_screen_cli>"
                "-DCOMPONENT=${invalid_component}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_rejects_component.cmake")
    endforeach()
endif()

if(MINGW)
    get_filename_component(NEGATIVE_SCREEN_MINGW_BIN "${CMAKE_CXX_COMPILER}" DIRECTORY)

    function(copy_mingw_runtime target)
        foreach(runtime_dll libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll)
            set(runtime_path "${NEGATIVE_SCREEN_MINGW_BIN}/${runtime_dll}")
            if(EXISTS "${runtime_path}")
                add_custom_command(TARGET ${target} POST_BUILD
                    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                        "${runtime_path}" "$<TARGET_FILE_DIR:${target}>"
                )
            endif()
        endforeach()
    endfunction()

    copy_mingw_runtime(negative_screen_cli)
    if(WIN32)
        copy_mingw_runtime(negative_screen)
    endif()
    if(BUILD_TESTING)
        copy_mingw_runtime(negative_screen_tests)
    endif()
endif()
