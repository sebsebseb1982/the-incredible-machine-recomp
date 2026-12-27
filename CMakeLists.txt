cmake_minimum_required(VERSION 3.21)
project(tim-recomp VERSION 0.1.0 LANGUAGES C CXX)

option(TIM_BUILD_SDL "Build the SDL2 application" ON)
option(TIM_BUILD_TESTS "Build host-side tests" ON)
set(TIM_GAME_DATA "" CACHE PATH "Your copy of the game, to also test with real levels")
option(TIM_SANITIZE "Build with AddressSanitizer (plus UBSan outside MSVC)" OFF)
option(TIM_FETCH_SDL "Download SDL2 when no system package is found" ON)
set(TIM_VERSION "" CACHE STRING "Version of a release; others never look for updates")
set(TIM_SDL2_STUB_LIB "" CACHE FILEPATH "AArch64 SDL2 link-only stub (PortMaster)")
set(TIM_SDL2_HEADERS "" CACHE PATH "SDL2 headers for the PortMaster stub")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(TIM_SANITIZE)
    if(MSVC)
        add_compile_options(/fsanitize=address /Zi)
        add_link_options(/INCREMENTAL:NO /DEBUG)
    else()
        add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -g)
        add_link_options(-fsanitize=address,undefined)
    endif()
endif()

add_library(tim_core STATIC
    src/audio/fm_chip.cpp
    src/audio/fm_driver.cpp
    src/audio/sound_bank.cpp
    src/audio/sound_player.cpp
    src/core/resource.cpp
    src/core/level.cpp
    src/core/bitmap.cpp
    src/core/compression.cpp
    src/core/font.cpp
    src/core/palette.cpp
    src/core/sha256.cpp
    src/core/file_io.cpp
    src/game/goals.cpp
    src/game/level_sprites.cpp
    src/game/machine.cpp
    src/game/progress.cpp
    src/game/part_behavior.cpp
    src/game/part_shapes.cpp
    src/game/part_table.cpp
    src/game/puzzle.cpp
    src/game/ropes.cpp
    src/game/session.cpp
    src/game/simulation.cpp
)
target_include_directories(tim_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(tim_core PUBLIC cxx_std_20)

# The updates of the port itself: the network and its files, without SDL.
find_package(Threads REQUIRED)
add_library(tim_update STATIC
    src/update/archive.cpp
    src/update/http_get.cpp
    src/update/json.cpp
    src/update/process.cpp
    src/update/release.cpp
    src/update/self_update.cpp
    src/update/update_checker.cpp
)
target_link_libraries(tim_update PUBLIC tim_core Threads::Threads ${CMAKE_DL_LIBS})
if(WIN32)
    target_link_libraries(tim_update PRIVATE winhttp)
endif()

add_executable(tim-data tools/native/tim_data.cpp)
target_link_libraries(tim-data PRIVATE tim_core)

if(MSVC)
    target_compile_options(tim_core PRIVATE /W4 /permissive-)
    target_compile_options(tim_update PRIVATE /W4 /permissive-)
    target_compile_options(tim-data PRIVATE /W4 /permissive-)
else()
    target_compile_options(tim_core PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(tim_update PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(tim-data PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(TIM_BUILD_SDL)
    if(TIM_SDL2_STUB_LIB)
        if(NOT TIM_SDL2_HEADERS)
            message(FATAL_ERROR "TIM_SDL2_HEADERS is required with TIM_SDL2_STUB_LIB")
        endif()
        add_library(tim_sdl2 SHARED IMPORTED GLOBAL)
        set_target_properties(tim_sdl2 PROPERTIES
            IMPORTED_LOCATION "${TIM_SDL2_STUB_LIB}"
            IMPORTED_SONAME "libSDL2-2.0.so.0"
            INTERFACE_INCLUDE_DIRECTORIES "${TIM_SDL2_HEADERS}"
        )
        set(TIM_SDL2_TARGET tim_sdl2)
    else()
        find_package(SDL2 CONFIG QUIET)
        if(TARGET SDL2::SDL2)
            set(TIM_SDL2_TARGET SDL2::SDL2)
        elseif(TARGET SDL2::SDL2-static)
            set(TIM_SDL2_TARGET SDL2::SDL2-static)
        elseif(TIM_FETCH_SDL)
            include(FetchContent)
            set(SDL_SHARED OFF CACHE BOOL "" FORCE)
            set(SDL_STATIC ON CACHE BOOL "" FORCE)
            set(SDL_TEST OFF CACHE BOOL "" FORCE)
            FetchContent_Declare(SDL2
                DOWNLOAD_EXTRACT_TIMESTAMP TRUE
                URL
                    https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz
                    https://www.libsdl.org/release/SDL2-2.32.10.tar.gz
                URL_HASH SHA256=5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165
            )
            FetchContent_MakeAvailable(SDL2)
            if(TARGET SDL2::SDL2-static)
                set(TIM_SDL2_TARGET SDL2::SDL2-static)
            else()
                set(TIM_SDL2_TARGET SDL2::SDL2)
            endif()
        else()
            message(FATAL_ERROR "SDL2 was not found and TIM_FETCH_SDL is OFF")
        endif()
    endif()

    add_executable(tim-recomp
        src/platform/main.cpp
        src/platform/application.cpp
        src/platform/audio_output.cpp
        src/platform/game_screen.cpp
        src/platform/level_renderer.cpp
        src/platform/screens.cpp
        src/platform/sdl_support.cpp
        src/platform/updates.cpp
    )
    target_link_libraries(tim-recomp PRIVATE tim_core tim_update ${TIM_SDL2_TARGET})
    if(TARGET SDL2::SDL2main)
        target_link_libraries(tim-recomp PRIVATE SDL2::SDL2main)
    endif()
    if(TIM_VERSION)
        set(TIM_REPORTED_VERSION "${TIM_VERSION}")
    else()
        set(TIM_REPORTED_VERSION "dev")
    endif()
    target_compile_definitions(tim-recomp PRIVATE TIM_VERSION="${TIM_REPORTED_VERSION}")
    target_compile_definitions(tim-data PRIVATE TIM_VERSION="${TIM_REPORTED_VERSION}")
    if(MSVC)
        target_compile_options(tim-recomp PRIVATE /W4 /permissive-)
    else()
        target_compile_options(tim-recomp PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()

if(NOT TIM_VERSION)
    set(TIM_VERSION "dev")
endif()
if(NOT DEFINED TIM_REPORTED_VERSION)
    target_compile_definitions(tim-data PRIVATE TIM_VERSION="${TIM_VERSION}")
endif()

foreach(target tim-data tim-recomp)
    if(TARGET ${target})
        set_target_properties(${target} PROPERTIES
            SKIP_BUILD_RPATH TRUE
            BUILD_WITH_INSTALL_RPATH TRUE
            INSTALL_RPATH ""
        )
    endif()
endforeach()

include(GNUInstallDirs)
install(TARGETS tim-data RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(TARGET tim-recomp)
    install(TARGETS tim-recomp RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
install(FILES README.md LICENSE THIRD_PARTY_NOTICES.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(FILES licenses/SDL2.txt DESTINATION ${CMAKE_INSTALL_DOCDIR}/licenses)

if(TIM_BUILD_TESTS)
    enable_testing()
    add_executable(tim-core-tests tests/core_tests.cpp)
    target_link_libraries(tim-core-tests PRIVATE tim_core)
    add_test(NAME core COMMAND tim-core-tests)

    add_executable(tim-resource-tests tests/resource_tests.cpp)
    target_link_libraries(tim-resource-tests PRIVATE tim_core)
    add_test(NAME resource COMMAND tim-resource-tests)

    add_executable(tim-level-tests tests/level_tests.cpp)
    target_link_libraries(tim-level-tests PRIVATE tim_core)
    add_test(NAME level COMMAND tim-level-tests)

    add_executable(tim-bitmap-tests tests/bitmap_tests.cpp)
    target_link_libraries(tim-bitmap-tests PRIVATE tim_core)
    add_test(NAME bitmap COMMAND tim-bitmap-tests)

    add_executable(tim-compression-tests tests/compression_tests.cpp)
    target_link_libraries(tim-compression-tests PRIVATE tim_core)
    add_test(NAME compression COMMAND tim-compression-tests)

    add_executable(tim-game-tests tests/game_tests.cpp)
    target_link_libraries(tim-game-tests PRIVATE tim_core)
    add_test(NAME game COMMAND tim-game-tests)

    add_executable(tim-mechanism-tests tests/mechanism_tests.cpp)
    target_link_libraries(tim-mechanism-tests PRIVATE tim_core)
    add_test(NAME mechanisms COMMAND tim-mechanism-tests)

    add_executable(tim-machine-tests tests/machine_tests.cpp)
    target_link_libraries(tim-machine-tests PRIVATE tim_core)
    add_test(NAME machine COMMAND tim-machine-tests)
    if(TIM_GAME_DATA)
        add_test(NAME machine-data COMMAND tim-machine-tests "${TIM_GAME_DATA}")
    endif()

    add_executable(tim-solution-tests tests/solution_tests.cpp)
    target_link_libraries(tim-solution-tests PRIVATE tim_core)
    if(TIM_GAME_DATA)
        add_test(NAME solutions COMMAND tim-solution-tests "${TIM_GAME_DATA}")
    endif()

    add_executable(tim-session-tests tests/session_tests.cpp)
    target_link_libraries(tim-session-tests PRIVATE tim_core)
    if(TIM_GAME_DATA)
        add_test(NAME session COMMAND tim-session-tests "${TIM_GAME_DATA}")
    endif()

    add_executable(tim-sound-tests tests/sound_tests.cpp)
    target_link_libraries(tim-sound-tests PRIVATE tim_core)
    add_test(NAME sound COMMAND tim-sound-tests)
    if(TIM_GAME_DATA)
        add_test(NAME sound-data COMMAND tim-sound-tests "${TIM_GAME_DATA}")
    endif()

    add_executable(tim-update-tests tests/update_tests.cpp)
    target_link_libraries(tim-update-tests PRIVATE tim_update)
    add_test(NAME update COMMAND tim-update-tests)

    # Independent seeds, so that ctest -j runs them side by side.
    add_executable(tim-fuzz-tests tests/fuzz_tests.cpp)
    target_link_libraries(tim-fuzz-tests PRIVATE tim_core)
    foreach(seed 1 2 3)
        add_test(NAME fuzz-${seed} COMMAND tim-fuzz-tests --seed ${seed})
    endforeach()

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME python-tools
            COMMAND "${Python3_EXECUTABLE}" -m unittest discover -s tests -p "test_*.py" -v)
        set_tests_properties(python-tools PROPERTIES
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()

    if(TARGET tim-recomp)
        add_executable(tim-play-tests tests/play_tests.cpp
            src/platform/audio_output.cpp
            src/platform/game_screen.cpp
            src/platform/level_renderer.cpp
            src/platform/screens.cpp
            src/platform/sdl_support.cpp
            src/platform/updates.cpp
        )
        target_link_libraries(tim-play-tests PRIVATE tim_core tim_update ${TIM_SDL2_TARGET})
        if(TIM_GAME_DATA)
            add_test(NAME play COMMAND tim-play-tests "${TIM_GAME_DATA}")
            set_tests_properties(play PROPERTIES
                ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")
        endif()
        add_test(NAME sdl-smoke COMMAND tim-recomp --smoke-test --frames 2)
        set_tests_properties(sdl-smoke PROPERTIES
            ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")
    endif()
endif()
