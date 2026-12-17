cmake_minimum_required(VERSION 3.22)

get_filename_component(CSE_ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}" ABSOLUTE)
get_filename_component(CSE_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

set(CSE_CORE_SOURCES
    src/cse_common.c
    src/cse_json.c
    src/cse_data.c
    src/cse_save.c
    src/cse_math.c
    src/cse_overlay.c
    src/cse_font.c
    src/cse_raster.c
    src/cse_image.c
    src/cse_backdrop.c
    src/cse_mesh.c
    src/cse_models.c
    src/cse_demo.c
    src/cse_bench.c
    src/cse_platform.c
)

add_library(cse_core STATIC ${CSE_CORE_SOURCES})
target_include_directories(cse_core PUBLIC "${CSE_ENGINE_DIR}/src")
target_include_directories(cse_core PRIVATE "${CSE_REPO_ROOT}/src/external")
target_compile_features(cse_core PUBLIC c_std_11)
target_compile_definitions(cse_core PRIVATE _CRT_SECURE_NO_WARNINGS)
if (WIN32)
    target_link_libraries(cse_core PUBLIC psapi)
endif()
if (MSVC)
    target_compile_options(cse_core PRIVATE /utf-8 /W3 /O2 /fp:fast)
    set_target_properties(cse_core PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
else()
    target_compile_options(cse_core PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter)
endif()

if (WIN32 AND PLATFORM STREQUAL "Win32")
    add_library(cse_win STATIC src/cse_soft.c src/cse_audio.c src/cse_selftest.c)
    target_include_directories(cse_win PUBLIC "${CSE_ENGINE_DIR}/src")
    target_link_libraries(cse_win PUBLIC cse_core PRIVATE raylib gdi32 user32)
    target_compile_definitions(cse_win PRIVATE _CRT_SECURE_NO_WARNINGS)
    if (MSVC)
        target_compile_options(cse_win PRIVATE /utf-8 /W3 /O2)
        set_target_properties(cse_win PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    endif()
    if (EXISTS "${CSE_ENGINE_DIR}/src/cse_app_desktop.c")
        add_executable(cse_demo src/cse_app_desktop.c)
        target_compile_features(cse_demo PRIVATE c_std_11)
        target_compile_definitions(cse_demo PRIVATE _CRT_SECURE_NO_WARNINGS)
        target_link_libraries(cse_demo PRIVATE cse_win cse_core raylib gdi32 user32 winmm psapi)
        if (MSVC)
            target_compile_options(cse_demo PRIVATE /utf-8 /W3 /O2)
            set_target_properties(cse_demo PROPERTIES INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
        endif()
        add_custom_command(TARGET cse_demo POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${CSE_REPO_ROOT}/resources" "$<TARGET_FILE_DIR:cse_demo>/resources")
    endif()
endif()

if (ANDROID)
    set_target_properties(cse_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(cse_main SHARED
        src/cse_app_android.c
        src/cse_audio.c
        src/cse_selftest.c
    )
    set_target_properties(cse_main PROPERTIES OUTPUT_NAME "main" POSITION_INDEPENDENT_CODE ON)
    target_include_directories(cse_main PRIVATE
        "${CSE_ENGINE_DIR}/src"
        "${CSE_REPO_ROOT}/src/external"
        "${ANDROID_NDK}/sources/android/native_app_glue"
    )
    target_compile_features(cse_main PRIVATE c_std_11)
    target_compile_options(cse_main PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter)
    # Force the native glue object out of the static raylib archive and export the launcher entry.
    target_link_options(cse_main PRIVATE "-Wl,-u,ANativeActivity_onCreate" "-Wl,--wrap=fopen")
    target_link_libraries(cse_main PRIVATE cse_core raylib log android EGL GLESv2 OpenSLES m dl)
endif()

if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
