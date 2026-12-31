cmake_minimum_required(VERSION 3.24)
project(sfa VERSION 0.9.0 LANGUAGES CXX)

find_package(ZLIB QUIET)
if(NOT ZLIB_FOUND)   # Windows, standalone packages: always built in
  enable_language(C)
  include(FetchContent)
  FetchContent_Declare(zlib_source
    URL https://github.com/madler/zlib/archive/refs/tags/v1.3.1.tar.gz
    URL_HASH SHA256=17e88863f3600672ab49182f217281b6fc4d3c762bde361935e436a95214d05c
    SOURCE_SUBDIR sources-only)   # without the CMakeLists.txt of zlib
  FetchContent_MakeAvailable(zlib_source)
  set(SFA_ZLIB_FILES adler32 compress crc32 deflate infback inffast inflate inftrees trees uncompr zutil)
  list(TRANSFORM SFA_ZLIB_FILES REPLACE "(.+)" "${zlib_source_SOURCE_DIR}/\\1.c")
  add_library(sfa_zlib STATIC ${SFA_ZLIB_FILES})
  target_include_directories(sfa_zlib SYSTEM PUBLIC ${zlib_source_SOURCE_DIR})
  add_library(ZLIB::ZLIB ALIAS sfa_zlib)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
add_compile_options(-g)   # debug info in release too: line numbers for crash reports (addr2line/atos), optimisation stays
add_compile_options(-fmacro-prefix-map=${CMAKE_BINARY_DIR}/= -fmacro-prefix-map=${CMAKE_SOURCE_DIR}/=)   # __FILE__ without paths of the build machine

add_library(sfa_warnings INTERFACE)
target_compile_options(sfa_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)

# formats: file formats of the original, plain library without SDL
add_library(sfa_formats STATIC src/formats/image.cpp src/formats/lwo.cpp src/formats/flc.cpp src/formats/font.cpp src/formats/lws.cpp src/formats/mve.cpp src/formats/acm.cpp)
target_include_directories(sfa_formats PUBLIC src)
target_link_libraries(sfa_formats PUBLIC ZLIB::ZLIB PRIVATE sfa_warnings)

# render: software rasteriser for previews
add_library(sfa_render STATIC src/render/light.cpp src/render/raster.cpp src/render/text.cpp src/render/scene.cpp src/render/texmap.cpp src/render/tiles.cpp)
target_link_libraries(sfa_render PUBLIC sfa_formats PRIVATE sfa_warnings)

option(SFA_FETCH_SDL "Download and build SDL3 if it is not installed" ON)
find_package(SDL3 3.2 CONFIG QUIET)
if(NOT SDL3_FOUND)
  if(NOT SFA_FETCH_SDL)
    message(FATAL_ERROR "SDL3 not found (install it or set SFA_FETCH_SDL=ON)")
  endif()
  message(STATUS "SDL3 not installed – building it too")
  include(FetchContent)
  set(SDL_SHARED OFF CACHE BOOL "" FORCE)
  set(SDL_STATIC ON CACHE BOOL "" FORCE)
  set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(SDL3
    URL https://github.com/libsdl-org/SDL/releases/download/release-3.2.10/SDL3-3.2.10.tar.gz
    URL_HASH SHA256=f87be7b4dec66db4098e9c167b2aa34e2ca10aeb5443bdde95ae03185ed513e0
  )
  FetchContent_MakeAvailable(SDL3)
endif()

# data: game data descriptions (ships)
add_library(sfa_data STATIC src/data/shipdef.cpp src/data/damage_areas.cpp src/data/stringdb.cpp src/data/starsystem.cpp src/data/screendef.cpp)
target_include_directories(sfa_data PUBLIC src)
target_link_libraries(sfa_data PRIVATE sfa_warnings)

# script: script VM (.INT), plain logic without SDL
add_library(sfa_script STATIC src/script/int_file.cpp src/script/vm.cpp src/script/analysis.cpp)
target_include_directories(sfa_script PUBLIC src)
target_link_libraries(sfa_script PRIVATE sfa_warnings)

add_executable(sfa-vm apps/vm/main.cpp)
target_link_libraries(sfa-vm PRIVATE sfa_script sfa_warnings)

add_library(sfa_game STATIC src/game/shipmodel.cpp src/game/flight.cpp src/game/combat.cpp src/game/ship_systems.cpp src/game/power.cpp src/game/damage.cpp src/game/collision.cpp src/game/ai_conditions.cpp src/game/ai_learning.cpp src/game/ai_steer.cpp src/game/ai_avoid.cpp src/game/net_track.cpp src/game/attack_points.cpp src/game/warp_plan.cpp src/game/orbit.cpp src/game/rule_tree.cpp src/game/plan_tree.cpp src/game/ai_agent.cpp src/game/ai_attack_plan.cpp src/game/shield_flash.cpp src/game/corona.cpp src/game/tractor_beam.cpp src/game/starfield.cpp src/game/explosion.cpp src/game/debris.cpp src/game/particles.cpp)
target_link_libraries(sfa_game PUBLIC sfa_data sfa_formats PRIVATE sfa_warnings)

# net: sockets and lobby protocol (network page, TCP/IP instead of IPX), without SDL
add_library(sfa_net STATIC src/net/socket.cpp src/net/lobby.cpp)
target_include_directories(sfa_net PUBLIC src)
target_link_libraries(sfa_net PRIVATE sfa_warnings $<$<PLATFORM_ID:Windows>:ws2_32>)

# setup: set up game data (read CD images and folders, unpack archives), without SDL
add_library(sfa_setup STATIC src/setup/source.cpp src/setup/archive.cpp src/setup/game_data.cpp)
target_include_directories(sfa_setup PUBLIC src)
target_link_libraries(sfa_setup PRIVATE sfa_warnings)

# program version (git describe) for log and crash report, updated on every build
add_custom_target(sfa_version BYPRODUCTS ${CMAKE_BINARY_DIR}/generated/sfa_version.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR} -DOUT=${CMAKE_BINARY_DIR}/generated/sfa_version.h -P ${CMAKE_SOURCE_DIR}/tools/version.cmake)

add_library(sfa_engine STATIC
    # core: engine, files, sound, log, console, settings, controls
    src/engine/engine.cpp src/engine/assets.cpp src/engine/audio.cpp src/engine/log.cpp src/engine/crash.cpp src/engine/crash_windows.cpp src/engine/crash_report.cpp src/engine/console.cpp
    src/engine/settings.cpp src/engine/controls.cpp src/engine/mouse.cpp src/engine/keymap.cpp src/engine/language.cpp src/engine/netlobby.cpp src/engine/netgame.cpp src/engine/netplay.cpp src/engine/savegame.cpp
    src/engine/music.cpp src/engine/textlayout.cpp src/engine/text_layer.cpp src/engine/debug_view.cpp
    # script commands (dispatcher and groups)
    src/engine/script_ops/script_ops.cpp src/engine/script_ops/ops_game.cpp src/engine/script_ops/ops_screen.cpp
    src/engine/script_ops/ops_audio.cpp src/engine/script_ops/ops_dialog.cpp src/engine/script_ops/ops_util.cpp
    src/engine/script_ops/ops_ships.cpp src/engine/script_ops/ops_space.cpp
    # story: dialogs, dialog windows, films, end credits
    src/engine/story/dialog.cpp src/engine/story/dialog_window.cpp src/engine/story/movie.cpp src/engine/story/credits.cpp
    # space: world, 3D scene, combat, ship systems, cockpit displays
    src/engine/space/world.cpp src/engine/space/scene.cpp src/engine/space/combat.cpp src/engine/space/ai_plan.cpp src/engine/space/collision.cpp src/engine/space/ship_resources.cpp
    src/engine/space/hud.cpp
    # bridge stations and navigation
    src/engine/stations/station.cpp src/engine/stations/station_comm.cpp src/engine/stations/station_eng.cpp
    src/engine/stations/station_helm.cpp src/engine/stations/station_history.cpp src/engine/stations/station_library.cpp
    src/engine/stations/station_science.cpp src/engine/stations/nav_overlay.cpp src/engine/stations/navigation.cpp src/engine/stations/local_map.cpp src/engine/map_view.cpp
    # main menu
    src/engine/menu/mainmenu.cpp src/engine/menu/menu_overlay.cpp)
target_link_libraries(sfa_engine PRIVATE $<$<PLATFORM_ID:Windows>:dbghelp>)
target_link_libraries(sfa_engine PUBLIC sfa_net sfa_game sfa_script sfa_render sfa_data sfa_formats PRIVATE sfa_setup sfa_warnings)
add_dependencies(sfa_engine sfa_version)
target_include_directories(sfa_engine PRIVATE ${CMAKE_BINARY_DIR}/generated)

# Dear ImGui (MIT) for the debug window of the game (switch --debug); only sfa-game depends on it
include(FetchContent)
FetchContent_Declare(imgui
  URL https://github.com/ocornut/imgui/archive/refs/tags/v1.91.9b.tar.gz
  URL_HASH SHA256=8e1bbc76c71d74fef2fb85db7e7ca8eba13d6a86623c54992b60162db554ffdb
)
FetchContent_MakeAvailable(imgui)
add_library(sfa_imgui STATIC ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp)
target_include_directories(sfa_imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(sfa_imgui PUBLIC SDL3::SDL3)

# launcher (apps/launcher) with RmlUi (MIT) and FreeType; both are linked in, even if the system has them
option(SFA_LAUNCHER "Build the launcher into sfa-game (start without arguments)" ON)
if(SFA_LAUNCHER)
  add_subdirectory(apps/launcher)
endif()

option(SFA_MACOS_BUNDLE "Build sfa-game as an .app bundle on macOS" OFF)
option(SFA_REMASTER "Build the remaster view (Remaster/game) into sfa-game: Shift+F9" ON)
add_executable(sfa-game apps/game/main.cpp apps/game/debug_window.cpp apps/game/screen.cpp)
if(SFA_REMASTER)   # the only place where the game knows the remaster (apps/game/screen.*)
  add_subdirectory(Remaster/game)
  target_link_libraries(sfa-game PRIVATE sfa_remaster)
  target_compile_definitions(sfa-game PRIVATE SFA_REMASTER)
endif()
if(SFA_LAUNCHER)
  target_link_libraries(sfa-game PRIVATE sfa_launcher)
  target_compile_definitions(sfa-game PRIVATE SFA_LAUNCHER)
endif()
set_target_properties(sfa-game PROPERTIES ENABLE_EXPORTS ON)   # function names in the call chain of the crash log (Linux: -rdynamic)
target_link_libraries(sfa-game PRIVATE sfa_engine sfa_setup sfa_imgui SDL3::SDL3 sfa_warnings)
if(WIN32)   # icon, UTF-8 paths, windowed program without console
  enable_language(RC)
  target_sources(sfa-game PRIVATE packaging/windows/sfa.rc)
  set_target_properties(sfa-game PROPERTIES WIN32_EXECUTABLE ON)
endif()
if(APPLE AND SFA_MACOS_BUNDLE)
  set_target_properties(sfa-game PROPERTIES
    MACOSX_BUNDLE TRUE
    OUTPUT_NAME "SFA Remastered"
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in"
    MACOSX_BUNDLE_BUNDLE_NAME "SFA Remastered"
    MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.chris-ffm.sfa-remastered"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_ICON_FILE "sfa.icns"
  )
  target_sources(sfa-game PRIVATE packaging/icon/sfa.icns)
  set_source_files_properties(packaging/icon/sfa.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
endif()
if(APPLE)
  add_custom_target(macos-dmg
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tools/mac-dmg.sh" --no-build --build-dir "${CMAKE_BINARY_DIR}"
    DEPENDS sfa-game
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    COMMENT "Creating macOS .app bundle and .dmg"
  )
endif()

add_executable(sfa-storywalk apps/storywalk/main.cpp)
target_link_libraries(sfa-storywalk PRIVATE sfa_engine sfa_warnings)
add_executable(sfa-campaignwalk apps/campaignwalk/main.cpp)
target_link_libraries(sfa-campaignwalk PRIVATE sfa_engine sfa_warnings)

add_executable(sfa-flc apps/img/flc.cpp)
target_link_libraries(sfa-flc PRIVATE sfa_formats sfa_warnings)

add_executable(sfa-mve apps/img/mve.cpp)
target_link_libraries(sfa-mve PRIVATE sfa_formats sfa_warnings)

add_executable(sfa-acm apps/img/acm.cpp)
target_link_libraries(sfa-acm PRIVATE sfa_formats sfa_warnings)

add_executable(sfa-text apps/img/text.cpp)
target_link_libraries(sfa-text PRIVATE sfa_render sfa_formats sfa_warnings)

add_executable(sfa-img apps/img/main.cpp)
target_link_libraries(sfa-img PRIVATE sfa_formats sfa_warnings)

add_executable(sfa-lwo apps/lwo/main.cpp)
target_link_libraries(sfa-lwo PRIVATE sfa_render sfa_formats sfa_warnings)

enable_testing()
add_executable(sfa-tests tests/test_main.cpp tests/test_vm.cpp tests/test_formats.cpp tests/test_data.cpp tests/test_flight.cpp tests/test_combat.cpp tests/test_ship_systems.cpp tests/test_keymap.cpp tests/test_mainmenu.cpp tests/test_language.cpp tests/test_net.cpp tests/test_netlobby.cpp tests/test_netgame.cpp tests/test_music.cpp tests/test_navigation.cpp tests/test_mission_flow.cpp tests/test_savegame.cpp tests/test_textlayout.cpp tests/test_crash_report.cpp tests/test_power.cpp tests/test_ai.cpp tests/test_debug_view.cpp tests/test_damage.cpp tests/test_collision.cpp tests/test_ai_avoid.cpp tests/test_attack_points.cpp tests/test_warp_plan.cpp tests/test_orbit.cpp tests/test_evasive_veer.cpp tests/test_rule_tree.cpp tests/test_plan_tree.cpp tests/test_ai_agent.cpp tests/test_ai_attack_plan.cpp tests/test_shield_flash.cpp tests/test_light.cpp tests/test_corona.cpp tests/test_tractor_beam.cpp tests/test_tiles.cpp tests/test_starfield.cpp tests/test_explosion.cpp tests/test_debris.cpp tests/test_particles.cpp tests/test_external_scene.cpp tests/test_setup.cpp)
target_link_libraries(sfa-tests PRIVATE sfa_engine sfa_setup sfa_warnings)
if(SFA_LAUNCHER)
  target_sources(sfa-tests PRIVATE tests/test_launcher.cpp)
  target_link_libraries(sfa-tests PRIVATE sfa_launcher)
endif()
if(SFA_REMASTER)
  target_sources(sfa-tests PRIVATE tests/test_model_library.cpp tests/test_weaponfx.cpp tests/test_wreckage.cpp tests/test_ship_lights.cpp tests/test_warp_streaks.cpp tests/test_planet_look.cpp tests/test_asteroid.cpp tests/test_deep_sky.cpp tests/test_passage.cpp tests/test_chase_camera.cpp tests/test_camera_shots.cpp tests/test_hud_glitch.cpp tests/test_frame_bench.cpp tests/test_backlight.cpp tests/test_screen2d.cpp)
  target_link_libraries(sfa-tests PRIVATE sfa_remaster)
  target_include_directories(sfa-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
endif()
if(NOT WIN32)
  target_sources(sfa-tests PRIVATE tests/test_crash.cpp)   # child processes with fork
endif()
add_test(NAME sfa-tests COMMAND sfa-tests)
