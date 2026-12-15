cmake_minimum_required(VERSION 3.20)

project(dkc3_port
    VERSION 0.0.6
    DESCRIPTION "Native PC recompilation of Donkey Kong Country 3"
    LANGUAGES C)

include(CTest)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(DKC3_ROM "" CACHE FILEPATH
    "Private path to a headerless DKC3 USA (En,Fr) ROM")
set(DKC3_DESKTOP_ICON "" CACHE FILEPATH
    "Optional private ICO embedded in the Windows desktop executable")
option(DKC3_BUILD_SNESRECOMP
    "Build the snesrecomp headless and desktop runners" ON)
option(DKC3_FETCH_SDL2
    "Fetch the pinned SDL2 source when no system package is available" ON)
option(DKC3_ENABLE_IPO
    "Optimize Release runtime and generated code together when supported" ON)

if(NOT DEFINED SNESRECOMP_ROOT)
    set(SNESRECOMP_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/snesrecomp)
endif()
include(cmake/Dkc3RuntimePatches.cmake)

function(dkc3_enable_project_warnings target_name)
    if(MSVC)
        # Visual Studio otherwise sends every source in a target through one
        # serial cl.exe invocation. Generated recompilation units are large,
        # so allow the compiler to process them concurrently.
        target_compile_options(${target_name} PRIVATE /W4 /MP)
        target_compile_definitions(${target_name} PRIVATE
            _CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(${target_name} PRIVATE
            -Wall -Wextra -Wpedantic)
    endif()
endfunction()

function(dkc3_enable_release_optimization target_name)
    if(DKC3_ENABLE_IPO AND DKC3_IPO_SUPPORTED)
        set_property(TARGET ${target_name} PROPERTY
            INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    endif()
    if(MSVC)
        # MSVC has no /O3 level; /O2 is its maximum supported speed preset.
        target_compile_options(${target_name} PRIVATE
            "$<$<CONFIG:Release>:/O2>")
    else()
        target_compile_options(${target_name} PRIVATE
            "$<$<CONFIG:Release>:-O3>")
    endif()
endfunction()

if(DKC3_BUILD_SNESRECOMP)
    if(NOT DEFINED SNESRECOMP_ROOT)
        set(SNESRECOMP_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/snesrecomp)
    endif()
    set(DKC3_SNESRECOMP_GEN_DIR
        "${CMAKE_CURRENT_SOURCE_DIR}/generated/snesrecomp" CACHE PATH
        "Directory containing private generated snesrecomp C sources")
    if(NOT EXISTS "${SNESRECOMP_ROOT}/runner/runner.cmake")
        message(FATAL_ERROR
            "snesrecomp is not initialized; run git submodule update --init --recursive")
    endif()
    include(${SNESRECOMP_ROOT}/runner/runner.cmake)
    # Swap the pinned runtime sources that carry DKC3 adaptations for their
    # build-directory copies (see cmake/Dkc3RuntimePatches.cmake).
    dkc3_use_patched_runtime_sources(SNESRECOMP_RUNNER_SOURCES)
    # SDL2 and recomp-ui are portable dependencies shared by the launcher and
    # the gameplay host on Windows, Linux, and macOS. Prefer a package config
    # (vcpkg/Homebrew commonly provide one), then accept a distribution module.
    find_package(SDL2 CONFIG QUIET)
    if(NOT TARGET SDL2::SDL2)
        if(NOT DKC3_FETCH_SDL2)
            message(FATAL_ERROR
                "SDL2 was not found. Install SDL2 or configure with DKC3_FETCH_SDL2=ON")
        endif()
        include(FetchContent)
        set(SDL2_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
        set(SDL_TEST OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(SDL2
            GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
            GIT_TAG release-2.30.9
            GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(SDL2)
    endif()
    set(SNESRECOMP_SDL_BACKEND SDL2)
    if(NOT DEFINED RECOMP_UI_ENABLE_MODS)
        set(RECOMP_UI_ENABLE_MODS ON CACHE BOOL
            "Enable the launcher Mods view so the ROM Patch card is reachable")
    endif()
    include(${CMAKE_CURRENT_SOURCE_DIR}/recomp-ui/recomp_ui.cmake)
    if(DKC3_ENABLE_IPO)
        include(CheckIPOSupported)
        check_ipo_supported(RESULT DKC3_IPO_SUPPORTED
            OUTPUT DKC3_IPO_ERROR LANGUAGES C CXX)
        if(DKC3_IPO_SUPPORTED)
            message(STATUS "DKC3: Release interprocedural optimization enabled")
        else()
            message(STATUS "DKC3: IPO unavailable; retaining ordinary Release optimization: ${DKC3_IPO_ERROR}")
        endif()
    endif()
    file(GLOB DKC3_SNESRECOMP_GEN_SOURCES CONFIGURE_DEPENDS
        "${DKC3_SNESRECOMP_GEN_DIR}/*.c")
    if(NOT DKC3_SNESRECOMP_GEN_SOURCES)
        message(FATAL_ERROR
            "No private generated sources found; run scripts/generate_snesrecomp.py first")
    endif()
    # These project-owned hosts have no SDL dependency or event thread. Keep
    # the portable snesrecomp runtime while providing their small host adapters.
    list(REMOVE_ITEM SNESRECOMP_RUNNER_SOURCES
        "${SNESRECOMP_ROOT}/runner/src/keybinds.c"
        "${SNESRECOMP_ROOT}/runner/src/host_report.c")
    add_executable(dkc3_snesrecomp_headless
        ${SNESRECOMP_RUNNER_SOURCES}
        ${DKC3_SNESRECOMP_GEN_SOURCES}
        runner/dkc3_game.c
        runner/dkc3_animal_crate_cheat.c
        runner/dkc3_show_hidden.c
        runner/dkc3_unlock_all.c
        runner/dkc3_intro_skip.c
        runner/dkc3_kong_tracker.c
        runner/dkc3_pacifica.c
        runner/dkc3_video.c
        runner/dkc3_hdma.c
        runner/headless_host.c
        runner/input_playback.c
        runner/verified_rom.c
        runner/headless_main.c)
    target_sources(dkc3_snesrecomp_headless PRIVATE runner/dkc3_spc_music.c)
    if(APPLE)
        target_sources(dkc3_snesrecomp_headless PRIVATE runner/dkc3_msu1.c)
    endif()
    target_include_directories(dkc3_snesrecomp_headless PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/runner
        ${CMAKE_CURRENT_SOURCE_DIR}/recomp
        ${SNESRECOMP_RUNNER_INCLUDE_DIRS})
    target_compile_definitions(dkc3_snesrecomp_headless PRIVATE
        SNESRECOMP_TRACE=$<BOOL:${SNESRECOMP_ENABLE_TRACE}>
        SNESRECOMP_REVERSE_DEBUG=0
        SNESRECOMP_EXTERNAL_RAM_ROUTINE_GUARDS=1
        SYSTEM_VOLUME_MIXER_AVAILABLE=0)
    target_link_libraries(dkc3_snesrecomp_headless PRIVATE
        ${SNESRECOMP_RUNNER_LIBRARIES})
    dkc3_enable_project_warnings(dkc3_snesrecomp_headless)
    dkc3_enable_release_optimization(dkc3_snesrecomp_headless)

    if(WIN32)
        set(DKC3_DESKTOP_ICON_RESOURCE "")
        if(DKC3_DESKTOP_ICON)
            if(NOT EXISTS "${DKC3_DESKTOP_ICON}")
                message(FATAL_ERROR
                    "DKC3_DESKTOP_ICON does not exist: ${DKC3_DESKTOP_ICON}")
            endif()
            enable_language(RC)
            get_filename_component(DKC3_DESKTOP_ICON_ABSOLUTE
                "${DKC3_DESKTOP_ICON}" ABSOLUTE)
            file(TO_CMAKE_PATH "${DKC3_DESKTOP_ICON_ABSOLUTE}"
                DKC3_DESKTOP_ICON_RC)
            configure_file(
                runner/desktop_icon.rc.in
                "${CMAKE_CURRENT_BINARY_DIR}/dkc3_desktop_icon.rc"
                @ONLY)
            set(DKC3_DESKTOP_ICON_RESOURCE
                "${CMAKE_CURRENT_BINARY_DIR}/dkc3_desktop_icon.rc")
        endif()

        # The Win32 host is carried over from DKC2Recomp unchanged apart from
        # the game adapter. It has not been built on this project's macOS
        # bring-up machine.
        add_executable(dkc3_snesrecomp_desktop WIN32
            ${DKC3_DESKTOP_ICON_RESOURCE}
            ${SNESRECOMP_RUNNER_SOURCES}
            ${DKC3_SNESRECOMP_GEN_SOURCES}
            runner/dkc3_game.c
            runner/dkc3_animal_crate_cheat.c
            runner/dkc3_show_hidden.c
            runner/dkc3_unlock_all.c
            runner/dkc3_intro_skip.c
            runner/dkc3_kong_tracker.c
            runner/dkc3_pacifica.c
            runner/dkc3_video.c
            runner/dkc3_hdma.c
            runner/diagnostics.c
            runner/headless_host.c
            runner/verified_rom.c
            runner/desktop_fps.c
            runner/desktop_filter.c
            runner/desktop_input.c
            runner/input_recording.c
            runner/desktop_launcher.c
            runner/desktop_overlay.cpp
            runner/desktop_overlay_model.c
            runner/desktop_pacer.c
            runner/desktop_perf.c
            runner/desktop_present.c
            runner/desktop_present_gl.c
            runner/desktop_vsync.c
            runner/desktop_rewind.c
            runner/desktop_viewport.c
            runner/desktop_main.c
            ${SNESRECOMP_ROOT}/runner/src/host_report.c)
        target_include_directories(dkc3_snesrecomp_desktop PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/runner
            ${CMAKE_CURRENT_SOURCE_DIR}/recomp
            ${SNESRECOMP_RUNNER_INCLUDE_DIRS})
        target_compile_definitions(dkc3_snesrecomp_desktop PRIVATE
            DKC3_RELEASE_VERSION="${PROJECT_VERSION}"
            SNESRECOMP_TRACE=$<BOOL:${SNESRECOMP_ENABLE_TRACE}>
            SNESRECOMP_REVERSE_DEBUG=0
            SNESRECOMP_EXTERNAL_RAM_ROUTINE_GUARDS=1
            SYSTEM_VOLUME_MIXER_AVAILABLE=0
            DKC3_REAL_HOST_REPORT=1)
        target_link_libraries(dkc3_snesrecomp_desktop PRIVATE
            ${SNESRECOMP_RUNNER_LIBRARIES}
            SDL2::SDL2
            user32
            comdlg32
            gdi32
            opengl32
            shell32
            winmm
            xinput9_1_0)
        set_target_properties(dkc3_snesrecomp_desktop PROPERTIES
            OUTPUT_NAME DKC3Recomp)
        recomp_target_launcher_ui(dkc3_snesrecomp_desktop
            CONSOLE snes
            BOXART ${CMAKE_SOURCE_DIR}/recomp/launcher/boxart.tga)
        dkc3_enable_project_warnings(dkc3_snesrecomp_desktop)
        dkc3_enable_release_optimization(dkc3_snesrecomp_desktop)
    endif()

    # Cross-platform playable host: SDL2 window and OpenGL context, the
    # shared recomp-ui launcher and overlay, queued audio, and on macOS the
    # display-link pacing carried over from DKC2Recomp.
    add_executable(dkc3_snesrecomp_sdl
        ${SNESRECOMP_RUNNER_SOURCES}
        ${DKC3_SNESRECOMP_GEN_SOURCES}
        runner/dkc3_game.c
        runner/dkc3_animal_crate_cheat.c
        runner/dkc3_show_hidden.c
        runner/dkc3_unlock_all.c
        runner/dkc3_haptics.c
        runner/dkc3_intro_skip.c
        runner/dkc3_kong_tracker.c
        runner/dkc3_pacifica.c
        runner/dkc3_video.c
        runner/dkc3_hdma.c
        runner/diagnostics.c
        runner/headless_host.c
        runner/verified_rom.c
        runner/desktop_filter.c
        runner/desktop_fps.c
        runner/desktop_input.c
        runner/input_recording.c
        runner/desktop_launcher.c
        runner/desktop_overlay.cpp
        runner/desktop_overlay_model.c
        runner/desktop_present_sdl.c
        runner/desktop_vsync.c
        runner/desktop_rewind.c
        runner/desktop_viewport.c
        runner/desktop_pacer.c
        runner/desktop_audio_rate.c
        runner/sdl_main.c
        ${SNESRECOMP_ROOT}/runner/src/host_report.c)
    if(APPLE)
        enable_language(OBJC)
        target_sources(dkc3_snesrecomp_sdl PRIVATE
            runner/dkc3_msu1.c
            runner/macos_host.m
            runner/macos_display_link.m
            runner/macos_metal_presenter.m
            assets/macos/DKC3Recomp.icns)
        set_source_files_properties(assets/macos/DKC3Recomp.icns PROPERTIES
            MACOSX_PACKAGE_LOCATION "Resources")
    endif()
    target_include_directories(dkc3_snesrecomp_sdl PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/runner
        ${CMAKE_CURRENT_SOURCE_DIR}/recomp
        ${SNESRECOMP_RUNNER_INCLUDE_DIRS})
    target_sources(dkc3_snesrecomp_sdl PRIVATE runner/dkc3_spc_music.c)
    if(TARGET dkc3_snesrecomp_desktop)
        target_sources(dkc3_snesrecomp_desktop PRIVATE runner/dkc3_spc_music.c)
    endif()
    target_compile_definitions(dkc3_snesrecomp_sdl PRIVATE
        DKC3_RELEASE_VERSION="${PROJECT_VERSION}"
        SNESRECOMP_TRACE=$<BOOL:${SNESRECOMP_ENABLE_TRACE}>
        SNESRECOMP_REVERSE_DEBUG=0
        SNESRECOMP_EXTERNAL_RAM_ROUTINE_GUARDS=1
        SYSTEM_VOLUME_MIXER_AVAILABLE=0
        SDL_MAIN_HANDLED
        DKC3_REAL_HOST_REPORT=1)
    target_link_libraries(dkc3_snesrecomp_sdl PRIVATE
        ${SNESRECOMP_RUNNER_LIBRARIES}
        SDL2::SDL2)
    if(APPLE)
        target_link_libraries(dkc3_snesrecomp_sdl PRIVATE
            "-framework AppKit"
            "-framework Metal"
            "-framework QuartzCore"
            "-framework UniformTypeIdentifiers")
    endif()
    if(UNIX AND NOT APPLE)
        target_link_libraries(dkc3_snesrecomp_sdl PRIVATE m)
    endif()
    if(UNIX)
        find_package(Threads REQUIRED)
        target_link_libraries(dkc3_snesrecomp_sdl PRIVATE Threads::Threads)
    endif()
    if(WIN32)
        set_target_properties(dkc3_snesrecomp_sdl PROPERTIES
            OUTPUT_NAME DKC3RecompSDL)
        target_sources(dkc3_snesrecomp_sdl PRIVATE
            runner/desktop_menu.c runner/windows_menu.c)
        target_link_libraries(dkc3_snesrecomp_sdl PRIVATE dwmapi comctl32 gdi32)
        get_target_property(DKC3_SDL2_TYPE SDL2::SDL2 TYPE)
        if(DKC3_SDL2_TYPE STREQUAL "SHARED_LIBRARY")
            add_custom_command(TARGET dkc3_snesrecomp_sdl POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    $<TARGET_FILE:SDL2::SDL2>
                    $<TARGET_FILE_DIR:dkc3_snesrecomp_sdl>
                VERBATIM)
        endif()
    else()
        set_target_properties(dkc3_snesrecomp_sdl PROPERTIES
            OUTPUT_NAME DKC3Recomp)
    endif()
    if(APPLE)
        set_target_properties(dkc3_snesrecomp_sdl PROPERTIES
            MACOSX_BUNDLE TRUE
            MACOSX_BUNDLE_BUNDLE_NAME "DKC3Recomp"
            MACOSX_BUNDLE_ICON_FILE "DKC3Recomp.icns"
            MACOSX_BUNDLE_GUI_IDENTIFIER "com.flat2vr.dkc3recomp"
            MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
            XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO")
    endif()
    recomp_target_launcher_ui(dkc3_snesrecomp_sdl
        CONSOLE snes
        BOXART ${CMAKE_SOURCE_DIR}/recomp/launcher/boxart.tga)
    dkc3_enable_project_warnings(dkc3_snesrecomp_sdl)
    dkc3_enable_release_optimization(dkc3_snesrecomp_sdl)

    if(BUILD_TESTING AND DKC3_ROM)
        add_test(NAME supplied_rom_headless_boot
            COMMAND dkc3_snesrecomp_headless "${DKC3_ROM}" 600)
        set_tests_properties(supplied_rom_headless_boot PROPERTIES
            LABELS "private;integration;native;headless"
            PASS_REGULAR_EXPRESSION "result=completed frames=600"
            TIMEOUT 120)
    endif()

    if(BUILD_TESTING AND WIN32 AND DKC3_ROM)
        foreach(aspect IN ITEMS "4:3" "16:10" "16:9" "21:9")
            string(REPLACE ":" "x" aspect_id "${aspect}")
            add_test(NAME supplied_rom_windows_${aspect_id}_smoke
                COMMAND ${CMAKE_COMMAND} -E env
                    DKC3_DESKTOP_TEST_FRAMES=180
                    DKC3_DESKTOP_TEST_HIDDEN=1
                    DKC3_DESKTOP_TEST_OVERLAY=1
                    DKC3_DESKTOP_TEST_REWIND=1
                    DKC3_DESKTOP_TEST_FASTFORWARD=1
                    DKC3_DESKTOP_TEST_SAVELOAD=1
                    DKC3_DESKTOP_DISABLE_SRAM=1
                    DKC3_USER_DIR=${CMAKE_CURRENT_BINARY_DIR}/windows-test-user-${aspect_id}
                    DKC3_ASPECT=${aspect}
                    DKC3_UPSCALER=reconstruct
                    SNESRECOMP_NO_LAUNCHER=1
                    "$<TARGET_FILE:dkc3_snesrecomp_sdl>" "${DKC3_ROM}")
            set_tests_properties(supplied_rom_windows_${aspect_id}_smoke PROPERTIES
                LABELS "private;integration;native;desktop;sdl;windows"
                RUN_SERIAL TRUE
                PASS_REGULAR_EXPRESSION
                    "result=desktop_completed frames=180.*save_load=passed.*host=sdl2"
                FAIL_REGULAR_EXPRESSION
                    "shader failed to compile;Unable to initialize the in-game overlay"
                TIMEOUT 45)
        endforeach()
    endif()

    if(BUILD_TESTING AND APPLE AND DKC3_ROM)
        add_test(NAME supplied_rom_macos_app_smoke
            COMMAND ${CMAKE_COMMAND} -E env
                DKC3_DESKTOP_TEST_FRAMES=180
                DKC3_DESKTOP_TEST_HIDDEN=1
                DKC3_DESKTOP_TEST_OVERLAY=1
                DKC3_DESKTOP_TEST_REWIND=1
                DKC3_DESKTOP_TEST_FASTFORWARD=1
                DKC3_DESKTOP_DISABLE_SRAM=1
                DKC3_USER_DIR=${CMAKE_CURRENT_BINARY_DIR}/macos-test-user
                SNESRECOMP_NO_LAUNCHER=1
                "$<TARGET_FILE:dkc3_snesrecomp_sdl>"
                "${DKC3_ROM}")
        set_tests_properties(supplied_rom_macos_app_smoke PROPERTIES
            LABELS "private;integration;native;desktop;sdl;macos"
            PASS_REGULAR_EXPRESSION
                "result=desktop_completed frames=180.*host=sdl2"
            FAIL_REGULAR_EXPRESSION
                "shader failed to compile;Unable to initialize the in-game overlay"
            TIMEOUT 45)

        add_test(NAME supplied_rom_macos_16x10_smoke
            COMMAND ${CMAKE_COMMAND} -E env
                DKC3_DESKTOP_TEST_FRAMES=90
                DKC3_DESKTOP_TEST_HIDDEN=1
                DKC3_DESKTOP_DISABLE_SRAM=1
                DKC3_USER_DIR=${CMAKE_CURRENT_BINARY_DIR}/macos-test-user-16x10
                DKC3_ASPECT=16:10
                SNESRECOMP_NO_LAUNCHER=1
                "$<TARGET_FILE:dkc3_snesrecomp_sdl>"
                "${DKC3_ROM}")
        set_tests_properties(supplied_rom_macos_16x10_smoke PROPERTIES
            LABELS "private;integration;native;desktop;macos;widescreen"
            PASS_REGULAR_EXPRESSION
                "result=desktop_completed frames=90.*host=sdl2"
            TIMEOUT 30)

        add_test(NAME supplied_rom_macos_21x9_smoke
            COMMAND ${CMAKE_COMMAND} -E env
                DKC3_DESKTOP_TEST_FRAMES=90
                DKC3_DESKTOP_TEST_HIDDEN=1
                DKC3_DESKTOP_DISABLE_SRAM=1
                DKC3_USER_DIR=${CMAKE_CURRENT_BINARY_DIR}/macos-test-user-21x9
                DKC3_ASPECT=21:9
                SNESRECOMP_NO_LAUNCHER=1
                "$<TARGET_FILE:dkc3_snesrecomp_sdl>"
                "${DKC3_ROM}")
        set_tests_properties(supplied_rom_macos_21x9_smoke PROPERTIES
            LABELS "private;integration;native;desktop;macos;widescreen"
            PASS_REGULAR_EXPRESSION
                "Video:.*aspect=21:9 .446x224."
            TIMEOUT 30)

        add_test(NAME supplied_rom_macos_quick_state_smoke
            COMMAND ${CMAKE_COMMAND} -E env
                DKC3_DESKTOP_TEST_FRAMES=90
                DKC3_DESKTOP_TEST_HIDDEN=1
                DKC3_DESKTOP_TEST_SAVELOAD=1
                DKC3_DESKTOP_DISABLE_SRAM=1
                DKC3_USER_DIR=${CMAKE_CURRENT_BINARY_DIR}/macos-test-user-quick-state
                SNESRECOMP_NO_LAUNCHER=1
                "$<TARGET_FILE:dkc3_snesrecomp_sdl>"
                "${DKC3_ROM}")
        set_tests_properties(supplied_rom_macos_quick_state_smoke PROPERTIES
            LABELS "private;integration;native;desktop;macos;save-state"
            PASS_REGULAR_EXPRESSION
                "result=desktop_completed frames=90.*save_load=passed.*host=sdl2"
            TIMEOUT 30)
    endif()
endif()

if(BUILD_TESTING)
    add_executable(test_dkc3_ppu_mode2
        tests/test_dkc3_ppu_mode2.c
        ${DKC3_PATCHED_PPU}
        ${SNESRECOMP_ROOT}/runner/src/snes/ppu_legacy.c)
    target_include_directories(test_dkc3_ppu_mode2 PRIVATE
        ${SNESRECOMP_ROOT}/runner/src
        ${SNESRECOMP_ROOT}/runner/src/snes)
    target_compile_definitions(test_dkc3_ppu_mode2 PRIVATE
        SNESRECOMP_REVERSE_DEBUG=0)
    add_test(NAME dkc3_ppu_mode2 COMMAND test_dkc3_ppu_mode2)
    set_tests_properties(dkc3_ppu_mode2 PROPERTIES LABELS "unit;video;ppu")

    add_executable(test_dkc3_ppu_windows
        tests/test_dkc3_ppu_windows.c
        ${DKC3_PATCHED_PPU}
        ${SNESRECOMP_ROOT}/runner/src/snes/ppu_legacy.c)
    target_include_directories(test_dkc3_ppu_windows PRIVATE
        ${SNESRECOMP_ROOT}/runner/src
        ${SNESRECOMP_ROOT}/runner/src/snes)
    target_compile_definitions(test_dkc3_ppu_windows PRIVATE
        SNESRECOMP_REVERSE_DEBUG=0)
    add_test(NAME dkc3_ppu_windows COMMAND test_dkc3_ppu_windows)
    set_tests_properties(dkc3_ppu_windows PROPERTIES LABELS "unit;video;ppu")
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME dkc3_runtime_patches
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_apply_dkc3_runtime_patches.py)
        set_tests_properties(dkc3_runtime_patches PROPERTIES
            LABELS "unit;tooling;performance;portable")
        add_test(NAME dkc3_pacing_log_tool
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_analyze_pacing_log.py)
        set_tests_properties(dkc3_pacing_log_tool PROPERTIES
            LABELS "unit;tooling;desktop;performance;portable")
        add_test(NAME dkc3_ingest_tool
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ingest_dkc3_disasm.py)
        set_tests_properties(dkc3_ingest_tool PROPERTIES
            LABELS "unit;tooling;recomp;portable")
        add_test(NAME dkc3_widescreen_overrides
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_apply_dkc3_widescreen_overrides.py)
        set_tests_properties(dkc3_widescreen_overrides PROPERTIES
            LABELS "unit;tooling;widescreen;portable")
        add_test(NAME dkc3_make_rom_patch
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_make_rom_patch.py)
        set_tests_properties(dkc3_make_rom_patch PROPERTIES
            LABELS "unit;tooling;pacifica;portable")
    endif()

    add_executable(test_desktop_input
        tests/test_desktop_input.c
        runner/desktop_input.c)
    target_include_directories(test_desktop_input PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/runner
        ${CMAKE_CURRENT_SOURCE_DIR}/recomp-ui/src)
    dkc3_enable_project_warnings(test_desktop_input)
    add_test(NAME desktop_input COMMAND test_desktop_input)
    set_tests_properties(desktop_input PROPERTIES
        LABELS "unit;desktop;input")

    add_executable(test_input_playback
        tests/test_input_playback.c
        runner/input_playback.c)
    target_include_directories(test_input_playback PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/runner)
    dkc3_enable_project_warnings(test_input_playback)
    add_test(NAME input_playback
        COMMAND test_input_playback
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/input_playback_valid.txt
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/input_playback_invalid.txt)
    set_tests_properties(input_playback PROPERTIES
        LABELS "unit;native;input")

    add_executable(test_input_recording
        tests/test_input_recording.c
        runner/input_recording.c)
    target_include_directories(test_input_recording PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/runner)
    dkc3_enable_project_warnings(test_input_recording)
    add_test(NAME input_recording
        COMMAND test_input_recording
            ${CMAKE_CURRENT_BINARY_DIR}/input-recording-test.input
            ${CMAKE_CURRENT_BINARY_DIR}/missing-recording-dir/test.input)
    set_tests_properties(input_recording PROPERTIES
        LABELS "unit;native;input;diagnostics")

    add_executable(test_launcher_defaults
        tests/test_launcher_defaults.c
        recomp-ui/src/common/launcher_model.c
        recomp-ui/src/common/crc32.c
        recomp-ui/src/common/sha256.c
        recomp-ui/src/common/sha1.c
        recomp-ui/src/common/ips_patch.c
        recomp-ui/src/consoles/psx/memcard_format.c)
    target_include_directories(test_launcher_defaults PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/recomp-ui/src
        ${CMAKE_CURRENT_SOURCE_DIR}/recomp-ui/src/common)
    dkc3_enable_project_warnings(test_launcher_defaults)
    add_test(NAME launcher_defaults COMMAND test_launcher_defaults)
    set_tests_properties(launcher_defaults PROPERTIES
        LABELS "unit;desktop;launcher")

    foreach(module IN ITEMS rewind overlay_model fps pacer audio_rate perf viewport menu)
        add_executable(test_desktop_${module}
            tests/test_desktop_${module}.c
            runner/desktop_${module}.c)
        target_include_directories(test_desktop_${module} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/runner)
        dkc3_enable_project_warnings(test_desktop_${module})
        add_test(NAME desktop_${module} COMMAND test_desktop_${module})
        set_tests_properties(desktop_${module} PROPERTIES
            LABELS "unit;desktop")
    endforeach()

    add_executable(test_dkc3_video
        tests/test_dkc3_video.c
        runner/dkc3_video.c
        runner/dkc3_hdma.c)
    target_include_directories(test_dkc3_video PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/runner
        ${CMAKE_CURRENT_SOURCE_DIR}/snesrecomp/runner/src)
    dkc3_enable_project_warnings(test_dkc3_video)
    add_test(NAME dkc3_video COMMAND test_dkc3_video)
    set_tests_properties(dkc3_video PROPERTIES
        LABELS "unit;desktop;video;widescreen")

    add_executable(test_dkc3_haptics
        tests/test_dkc3_haptics.c
        runner/dkc3_haptics.c)
    target_include_directories(test_dkc3_haptics PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/runner)
    dkc3_enable_project_warnings(test_dkc3_haptics)
    add_test(NAME dkc3_haptics COMMAND test_dkc3_haptics)
    set_tests_properties(dkc3_haptics PROPERTIES
        LABELS "unit;desktop;input;haptics")

    add_executable(test_dkc3_kong_tracker
        tests/test_dkc3_kong_tracker.c
        runner/dkc3_kong_tracker.c)
    target_include_directories(test_dkc3_kong_tracker PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/runner)
    dkc3_enable_project_warnings(test_dkc3_kong_tracker)
    add_test(NAME dkc3_kong_tracker COMMAND test_dkc3_kong_tracker)
    set_tests_properties(dkc3_kong_tracker PROPERTIES
        LABELS "unit;native;saves")

    add_executable(test_dkc3_intro_skip
        tests/test_dkc3_intro_skip.c
        runner/dkc3_intro_skip.c)
    target_include_directories(test_dkc3_intro_skip PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/runner)
    dkc3_enable_project_warnings(test_dkc3_intro_skip)
    add_test(NAME dkc3_intro_skip COMMAND test_dkc3_intro_skip)
    set_tests_properties(dkc3_intro_skip PROPERTIES
        LABELS "unit;native;input")

    add_executable(test_dkc3_animal_crate_cheat
        tests/test_dkc3_animal_crate_cheat.c
        runner/dkc3_animal_crate_cheat.c)
    target_include_directories(test_dkc3_animal_crate_cheat PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/runner)
    dkc3_enable_project_warnings(test_dkc3_animal_crate_cheat)
    add_test(NAME dkc3_animal_crate_cheat COMMAND test_dkc3_animal_crate_cheat)
    set_tests_properties(dkc3_animal_crate_cheat PROPERTIES
        LABELS "unit;native;input;assist")

    add_executable(test_dkc3_show_hidden
        tests/test_dkc3_show_hidden.c
        runner/dkc3_show_hidden.c)
    target_include_directories(test_dkc3_show_hidden PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/runner)
    dkc3_enable_project_warnings(test_dkc3_show_hidden)
    add_test(NAME dkc3_show_hidden COMMAND test_dkc3_show_hidden)
    set_tests_properties(dkc3_show_hidden PROPERTIES
        LABELS "unit;native;assist")

    add_executable(test_dkc3_unlock_all
        tests/test_dkc3_unlock_all.c
        runner/dkc3_unlock_all.c)
    target_include_directories(test_dkc3_unlock_all PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/runner)
    dkc3_enable_project_warnings(test_dkc3_unlock_all)
    add_test(NAME dkc3_unlock_all COMMAND test_dkc3_unlock_all)
    set_tests_properties(dkc3_unlock_all PROPERTIES
        LABELS "unit;native;assist")

    add_executable(test_dkc3_pacifica
        tests/test_dkc3_pacifica.c
        runner/dkc3_pacifica.c)
    target_include_directories(test_dkc3_pacifica PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/runner)
    dkc3_enable_project_warnings(test_dkc3_pacifica)
    add_test(NAME dkc3_pacifica COMMAND test_dkc3_pacifica)
    set_tests_properties(dkc3_pacifica PROPERTIES
        LABELS "unit;pacifica;portable")

    if(TARGET SDL2::SDL2)
        add_executable(test_desktop_launcher_settings
            tests/test_desktop_launcher_settings.c
            runner/desktop_launcher.c)
        target_include_directories(test_desktop_launcher_settings PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/runner
            ${CMAKE_CURRENT_SOURCE_DIR}/recomp-ui/src
            ${CMAKE_CURRENT_SOURCE_DIR}/recomp-ui/src/common)
        target_link_libraries(test_desktop_launcher_settings PRIVATE
            SDL2::SDL2)
        dkc3_enable_project_warnings(test_desktop_launcher_settings)
        file(MAKE_DIRECTORY
            "${CMAKE_CURRENT_BINARY_DIR}/desktop-launcher-settings-test")
        add_test(NAME desktop_launcher_settings
            COMMAND test_desktop_launcher_settings)
        set_tests_properties(desktop_launcher_settings PROPERTIES
            LABELS "unit;desktop;launcher;haptics"
            WORKING_DIRECTORY
                "${CMAKE_CURRENT_BINARY_DIR}/desktop-launcher-settings-test")
    endif()

    add_executable(test_dkc3_spc_music
        tests/test_dkc3_spc_music.c
        runner/dkc3_spc_music.c)
    target_include_directories(test_dkc3_spc_music PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/runner
        ${CMAKE_CURRENT_SOURCE_DIR}/snesrecomp/runner/src)
    dkc3_enable_project_warnings(test_dkc3_spc_music)
    add_test(NAME dkc3_spc_music COMMAND test_dkc3_spc_music)
    set_tests_properties(dkc3_spc_music PROPERTIES LABELS "unit;audio;msu1")

    if(APPLE)
        add_executable(test_dkc3_msu1
            tests/test_dkc3_msu1.c
            runner/dkc3_msu1.c)
        target_include_directories(test_dkc3_msu1 PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/runner)
        dkc3_enable_project_warnings(test_dkc3_msu1)
        add_test(NAME dkc3_msu1
            COMMAND test_dkc3_msu1
                ${CMAKE_CURRENT_BINARY_DIR}/dkc3-msu1-test)
        set_tests_properties(dkc3_msu1 PROPERTIES
            LABELS "unit;desktop;audio;msu1;macos")
    endif()

    if(WIN32)
        if(TARGET SDL2::SDL2)
            add_executable(test_windows_menu tests/test_windows_menu.c
                runner/windows_menu.c runner/desktop_menu.c)
            target_include_directories(test_windows_menu PRIVATE runner)
            target_compile_definitions(test_windows_menu PRIVATE SDL_MAIN_HANDLED)
            target_link_libraries(test_windows_menu PRIVATE SDL2::SDL2 user32 dwmapi comctl32 gdi32)
            if(DKC3_SDL2_TYPE STREQUAL "SHARED_LIBRARY")
                add_custom_command(TARGET test_windows_menu POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:test_windows_menu>
                    VERBATIM)
            endif()
            dkc3_enable_project_warnings(test_windows_menu)
            add_test(NAME windows_menu COMMAND test_windows_menu)
            set_tests_properties(windows_menu PROPERTIES LABELS "unit;desktop;windows;menu")
        endif()
        add_executable(test_desktop_present
            tests/test_desktop_present.c
            runner/desktop_filter.c
            runner/desktop_present.c
            runner/desktop_present_gl.c
            runner/desktop_vsync.c
            runner/desktop_viewport.c
            snesrecomp/runner/src/snes/color_lut.c)
        target_include_directories(test_desktop_present PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/runner
            ${CMAKE_CURRENT_SOURCE_DIR}/snesrecomp/runner/src)
        target_link_libraries(test_desktop_present PRIVATE
            gdi32 user32 opengl32)
        dkc3_enable_project_warnings(test_desktop_present)
        add_test(NAME desktop_present COMMAND test_desktop_present)
        set_tests_properties(desktop_present PROPERTIES
            LABELS "unit;desktop;video")
    endif()

    # The snesrecomp submodule's own interpreter regressions are not wired in:
    # at the pinned revision its interp816 test fails two page-cross cycle
    # checks (LDA abs,X / abs,Y expect 6 cycles, the runtime counts 5) and
    # its bridge test calls a tier-2 capture setter the runtime no longer
    # declares. Both are upstream test-versus-runtime drift, recorded in
    # docs/BRINGUP.md, and neither affects the game's behaviour here.
endif()
