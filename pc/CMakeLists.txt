cmake_minimum_required(VERSION 3.16)
project(rood_pc LANGUAGES C CXX)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
include(CTest) # (the probes below are tests: without it add_test writes no CTestTestfile and ctest finds none)

add_executable(state_diff_test tests/state_diff_test.c src/state_diff.c)
target_include_directories(state_diff_test PRIVATE src)
target_compile_options(state_diff_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME state_diff COMMAND state_diff_test)
add_executable(state_diff_failures_test tests/state_diff_test.c src/state_diff.c)
target_include_directories(state_diff_failures_test PRIVATE src)
target_compile_definitions(state_diff_failures_test PRIVATE STATE_DIFF_TEST_ALLOC DATA_POOL=0)
target_compile_options(state_diff_failures_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
target_link_options(state_diff_failures_test PRIVATE -Wl,--wrap=malloc -Wl,--wrap=calloc)
add_test(NAME state_diff_failures COMMAND state_diff_failures_test)
add_executable(input_record_test tests/input_record_test.c)
target_compile_options(input_record_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME input_record COMMAND input_record_test)
add_executable(tex_provider_test tests/tex_provider_test.c src/tex_provider.c)
target_include_directories(tex_provider_test PRIVATE src)
target_compile_options(tex_provider_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME tex_provider COMMAND tex_provider_test)
add_executable(image_table_test tests/image_table_test.c src/image_table.c)
target_include_directories(image_table_test PRIVATE src)
target_compile_options(image_table_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME image_table COMMAND image_table_test)
add_executable(kept_frames_test tests/kept_frames_test.c)
target_include_directories(kept_frames_test PRIVATE src)
target_compile_options(kept_frames_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME kept_frames COMMAND kept_frames_test)
add_executable(render_list_need_test tests/render_list_need_test.c)
target_include_directories(render_list_need_test PRIVATE src)
target_compile_options(render_list_need_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME render_list_need COMMAND render_list_need_test)
set(SPU_AUDIO third_party/psycross-audio/src/audio)
add_executable(spu_state_test tests/spu_state_test.cpp ${SPU_AUDIO}/PsyX_SPUCore.cpp ${SPU_AUDIO}/PsyX_SPUReverb.cpp ${SPU_AUDIO}/PsyX_IdealReverb.cpp
    ${SPU_AUDIO}/PsyX_ReferenceReverb.cpp ${SPU_AUDIO}/PsyX_ReferenceResampler.cpp)
target_include_directories(spu_state_test PRIVATE third_party/psycross-audio/include third_party/psycross-audio/include/psx ${SPU_AUDIO})
target_compile_options(spu_state_test PRIVATE -Wall -Wextra -UNDEBUG)
add_test(NAME spu_state COMMAND spu_state_test)
add_executable(model_key_test tests/model_key_test.c src/model_key.c)
target_include_directories(model_key_test PRIVATE src)
target_compile_options(model_key_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME model_key COMMAND model_key_test)
add_executable(texel_cover_test tests/texel_cover_test.c src/tex_provider.c)
target_include_directories(texel_cover_test PRIVATE src)
target_compile_options(texel_cover_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
target_link_libraries(texel_cover_test PRIVATE m)
add_test(NAME texel_cover COMMAND texel_cover_test)
add_executable(menu_row_draw_test tests/menu_row_draw_test.c)
target_include_directories(menu_row_draw_test PRIVATE src)
target_compile_options(menu_row_draw_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME menu_row_draw COMMAND menu_row_draw_test)
add_executable(save_store_test tests/save_store_test.c src/save_store.c src/memory_card.c src/autosave_writer.c src/game_save_card.c src/game_save.cpp src/ui/container_store.c)
target_include_directories(save_store_test PRIVATE src ..)
target_compile_features(save_store_test PRIVATE cxx_std_17)
target_compile_definitions(save_store_test PRIVATE ROOD_PC ROOD_PC_LP64 PC_CONTAINER_OPS_PROBE)
target_compile_options(save_store_test PRIVATE -Wall -Wextra -Werror -UNDEBUG -funsigned-char
    "SHELL:-idirafter ${CMAKE_CURRENT_SOURCE_DIR}/include -idirafter ${CMAKE_CURRENT_SOURCE_DIR}/../include/psx")
add_test(NAME save_store COMMAND save_store_test)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # The vsync boundary and the enter into the game are test doubles (snapshot.c's).
    add_executable(state_rewind_test tests/state_rewind_test.c src/state_rewind.c)
    target_include_directories(state_rewind_test PRIVATE src)
    target_compile_options(state_rewind_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
    add_test(NAME state_rewind COMMAND state_rewind_test)
endif()

# The boot diagnostic deliberately uses a 32-bit ABI and the original SDK headers.
# It requires the matching build's extracted assets; it is not part of the
# dependency-free memory probe's default build.
find_package(Python3 COMPONENTS Interpreter REQUIRED)
# The pinned Zig toolchain's verification and cache (pc/tools/zig_toolchain.py), offline.
add_test(NAME zig_toolchain COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/zig_toolchain_test.py)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test(NAME engine_saved_state COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/engine_saved_state_test.py)
endif()
# The Windows build's check on a unit's references to its own weak definitions (pc/tools/coff_weak_refs.py; skipped without MinGW-w64).
add_test(NAME coff_weak_refs COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/coff_weak_refs_test.py)
# Ownership table, preprocessed definitions and generated routing.
add_test(NAME ownership COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/ownership_test.py)
# Owned game code's pure parts (game/): zig test on the 32- and 64-bit targets the game builds for.
execute_process(COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/zig_toolchain.py
    OUTPUT_VARIABLE ROOD_ZIG OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE ROOD_ZIG_MISSING)
if(ROOD_ZIG_MISSING EQUAL 0)
    foreach(target x86_64-linux-musl x86-linux-musl)
        add_test(NAME zig_unit_${target} COMMAND ${ROOD_ZIG} test -target ${target} -O ReleaseSafe
            ${CMAKE_CURRENT_SOURCE_DIR}/../game/common/psx.zig)
    endforeach()
    # Views generated from DWARF (pc/tools/zig_views.py) read a C-filled instance on 32 and 64 bits.
    add_test(NAME zig_views COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/zig_views_test.py)
    # The c module (pc/tools/zig_c.py): a unit's statics are compile errors, externs stay usable.
    add_test(NAME zig_c COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/zig_c_test.py)
    # The battle statics the build globalises (pc/tools/battle_statics.py, PORTING.md §6.5): the C and
    # the global names share one storage; the views link to them.
    add_test(NAME battle_statics COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/battle_statics_test.py)
else()
    message(STATUS "Zig not installed (pc/tools/zig_toolchain.py): zig unit tests skipped")
endif()

# ui_text's multi-channel glyph fields (src/ui_msdf.cpp, msdfgen's core vendored in third_party/msdfgen) against the outline: the digits of
# the shipped fonts have no speck (tests/ui_msdf_probe.cpp). The generator's own sources are built without the probe's warning flags.
file(GLOB ROOD_MSDFGEN_CORE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/msdfgen/core/*.cpp)
add_library(rood_msdfgen OBJECT ${ROOD_MSDFGEN_CORE})
target_include_directories(rood_msdfgen PRIVATE third_party/msdfgen)
target_compile_definitions(rood_msdfgen PRIVATE MSDFGEN_PUBLIC=)
target_compile_features(rood_msdfgen PRIVATE cxx_std_17)
add_executable(ui_msdf_probe tests/ui_msdf_probe.cpp src/ui_msdf.cpp $<TARGET_OBJECTS:rood_msdfgen>)
target_include_directories(ui_msdf_probe PRIVATE src third_party/msdfgen third_party/imgui)
target_compile_definitions(ui_msdf_probe PRIVATE MSDFGEN_PUBLIC=)
target_compile_features(ui_msdf_probe PRIVATE cxx_std_17)
target_compile_options(ui_msdf_probe PRIVATE -Wall -Wextra -Werror)
add_test(NAME ui_msdf_probe COMMAND ui_msdf_probe ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts)

# Light actor prefabs (JSON, expressions, deterministic animation, the
# built-in library in pc/assets/prefabs) without the game.
add_executable(prefab_probe tests/prefab_probe.cpp src/light_prefabs.cpp)
target_include_directories(prefab_probe PRIVATE src)
target_compile_features(prefab_probe PRIVATE cxx_std_17)
target_compile_options(prefab_probe PRIVATE -Wall -Wextra -Werror)
add_test(NAME prefab_probe COMMAND prefab_probe ${CMAKE_CURRENT_SOURCE_DIR}/assets/prefabs)
# Lighting packs (lighting/README.md): the game's layered room files, merged
# and diffed as pc/tools/lighting_format.py does; the lint on the packs.
add_executable(window_pattern_test tests/window_pattern_test.cpp)
target_include_directories(window_pattern_test PRIVATE src)
target_compile_features(window_pattern_test PRIVATE cxx_std_17)
target_compile_options(window_pattern_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME window_pattern COMMAND window_pattern_test)

# The material layer stack (evaluation and its file) without the game.
add_executable(material_stack_test tests/material_stack_test.cpp src/material_stack.cpp src/material_stack_io.cpp src/png_io.cpp src/light_prefabs.cpp)
target_include_directories(material_stack_test PRIVATE src)
target_compile_features(material_stack_test PRIVATE cxx_std_17)
target_compile_options(material_stack_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME material_stack COMMAND material_stack_test)
# The per-user content root (location, manifest, atomic documents, tree lock) without the game.
add_executable(content_root_test tests/content_root_test.cpp src/content_root.cpp src/light_prefabs.cpp src/lua/sha256.cpp)
target_include_directories(content_root_test PRIVATE src)
target_compile_features(content_root_test PRIVATE cxx_std_17)
target_compile_options(content_root_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME content_root COMMAND content_root_test)
# The data layer engine (merge rules, layers, patchers) without the game.
add_executable(data_layers_test tests/data_layers_test.cpp src/data_layers.cpp src/content_root.cpp src/light_prefabs.cpp src/lua/sha256.cpp)
target_include_directories(data_layers_test PRIVATE src)
target_compile_features(data_layers_test PRIVATE cxx_std_17)
target_compile_options(data_layers_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME data_layers COMMAND data_layers_test)
# The event script codec (catalog-driven instructions, blocks) on synthetic bytes.
add_executable(event_codec_test tests/event_codec_test.cpp src/event_codec.cpp src/event_text.cpp src/light_prefabs.cpp
    src/lua/sha256.cpp)
target_include_directories(event_codec_test PRIVATE src)
target_compile_features(event_codec_test PRIVATE cxx_std_17)
target_compile_options(event_codec_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME event_codec COMMAND event_codec_test ${CMAKE_CURRENT_SOURCE_DIR}/assets/events/opcodes.json)
# The name resolver (vs/<kind>.<name>, plugin namespaces, numeric fallbacks) without the game.
add_executable(data_names_test tests/data_names_test.cpp src/data_names.cpp src/data_layers.cpp src/content_root.cpp
    src/event_codec.cpp src/event_text.cpp src/light_prefabs.cpp src/lua/sha256.cpp)
target_include_directories(data_names_test PRIVATE src)
target_compile_features(data_names_test PRIVATE cxx_std_17)
target_compile_options(data_names_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME data_names COMMAND data_names_test ${CMAKE_CURRENT_SOURCE_DIR}/assets/names/vs)
find_package(Threads REQUIRED)
add_executable(generated_mask_test tests/generated_mask_test.cpp src/generated_mask.cpp
    src/material_stack.cpp src/material_stack_io.cpp src/png_io.cpp src/light_prefabs.cpp)
target_include_directories(generated_mask_test PRIVATE src)
target_compile_features(generated_mask_test PRIVATE cxx_std_17)
target_compile_options(generated_mask_test PRIVATE -Wall -Wextra -Werror -UNDEBUG)
target_link_libraries(generated_mask_test PRIVATE Threads::Threads)
add_test(NAME generated_mask COMMAND generated_mask_test)
add_test(NAME window_pattern_generator COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/window_pattern_test.py)
add_executable(lighting_probe tests/lighting_probe.cpp src/lighting_layers.cpp src/light_prefabs.cpp)
target_include_directories(lighting_probe PRIVATE src)
target_compile_features(lighting_probe PRIVATE cxx_std_17)
target_compile_options(lighting_probe PRIVATE -Wall -Wextra -Werror)
add_test(NAME lighting_layers COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/lighting_layers_test.py
    --probe $<TARGET_FILE:lighting_probe>)
# The fixture catalog (pc/assets/fixtures/catalog.json): the game's reader
# against the tools' (schema, resolved types, canonical file), and the
# generated layer (lint, determinism, up to date when the disc is there).
add_executable(fixture_probe tests/fixture_probe.cpp src/fixture_catalog.cpp src/light_prefabs.cpp)
target_include_directories(fixture_probe PRIVATE src)
target_compile_features(fixture_probe PRIVATE cxx_std_17)
target_compile_options(fixture_probe PRIVATE -Wall -Wextra -Werror)
add_test(NAME fixture_catalog COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixture_catalog_test.py
    --probe $<TARGET_FILE:fixture_probe>)
set_tests_properties(fixture_catalog PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..)
# The editor's selection model and picking math (pc/src/editor_selection.cpp, editor_picking.cpp) without the game.
add_executable(selection_probe tests/selection_probe.cpp src/editor_selection.cpp src/editor_picking.cpp)
target_include_directories(selection_probe PRIVATE src)
target_compile_features(selection_probe PRIVATE cxx_std_17)
target_compile_options(selection_probe PRIVATE -Wall -Wextra -Werror)
add_test(NAME selection_probe COMMAND selection_probe)

# The room's floor grid's last steps (pc/src/floor_grid.c: the ground fog's floor, the room's interior) without the game.
add_executable(floor_grid_probe tests/floor_grid_probe.c src/floor_grid.c)
target_include_directories(floor_grid_probe PRIVATE src)
target_compile_options(floor_grid_probe PRIVATE -Wall -Wextra -Werror)
target_link_libraries(floor_grid_probe PRIVATE m)
add_test(NAME floor_grid_probe COMMAND floor_grid_probe)

# The editor's viewport maths, scale table and light shapes (pc/src/editor_math.cpp,
# editor_transform.cpp, light_shape.h) without the game.
add_executable(editor_tools_probe tests/editor_tools_probe.cpp src/editor_math.cpp src/editor_transform.cpp
    src/editor_picking.cpp src/light_prefabs.cpp)
target_include_directories(editor_tools_probe PRIVATE src)
target_compile_features(editor_tools_probe PRIVATE cxx_std_17)
target_compile_options(editor_tools_probe PRIVATE -Wall -Wextra -Werror)
add_test(NAME editor_tools_probe COMMAND editor_tools_probe)
# The library's entries, filters and thumbnails (pc/src/library_model.cpp,
# library_thumbs.cpp) without the game.
add_executable(library_probe tests/library_probe.cpp src/library_model.cpp src/library_thumbs.cpp src/editor_math.cpp
    src/editor_picking.cpp src/light_prefabs.cpp)
target_include_directories(library_probe PRIVATE src)
target_compile_features(library_probe PRIVATE cxx_std_17)
target_compile_options(library_probe PRIVATE -Wall -Wextra -Werror)
add_test(NAME library_probe COMMAND library_probe ${CMAKE_CURRENT_BINARY_DIR}/library_probe_out)

# The particle system (pc/src/particle_math.h, particle_assets.cpp) without the game.
add_executable(particles_probe tests/particles_probe.cpp src/particle_assets.cpp src/lighting_layers.cpp src/light_prefabs.cpp)
target_include_directories(particles_probe PRIVATE src)
target_compile_features(particles_probe PRIVATE cxx_std_17)
target_compile_options(particles_probe PRIVATE -Wall -Wextra -Werror)
add_test(NAME particles_probe COMMAND particles_probe ${CMAKE_CURRENT_SOURCE_DIR}/assets/emitters)

# Modern menus: the shell's navigation (pc/src/ui/ui_shell.cpp) without the game.
add_executable(ui_shell_probe tests/ui_shell_probe.cpp src/ui/ui_shell.cpp src/ui/ui_shell_state.cpp src/ui/ui_loot.cpp src/ui/ui_workshop.cpp
    src/ui/ui_map.cpp
    src/ui/ui_data.cpp src/ui/data_plan.c src/ui/ui_container.cpp
    src/ui/ui_manual.cpp src/ui/manual_parse.c
    src/ui/ui_score.cpp src/ui/score_nav.c
    src/ui/ui_theme.cpp src/ui/ui_theme_view.cpp src/ui/menu_light.cpp src/ui/ui_tint.cpp src/ui/menu_ext.c
    src/light_prefabs.cpp src/display_confirm.c src/cursor_autohide.c)
target_include_directories(ui_shell_probe PRIVATE src)
target_compile_features(ui_shell_probe PRIVATE cxx_std_17)
target_compile_options(ui_shell_probe PRIVATE -Wall -Wextra -Werror)
add_test(NAME ui_shell_probe COMMAND ui_shell_probe)
# The same under AddressSanitizer / UBSan where the toolchain has them: the
# Quick manual's file parser (manual_parse.c) on truncated page files.
include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_FLAGS "-fsanitize=address,undefined")
set(CMAKE_REQUIRED_LINK_OPTIONS "-fsanitize=address,undefined")
check_cxx_source_compiles("int main() { return 0; }" ROOD_HAVE_ASAN)
unset(CMAKE_REQUIRED_FLAGS)
unset(CMAKE_REQUIRED_LINK_OPTIONS)
if(ROOD_HAVE_ASAN)
    get_target_property(probe_sources ui_shell_probe SOURCES)
    add_executable(ui_shell_probe_asan ${probe_sources})
    target_include_directories(ui_shell_probe_asan PRIVATE src)
    target_compile_features(ui_shell_probe_asan PRIVATE cxx_std_17)
    target_compile_options(ui_shell_probe_asan PRIVATE -Wall -Wextra -Werror -fsanitize=address,undefined
        -fno-sanitize-recover=all)
    target_link_options(ui_shell_probe_asan PRIVATE -fsanitize=address,undefined)
    add_test(NAME ui_shell_probe_asan COMMAND ui_shell_probe_asan)
endif()
add_custom_target(boot
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/build_boot.py --arch 32
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..
    USES_TERMINAL)

add_custom_target(check-boot
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/window_smoke.py
    DEPENDS boot
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..
    USES_TERMINAL)
add_custom_target(battle-probe
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/build_boot.py --arch 32 --battle
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..
    USES_TERMINAL)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # The gamepad mapping only (SDL headers, no SDL library); the builder links
    # the --hardware variant against SDL.
    add_executable(controller_probe tests/controller_probe.c src/boot_controller.c)
    target_include_directories(controller_probe PRIVATE src third_party/SDL3/include)
    target_compile_options(controller_probe PRIVATE -Wall -Wextra -Werror)
    add_test(NAME controller_probe COMMAND controller_probe)
    # Several gamepads open at once (boot_gamepad.c) on SDL virtual joysticks; needs the SDL library.
    find_library(SDL3_LIBRARY SDL3)
    if(SDL3_LIBRARY)
        add_executable(multi_pad_probe tests/multi_pad_probe.c src/boot_gamepad.c src/boot_controller.c)
        target_include_directories(multi_pad_probe PRIVATE src third_party/SDL3/include)
        target_compile_options(multi_pad_probe PRIVATE -Wall -Wextra -Werror)
        target_link_libraries(multi_pad_probe PRIVATE ${SDL3_LIBRARY})
        add_test(NAME multi_pad_probe COMMAND multi_pad_probe)
    endif()
    # Modern menus, System tab: the settings pages (pc/src/ui/ui_settings.cpp)
    # against stubs; once with the game options bridge, once without it and
    # with the later features' hooks.
    foreach(variant IN ITEMS ui_settings_probe ui_settings_probe_hooks)
        add_executable(${variant} tests/ui_settings_probe.cpp tests/ui_settings_stubs.cpp src/ui/ui_settings.cpp
            src/ui/option_pages.cpp src/ui/option_actions.c src/ui/option_style.c src/display_confirm.c src/cursor_autohide.c
            src/ui/ui_tint.cpp src/antialias.c src/camera_stick.c src/game_clock.c src/boot_controller.c)
        target_include_directories(${variant} PRIVATE src tests third_party/SDL3/include)
        target_compile_features(${variant} PRIVATE cxx_std_17)
        target_compile_options(${variant} PRIVATE -Wall -Wextra -Werror)
        target_link_libraries(${variant} PRIVATE m)
        add_test(NAME ${variant} COMMAND ${variant})
        set_tests_properties(${variant} PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..) # (the game clock's data)
    endforeach()
    target_compile_definitions(ui_settings_probe_hooks PRIVATE UI_SETTINGS_PROBE_HOOKS)
    # The Option pages model (pc/src/ui/option_pages.cpp) over the same catalog:
    # the C++ fallback pages against today's System pages, ordering, cycles.
    add_executable(option_pages_probe tests/option_pages_probe.cpp tests/ui_settings_stubs.cpp src/ui/option_pages.cpp
        src/ui/option_actions.c src/ui/ui_settings.cpp src/ui/ui_tint.cpp src/antialias.c src/camera_stick.c src/game_clock.c
        src/boot_controller.c src/ui/option_style.c src/display_confirm.c src/cursor_autohide.c)
    target_include_directories(option_pages_probe PRIVATE src tests third_party/SDL3/include)
    target_compile_features(option_pages_probe PRIVATE cxx_std_17)
    target_compile_options(option_pages_probe PRIVATE -Wall -Wextra -Werror)
    target_link_libraries(option_pages_probe PRIVATE m)
    add_test(NAME option_pages_probe COMMAND option_pages_probe)
    set_tests_properties(option_pages_probe PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..) # (the game clock's data)
endif()

# "Keep these settings?" for risky display changes (display_confirm.c) against a fake clock.
add_executable(display_confirm_probe tests/display_confirm_probe.c src/display_confirm.c)
target_include_directories(display_confirm_probe PRIVATE src)
target_compile_options(display_confirm_probe PRIVATE -Wall -Wextra -Werror)
add_test(NAME display_confirm_probe COMMAND display_confirm_probe)

# When a field's images are shown (present_pace.c) against made displays and machines.
add_executable(present_pace_probe tests/present_pace_probe.c src/present_pace.c)
target_include_directories(present_pace_probe PRIVATE src)
target_compile_options(present_pace_probe PRIVATE -Wall -Wextra -Werror)
target_link_libraries(present_pace_probe PRIVATE m)
add_test(NAME present_pace_probe COMMAND present_pace_probe)

# The classic look's parity gate (classic/classic_parity.c): the walker and comparison on synthetic packets.
add_executable(classic_parity_probe tests/classic_parity_probe.c src/classic/classic_parity.c src/classic/classic_records.c)
target_include_directories(classic_parity_probe PRIVATE src)
target_compile_options(classic_parity_probe PRIVATE -Wall -Wextra -Werror)
add_test(NAME classic_parity_probe COMMAND classic_parity_probe)

# The right-stick camera's logic (camera_stick.c) against a fake game camera.
add_executable(camera_stick_probe tests/camera_stick_probe.c src/camera_stick.c src/game_clock.c)
target_include_directories(camera_stick_probe PRIVATE src)
target_compile_options(camera_stick_probe PRIVATE -Wall -Wextra -Werror)
target_link_libraries(camera_stick_probe PRIVATE m)
add_test(NAME camera_stick_probe COMMAND camera_stick_probe)
set_tests_properties(camera_stick_probe PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..) # (the game clock's data)

# The map screen's right stick and triggers (ui/map_pad.c, Map controls Modern / Original).
add_executable(map_pad_probe tests/map_pad_probe.c src/ui/map_pad.c)
target_include_directories(map_pad_probe PRIVATE src/ui)
target_compile_options(map_pad_probe PRIVATE -Wall -Wextra -Werror)
add_test(NAME map_pad_probe COMMAND map_pad_probe)

# The native Container screen's data operations (ui/container_ops.c, MENUD ported) without the game.
add_executable(container_ops_probe tests/container_ops_probe.c src/ui/container_caps.c src/ui/container_store.c src/ui/container_store_file.c src/ui/container_move.c src/ui/container_ops.c src/ui/name_sort.c)
target_include_directories(container_ops_probe PRIVATE src/ui)
target_compile_definitions(container_ops_probe PRIVATE PC_CONTAINER_OPS_PROBE)
target_compile_options(container_ops_probe PRIVATE -Wall -Wextra -Werror -funsigned-char)
add_test(NAME container_ops_probe COMMAND container_ops_probe)
# The native Data screen's planner (ui/data_plan.c): goals to MENU7 pad presses, exhaustively.
add_executable(data_plan_probe tests/data_plan_probe.c src/ui/data_plan.c)
target_include_directories(data_plan_probe PRIVATE src/ui)
target_compile_options(data_plan_probe PRIVATE -Wall -Wextra -Werror)
add_test(NAME data_plan_probe COMMAND data_plan_probe)

# Fast travel's rules (fast_travel_rules.c): MENU0's tables and packing, cost modes, unlock and guards.
add_executable(fast_travel_probe tests/fast_travel_probe.c src/fast_travel_rules.c)
target_include_directories(fast_travel_probe PRIVATE src)
target_compile_definitions(fast_travel_probe PRIVATE ROOD_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/..")
target_compile_options(fast_travel_probe PRIVATE -Wall -Wextra -Werror)
target_link_libraries(fast_travel_probe PRIVATE m)
add_test(NAME fast_travel_probe COMMAND fast_travel_probe)
# Save safety's rules (save_safe_rules.c): each reason, their order, the room's state.
add_executable(save_safe_probe tests/save_safe_probe.c src/save_safe_rules.c)
target_include_directories(save_safe_probe PRIVATE src)
target_compile_options(save_safe_probe PRIVATE -Wall -Wextra -Werror)
add_test(NAME save_safe_probe COMMAND save_safe_probe)
# The heap's walk by kind (heap_kinds_walk.c): a save's and a load's refusals on made-up heap images.
add_executable(heap_kinds_walk_probe tests/heap_kinds_walk_probe.c src/heap_kinds_walk.c)
target_include_directories(heap_kinds_walk_probe PRIVATE src)
target_compile_options(heap_kinds_walk_probe PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME heap_kinds_walk_probe COMMAND heap_kinds_walk_probe)
# The native Score screen (MENU9): its list cursors, its numbers and the Bestiary's MON.BIN parse.
foreach(probe score_nav score_format mon_parse vs_encode options_nav)
    add_executable(${probe}_probe tests/${probe}_probe.c src/ui/${probe}.c)
    target_include_directories(${probe}_probe PRIVATE src/ui)
    target_compile_options(${probe}_probe PRIVATE -Wall -Wextra -Werror)
    add_test(NAME ${probe}_probe COMMAND ${probe}_probe)
endforeach()
# Round-trip against the real decoder; discard its unrelated rendering code.
add_library(vs_encode_decoder OBJECT src/ui_text.c)
target_include_directories(vs_encode_decoder PRIVATE src third_party/imgui)
target_compile_options(vs_encode_decoder PRIVATE -ffunction-sections -fdata-sections)
target_sources(vs_encode_probe PRIVATE $<TARGET_OBJECTS:vs_encode_decoder>)
target_include_directories(vs_encode_probe PRIVATE src)
target_link_options(vs_encode_probe PRIVATE -Wl,--gc-sections)
target_link_libraries(vs_encode_probe PRIVATE m)

add_custom_target(check-room
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/room_smoke.py
    DEPENDS battle-probe
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..
    USES_TERMINAL)

add_custom_target(check-opening
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/opening_smoke.py
    DEPENDS battle-probe
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..
    USES_TERMINAL)

add_custom_target(check-scene
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/scene_smoke.py
    DEPENDS battle-probe
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..
    USES_TERMINAL)

add_custom_target(check-new-game
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/new_game_smoke.py
    DEPENDS battle-probe
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..
    USES_TERMINAL)

# The extension system (pc/src/lua, pc/docs/Extensions.md): Lua 5.4 (pc/third_party/lua) compiled as
# C++ so its errors are exceptions, with the pattern matcher's budget hook (rood_luauser.h), and the
# runtime without the game (lua_probe).
set(ROOD_LUA_CORE_NAMES lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject lopcodes lparser lstate
    lstring ltable ltm lundump lvm lzio lauxlib lbaselib lcorolib lmathlib lstrlib ltablib lutf8lib)
set(ROOD_LUA_CORE)
foreach(name IN LISTS ROOD_LUA_CORE_NAMES)
    list(APPEND ROOD_LUA_CORE third_party/lua/src/${name}.c)
endforeach()
set_source_files_properties(${ROOD_LUA_CORE} PROPERTIES LANGUAGE CXX)
add_library(rood_lua STATIC ${ROOD_LUA_CORE})
target_include_directories(rood_lua PUBLIC third_party/lua/src)
target_compile_features(rood_lua PUBLIC cxx_std_17)
target_compile_definitions(rood_lua PRIVATE ROOD_LUA_CORE)
target_compile_options(rood_lua PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/src/lua/rood_luauser.h)
set(ROOD_LUA_RUNTIME src/lua/lua_limits.cpp src/lua/lua_value.cpp src/lua/lua_runtime.cpp src/lua/lua_sandbox.cpp
    src/lua/lua_api_core.cpp src/light_prefabs.cpp src/lua/lua_events.cpp
    src/lua/lua_registry.cpp src/lua/lua_files.cpp src/lua/sha256.cpp
    src/lua/lua_plugins.cpp src/lua/lua_caps.cpp src/lua/lua_storage.cpp
    src/lua/lua_test.cpp src/lua/lua_rpc.cpp src/lua/lua_api_table.cpp src/lua/lua_view.cpp src/lua/lua_pipeline.cpp src/lua/lua_api_hud.cpp src/lua/lua_api_game.cpp src/lua/lua_api_battle.cpp src/lua/lua_api_follow_camera.cpp src/lua/lua_api_effects.cpp src/lua/lua_api_menu_ext.cpp src/lua/lua_api_plugins.cpp src/lua/lua_api_player.cpp src/lua/lua_bench.cpp src/lua/lua_repl.cpp
    src/lua/lua_api_photo.cpp src/lua/lua_photo_camera.cpp src/lua/lua_photo_post.cpp src/lua/lua_photo_ui.cpp
    src/lua/lua_photo_capture.cpp src/lua/lua_photo_input.cpp
    src/hud/hud_elements.cpp src/hud/ui_look.cpp src/game_clock.c)
find_package(Threads REQUIRED)
add_executable(lua_probe tests/lua_probe.cpp ${ROOD_LUA_RUNTIME} src/ui/vs_encode.c)
target_include_directories(lua_probe PRIVATE src src/lua)
target_link_libraries(lua_probe PRIVATE rood_lua Threads::Threads)
target_compile_options(lua_probe PRIVATE -Wall -Wextra -Werror)
add_test(NAME lua_probe COMMAND lua_probe ${CMAKE_CURRENT_BINARY_DIR}/lua_probe_scratch)
set_tests_properties(lua_probe PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..) # (the game clock's data)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # rood.menu (lua_api_menu.cpp) over the real settings catalog and Option page model: the
    # shipped rood.options plugin against the C++ fallback, validation, actions, hot reload.
    add_executable(lua_menu_probe tests/lua_menu_probe.cpp ${ROOD_LUA_RUNTIME} src/lua/lua_api_menu.cpp
        src/ui/vs_encode.c src/ui/option_pages.cpp src/ui/option_actions.c src/ui/ui_settings.cpp
        src/ui/option_style.c src/display_confirm.c src/cursor_autohide.c
        tests/ui_settings_stubs.cpp src/ui/ui_tint.cpp src/antialias.c src/camera_stick.c src/boot_controller.c)
    target_include_directories(lua_menu_probe PRIVATE src src/lua tests third_party/SDL3/include)
    target_link_libraries(lua_menu_probe PRIVATE rood_lua Threads::Threads m)
    target_compile_options(lua_menu_probe PRIVATE -Wall -Wextra -Werror)
    add_test(NAME lua_menu_probe COMMAND lua_menu_probe ${CMAKE_CURRENT_BINARY_DIR}/lua_menu_probe_scratch
        ${CMAKE_CURRENT_SOURCE_DIR}/plugins)
    set_tests_properties(lua_menu_probe PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..) # (the game clock's data)
endif()

# TEMPORARY: the GTE value functions against the old register interface
# (pc/tests/gte_value_probe.c). Delete with the old state machine.
add_executable(gte_value_probe tests/gte_value_probe.c third_party/psycross/src/psx/INLINE_C.C
    src/gte_value.cpp src/view.c third_party/psycross/src/gte/PsyX_GTE.cpp)
set_source_files_properties(third_party/psycross/src/psx/INLINE_C.C PROPERTIES LANGUAGE C COMPILE_FLAGS "-x c")
# (As the game build compiles it: the C math.h, since the C++ one pulls in sys/types.h.)
set_source_files_properties(third_party/psycross/src/gte/PsyX_GTE.cpp PROPERTIES COMPILE_OPTIONS "-nostdinc++")
target_include_directories(gte_value_probe PRIVATE src third_party/psycross/include third_party/psycross/include/psx)
target_compile_definitions(gte_value_probe PRIVATE ROOD_PC_LP64 USE_PGXP=0 USE_EXTENDED_PRIM_POINTERS=0)
target_compile_options(gte_value_probe PRIVATE -fno-strict-aliasing -funsigned-char)
add_test(NAME gte_value_probe COMMAND gte_value_probe)
