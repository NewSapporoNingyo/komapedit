cmake_minimum_required(VERSION 3.20)
project(kobushi_maploader LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "komapedit requires Windows")
endif()
enable_language(RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(KOMAPEDIT_DEBUG_BUILD OFF)
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(KOMAPEDIT_DEBUG_BUILD ON)
    include(CTest)
endif()

option(KOMAPEDIT_STRICT_WARNINGS
    "Treat high-value warnings in komapedit-owned targets as errors"
    OFF
)

function(komapedit_enable_strict_warnings target)
    if(NOT KOMAPEDIT_STRICT_WARNINGS)
        return()
    endif()
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX)
    elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_options(${target} PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -Wformat=2
            -Wduplicated-cond
            -Wduplicated-branches
            -Wlogical-op
            -Wnull-dereference
            -Wshadow=local
            -Wredundant-decls
            -Werror
        )
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(${target} PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -Wformat=2
            -Wshadow
            -Werror
        )
    endif()
endfunction()

set(KOMAPEDIT_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
set(KOMAPEDIT_DLL_OUTPUT_DIRECTORY "${KOMAPEDIT_RUNTIME_OUTPUT_DIRECTORY}/bin")
set(KOMAPEDIT_SETTINGS_OUTPUT_DIRECTORY "${KOMAPEDIT_RUNTIME_OUTPUT_DIRECTORY}/settings")
file(MAKE_DIRECTORY
    "${KOMAPEDIT_DLL_OUTPUT_DIRECTORY}"
    "${KOMAPEDIT_SETTINGS_OUTPUT_DIRECTORY}"
)

add_library(kme_text_decoder STATIC
    src/maploader/text_decoder.cpp
)
target_compile_features(kme_text_decoder PRIVATE cxx_std_17)
target_include_directories(kme_text_decoder PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/maploader
)
set_target_properties(kme_text_decoder PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(kme_text_decoder PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

add_library(kme_own_track_geometry STATIC
    src/shared/own_track_geometry.cpp
    src/shared/other_track_geometry.cpp)
target_compile_features(kme_own_track_geometry PRIVATE cxx_std_17)
target_include_directories(kme_own_track_geometry PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/shared)
set_target_properties(kme_own_track_geometry PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(maploader SHARED
    src/maploader/maploader.cpp
    src/maploader/maploader_core.cpp
    src/maploader/maploader_parser.cpp
    src/maploader/maploader_geometry.cpp
    src/maploader/maploader_identity.cpp
    src/maploader/maploader_snapshot.cpp
    src/maploader/maploader_semantic.cpp
    src/maploader/maploader_edits.cpp
    src/maploader/scenario_route.cpp
    src/maploader/diagnostics.cpp
    src/maploader/c_api.cpp
)

target_compile_features(maploader PRIVATE cxx_std_17)
target_compile_definitions(maploader PRIVATE NOMINMAX)
target_include_directories(maploader PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(maploader PRIVATE kme_text_decoder kme_own_track_geometry)

if(MINGW)
    target_link_libraries(maploader PRIVATE ole32)
endif()

set_target_properties(maploader PROPERTIES
    OUTPUT_NAME "maploader"
    PREFIX ""
    RUNTIME_OUTPUT_DIRECTORY "${KOMAPEDIT_DLL_OUTPUT_DIRECTORY}"
    LIBRARY_OUTPUT_DIRECTORY "${KOMAPEDIT_DLL_OUTPUT_DIRECTORY}"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)

if(KOMAPEDIT_DEBUG_BUILD AND BUILD_TESTING)
    add_executable(multilanguage_tests
        src/main_window/tests/multilanguage_tests.cpp
    )
    target_compile_features(multilanguage_tests PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options(multilanguage_tests PRIVATE /utf-8)
    endif()
    target_include_directories(multilanguage_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    add_test(NAME multilanguage_contract
        COMMAND $<TARGET_FILE:multilanguage_tests>
    )

    add_executable(typed_snapshot_tests
        src/maploader/tests/typed_snapshot_tests.cpp
    )
    target_compile_features(typed_snapshot_tests PRIVATE cxx_std_17)
    target_include_directories(typed_snapshot_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_link_libraries(typed_snapshot_tests PRIVATE maploader)
    set_target_properties(typed_snapshot_tests PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${KOMAPEDIT_DLL_OUTPUT_DIRECTORY}"
    )
    add_test(NAME typed_snapshot_contract
        COMMAND $<TARGET_FILE:typed_snapshot_tests> snapshot
    )
    add_test(NAME maploader_gradient_projection_contract
        COMMAND $<TARGET_FILE:typed_snapshot_tests> geometry
    )
    add_test(NAME typed_edit_contract
        COMMAND $<TARGET_FILE:typed_snapshot_tests> edit
    )
    add_test(NAME maploader_diagnostics_contract
        COMMAND $<TARGET_FILE:typed_snapshot_tests> diagnostics
                ${CMAKE_CURRENT_SOURCE_DIR}/tests
    )

    add_executable(canvas3d_camera_tests
        src/canvas3d/tests/canvas3d_camera_tests.cpp
        src/canvas3d/scene_track_sampling.cpp
    )
    target_compile_features(canvas3d_camera_tests PRIVATE cxx_std_17)
    target_include_directories(canvas3d_camera_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src/canvas3d
        ${CMAKE_CURRENT_SOURCE_DIR}/src/main_window
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui
    )
    add_test(NAME canvas3d_camera_contract
        COMMAND $<TARGET_FILE:canvas3d_camera_tests>
    )

    add_executable(route_value_sampling_tests
        src/main_window/tests/route_value_sampling_tests.cpp
        src/main_window/route_value_sampling.cpp
        src/canvas3d/scene_route_overlay.cpp
        src/canvas3d/scene_fog.cpp
        src/canvas3d/tests/scene_fog_tests.cpp
    )
    target_compile_features(route_value_sampling_tests PRIVATE cxx_std_17)
    target_include_directories(route_value_sampling_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src/canvas3d
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui
    )
    target_link_libraries(route_value_sampling_tests PRIVATE d3dcompiler)
    add_test(NAME route_value_sampling_contract
        COMMAND $<TARGET_FILE:route_value_sampling_tests>
    )
endif()

find_package(assimp CONFIG REQUIRED)
find_package(CLI11 CONFIG REQUIRED)
get_target_property(KOMAPEDIT_CLI11_LIBRARY_TYPE CLI11::CLI11 TYPE)
if(NOT KOMAPEDIT_CLI11_LIBRARY_TYPE STREQUAL "STATIC_LIBRARY")
    message(FATAL_ERROR "komapedit requires a static CLI11 package")
endif()

if(MINGW)
    set(KOMAPEDIT_SCREEN_GRAB_TRIPLET x64-mingw-static)
else()
    set(KOMAPEDIT_SCREEN_GRAB_TRIPLET x64-windows-static-md)
endif()
set(KOMAPEDIT_SCREEN_GRAB_PREFIX "${VCPKG_INSTALLED_DIR}/${KOMAPEDIT_SCREEN_GRAB_TRIPLET}")
find_package(directxmath CONFIG REQUIRED PATHS "${KOMAPEDIT_SCREEN_GRAB_PREFIX}" NO_DEFAULT_PATH)
find_package(directxtk CONFIG REQUIRED PATHS "${KOMAPEDIT_SCREEN_GRAB_PREFIX}" NO_DEFAULT_PATH)
get_target_property(KOMAPEDIT_SCREEN_GRAB_LIBRARY_TYPE Microsoft::DirectXTK TYPE)
if(NOT KOMAPEDIT_SCREEN_GRAB_LIBRARY_TYPE STREQUAL "STATIC_LIBRARY")
    message(FATAL_ERROR "komapedit requires a static DirectXTK package")
endif()

add_library(model_loader SHARED
    src/model_loader/model_loader.cpp
)

target_compile_features(model_loader PRIVATE cxx_std_17)
target_include_directories(model_loader PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_compile_definitions(model_loader PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)
target_link_libraries(model_loader PRIVATE assimp::assimp kme_text_decoder)
set_target_properties(model_loader PROPERTIES
    OUTPUT_NAME "model_loader"
    PREFIX ""
    RUNTIME_OUTPUT_DIRECTORY "${KOMAPEDIT_DLL_OUTPUT_DIRECTORY}"
    LIBRARY_OUTPUT_DIRECTORY "${KOMAPEDIT_DLL_OUTPUT_DIRECTORY}"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)
set(KOMAPEDIT_MODEL_RUNTIME_DLL_DIR "")
if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        set(KOMAPEDIT_MODEL_RUNTIME_DLL_DIR "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/debug/bin")
    else()
        set(KOMAPEDIT_MODEL_RUNTIME_DLL_DIR "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
    endif()
elseif(CMAKE_PREFIX_PATH)
    foreach(prefix IN LISTS CMAKE_PREFIX_PATH)
        if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND EXISTS "${prefix}/debug/bin")
            set(KOMAPEDIT_MODEL_RUNTIME_DLL_DIR "${prefix}/debug/bin")
            break()
        elseif(EXISTS "${prefix}/bin")
            set(KOMAPEDIT_MODEL_RUNTIME_DLL_DIR "${prefix}/bin")
            break()
        endif()
    endforeach()
endif()

if(KOMAPEDIT_MODEL_RUNTIME_DLL_DIR AND EXISTS "${KOMAPEDIT_MODEL_RUNTIME_DLL_DIR}")
    file(GLOB KOMAPEDIT_MODEL_RUNTIME_DLLS "${KOMAPEDIT_MODEL_RUNTIME_DLL_DIR}/*.dll")
    if(KOMAPEDIT_MODEL_RUNTIME_DLLS)
        add_custom_command(TARGET model_loader POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${KOMAPEDIT_MODEL_RUNTIME_DLLS}
                $<TARGET_FILE_DIR:model_loader>
            COMMAND_EXPAND_LISTS
        )
    endif()
elseif(CMAKE_VERSION VERSION_GREATER_EQUAL "3.21")
    add_custom_command(TARGET model_loader POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:model_loader>
            $<TARGET_FILE_DIR:model_loader>
        COMMAND_EXPAND_LISTS
    )
endif()

set(IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")
set(IMPLOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/implot")

add_library(imgui STATIC
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
    ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp
    ${IMGUI_DIR}/misc/cpp/imgui_stdlib.cpp
)
target_include_directories(imgui PUBLIC
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
    ${IMGUI_DIR}/misc/cpp
)
target_compile_definitions(imgui PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

add_library(implot STATIC
    ${IMPLOT_DIR}/implot.cpp
    ${IMPLOT_DIR}/implot_items.cpp
)
target_include_directories(implot PUBLIC ${IMPLOT_DIR})
target_link_libraries(implot PUBLIC imgui)

set(komapedit_git_header "${CMAKE_CURRENT_BINARY_DIR}/komapedit_git_build_info.h")
add_custom_target(komapedit_git_build_info
    COMMAND "${CMAKE_COMMAND}"
        "-DKOMAPEDIT_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
        "-DKOMAPEDIT_GIT_HEADER=${komapedit_git_header}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/GenerateGitBuildInfo.cmake"
    BYPRODUCTS "${komapedit_git_header}"
    COMMENT "Checking komapedit Git build information"
    VERBATIM
)
set_source_files_properties(src/main_window/version.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}"
    OBJECT_DEPENDS "${komapedit_git_header}"
)

add_executable(komapedit
    src/main_window/gui_kme.cpp
    src/main_window/win32_dx11_bootstrap.cpp
    src/main_window/cli_console.cpp
    src/main_window/cli_commands.cpp
    src/main_window/cli_session.cpp
    src/main_window/cli_map.cpp
    src/main_window/scenario_draft.cpp
    src/main_window/gui_common_utils.cpp
    src/main_window/background_image.cpp
    src/main_window/toolbar_icons.cpp
    src/main_window/map_snapshot_hydration.cpp
    src/main_window/map_load_pipeline.cpp
    src/main_window/edit_ledger.cpp
    src/main_window/other_track_edit.cpp
    src/main_window/map_edit_queue.cpp
    src/main_window/distance_resolution_workflow.cpp
    src/main_window/element_inspector_data.cpp
    src/main_window/element_inspector_render.cpp
    src/main_window/editable_list_drafts.cpp
    src/main_window/creator_messages.cpp
    src/main_window/new_element_wizard.cpp
    src/main_window/new_project.cpp
    src/main_window/app_dialogs.cpp
    src/main_window/canvas_export.cpp
    src/main_window/version.cpp
    src/main_window/ui_elements.cpp
    src/main_window/scene_preview_lifecycle.cpp
    src/main_window/app_settings.cpp
    src/main_window/runtime_paths.cpp
    src/main_window/maploader_runtime.cpp
    src/main_window/file_structure_diagram.cpp
    src/main_window/text_preview.cpp
    src/main_window/touch_input.cpp
    src/main_window/map_marker_visuals.cpp
    src/main_window/route_value_sampling.cpp
    src/canvas2d/canvas2D.cpp
    src/canvas2d/canvas2d_alignment.cpp
    src/canvas2d/canvas2d_background.cpp
    src/canvas2d/canvas2d_interaction.cpp
    src/canvas2d/canvas2d_marker_cache.cpp
    src/canvas2d/canvas2d_primitives.cpp
    src/canvas2d/canvas2d_view_state.cpp
    src/canvas2d/profile_plots.cpp
    src/canvas3d/canvas3D.cpp
    src/canvas3d/canvas3d_scene_data.cpp
    src/canvas3d/canvas3d_scene_lifecycle.cpp
    src/canvas3d/canvas3d_model_loader.cpp
    src/canvas3d/canvas3d_put_between.cpp
    src/canvas3d/canvas3d_model_preview.cpp
    src/canvas3d/canvas3d_d3d_resources.cpp
    src/canvas3d/canvas3d_scene_geometry.cpp
    src/canvas3d/canvas3d_scene_markers.cpp
    src/canvas3d/canvas3d_scene_camera.cpp
    src/canvas3d/canvas3d_scene_edit.cpp
    src/canvas3d/canvas3d_scene_gizmo.cpp
    src/canvas3d/canvas3d_scene_render.cpp
    src/canvas3d/canvas3d_scene_ui.cpp
    src/canvas3d/scene_route_overlay.cpp
    src/canvas3d/scene_fog.cpp
    src/canvas3d/scene_track_sampling.cpp
    src/table/datatable.cpp
    src/table/datatable_cache.cpp
    src/table/datatable_effect_tables.cpp
    src/table/datatable_find.cpp
    src/table/datatable_resource_lists.cpp
    src/table/datatable_route_tables.cpp
    src/table/datatable_scenario.cpp
    src/table/table_navigation.cpp
)
if(KOMAPEDIT_DEBUG_BUILD)
    target_sources(komapedit PRIVATE
        src/main_window/debug_headless.cpp
        src/main_window/cli_debug.cpp
        src/main_window/canvas_export_validation.cpp
        src/main_window/plan_alignment_validation.cpp
        src/main_window/other_track_edit_validation.cpp
        src/main_window/headless_entrypoints.cpp
        src/main_window/creator_message_validation.cpp
        src/main_window/headless_pretrain.cpp
        src/main_window/legacy_fog_edit_validation.cpp
        src/main_window/signal_aspect_columns_validation.cpp
        src/main_window/edit_benchmark.cpp
        src/canvas3d/tests/scene_render_contract.cpp
        src/canvas3d/tests/scene_loader_contract.cpp
        src/table/datatable_benchmark.cpp
    )
endif()
add_dependencies(komapedit maploader model_loader komapedit_git_build_info)
set_target_properties(komapedit PROPERTIES
    WIN32_EXECUTABLE TRUE
    RUNTIME_OUTPUT_DIRECTORY "${KOMAPEDIT_RUNTIME_OUTPUT_DIRECTORY}"
)
set(komapedit_toolbar_pngs)
foreach(icon IN ITEMS
        move measure select mileage-select translate rotate edit apply
        open reload reload-geometry add-map-element save undo redo revert
        grid-fixed grid-movable grid-none clear copy find find-unused
        model-list background-color reload-scene-models close)
    foreach(size IN ITEMS 16 20 24 28 32 40 48 64 80)
        list(APPEND komapedit_toolbar_pngs "${CMAKE_CURRENT_SOURCE_DIR}/icons/toolbar/${icon}-${size}.png")
    endforeach()
endforeach()
set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/komapedit.rc"
    APPEND PROPERTY OBJECT_DEPENDS "${komapedit_toolbar_pngs}")
target_sources(komapedit PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/komapedit.rc
)
target_include_directories(komapedit PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/main_window
)
target_compile_definitions(komapedit PRIVATE
    MAPLOADER_RUNTIME_DISPATCH
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)
if(MSVC)
    target_compile_options(komapedit PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
    target_link_options(komapedit PRIVATE /ENTRY:mainCRTStartup)
endif()
target_link_libraries(komapedit PRIVATE
    kme_text_decoder
    kme_own_track_geometry
    implot
    imgui
    CLI11::CLI11
    Microsoft::DirectXTK
    d3d11
    dxgi
    d3dcompiler
    dwmapi
    ole32
    uuid
    windowscodecs
    comdlg32
    shell32
    gdi32
)

add_executable(kme-cli
    src/main_window/cli_launcher.cpp
    src/main_window/runtime_paths.cpp
)
add_dependencies(kme-cli komapedit)
set_target_properties(kme-cli PROPERTIES
    WIN32_EXECUTABLE FALSE
    RUNTIME_OUTPUT_DIRECTORY "${KOMAPEDIT_RUNTIME_OUTPUT_DIRECTORY}"
)
target_compile_definitions(kme-cli PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)

foreach(komapedit_owned_target IN ITEMS
        kme_text_decoder
        kme_own_track_geometry
        maploader
        model_loader
        typed_snapshot_tests
        multilanguage_tests
        canvas3d_camera_tests
        route_value_sampling_tests
        komapedit
        kme-cli)
    if(TARGET ${komapedit_owned_target})
        komapedit_enable_strict_warnings(${komapedit_owned_target})
    endif()
endforeach()
