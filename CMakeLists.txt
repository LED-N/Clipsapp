cmake_minimum_required(VERSION 3.22)
project(Clipsapp VERSION 1.0.0 LANGUAGES CXX)

# The GitHub repository whose releases the published application follows for its updates,
# written "owner/name". Left empty, the application never looks for updates.
set(CLIPSAPP_UPDATE_REPOSITORY "LED-N/Clipsapp")

# Clipsapp Lab: the trial copy, with what is being tried before Clipsapp has it. It has its own name
# and its own settings, lives beside Clipsapp, and never looks for updates (cmake --preset windows-lab).
option(CLIPSAPP_LAB "Build Clipsapp Lab, the trial copy kept apart from Clipsapp" OFF)
if(CLIPSAPP_LAB)
    set(CLIPSAPP_UPDATE_REPOSITORY "")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Concurrent Network Quick Qml ShaderTools)
qt_standard_project_setup()

add_library(clipsapp_core STATIC
    src/core/i18n.cpp src/core/i18n.h
    src/core/config.cpp src/core/config.h
    src/core/config_store.cpp src/core/config_store.h
    src/core/clip_library.cpp src/core/clip_library.h
    src/core/replay_buffer.cpp src/core/replay_buffer.h
    src/core/audio_routing.cpp src/core/audio_routing.h
    src/core/game_identity.cpp src/core/game_identity.h
    src/core/update.cpp src/core/update.h
    src/core/install_package.cpp src/core/install_package.h
    src/platform/install.cpp src/platform/install.h
    src/core/track_mix.cpp src/core/track_mix.h
    src/core/auto_replay.cpp src/core/auto_replay.h
    src/core/capture_pace.cpp src/core/capture_pace.h
    src/core/diagnostic.cpp src/core/diagnostic.h
    src/platform/system_load.cpp src/platform/system_load.h
    src/platform/perf_meter.cpp src/platform/perf_meter.h
    src/core/app_log.cpp src/core/app_log.h
    src/core/variant.cpp src/core/variant.h
    src/platform/game_detection.cpp src/platform/game_detection.h
    src/platform/start_menu.cpp src/platform/start_menu.h
    src/platform/login_start.cpp src/platform/login_start.h
    src/platform/folder_watch.cpp src/platform/folder_watch.h
    src/platform/crash_report.cpp src/platform/crash_report.h
    src/platform/uninstall.cpp src/platform/uninstall.h
    src/media/clip_edit.cpp src/media/clip_edit.h
)
qt_add_resources(clipsapp_core "studio_languages" PREFIX "/i18n" BASE src/i18n
    FILES src/i18n/shell.en.json src/i18n/native.en.json src/i18n/qml.en.json)
target_include_directories(clipsapp_core PUBLIC src)
target_link_libraries(clipsapp_core PUBLIC Qt6::Core)
if(CLIPSAPP_LAB)
    target_compile_definitions(clipsapp_core PRIVATE CLIPSAPP_LAB=1)
endif()
if(WIN32)
    target_compile_definitions(clipsapp_core PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_sources(clipsapp_core PRIVATE src/platform/windows_monitors.cpp src/platform/windows_monitors.h src/platform/windows_process.cpp src/platform/windows_process.h src/platform/windows_com.h)
    target_link_libraries(clipsapp_core PRIVATE user32 version dbghelp ole32 shell32 uuid pdh psapi)
endif()

if(WIN32)
    set(CLIPSAPP_PLATFORM_SOURCE src/platform/windows_catalog.cpp src/platform/windows_audio.cpp src/platform/windows_audio.h src/platform/windows_video.cpp src/platform/windows_video.h src/platform/windows_duplication.cpp src/platform/windows_duplication.h src/capture/windows_capture.cpp src/capture/audio_stream.cpp src/capture/audio_stream.h src/platform/replay_disk.cpp src/platform/replay_disk.h)
    set(CLIPSAPP_FFMPEG_ROOT "${CMAKE_SOURCE_DIR}/.tools/ffmpeg/ffmpeg-n9.0.2-24-gfd5d616c29-win64-lgpl-shared-9.0" CACHE PATH "FFmpeg shared SDK")
    foreach(component avcodec avformat avutil swresample swscale avfilter)
        find_library(CLIPSAPP_${component} NAMES ${component} PATHS "${CLIPSAPP_FFMPEG_ROOT}/lib" NO_DEFAULT_PATH REQUIRED)
    endforeach()
    add_library(clipsapp_media INTERFACE)
    target_include_directories(clipsapp_media INTERFACE "${CLIPSAPP_FFMPEG_ROOT}/include")
    target_link_libraries(clipsapp_media INTERFACE ${CLIPSAPP_avcodec} ${CLIPSAPP_avformat} ${CLIPSAPP_avutil} ${CLIPSAPP_swresample} ${CLIPSAPP_swscale} ${CLIPSAPP_avfilter} d3d11 runtimeobject)
    set(CLIPSAPP_AUDIO_OUTPUT src/platform/windows_audio_output.cpp)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(CLIPSAPP_PLATFORM_SOURCE src/platform/linux_catalog.cpp)
    set(CLIPSAPP_AUDIO_OUTPUT src/platform/linux_audio_output.cpp)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavcodec libavformat libavutil libswresample libswscale libavfilter)
    add_library(clipsapp_media INTERFACE)
    target_link_libraries(clipsapp_media INTERFACE PkgConfig::FFMPEG)
else()
    message(FATAL_ERROR "Clipsapp targets Windows and Linux.")
endif()

add_library(clipsapp_editor STATIC
    src/media/clip_reader.cpp src/media/clip_reader.h
    src/media/clip_player.cpp src/media/clip_player.h
    src/media/audio_tempo.cpp src/media/audio_tempo.h
    src/media/clip_exporter.cpp src/media/clip_exporter.h
    src/media/clip_compressor.cpp src/media/clip_compressor.h
    src/media/ffmpeg_process.cpp src/media/ffmpeg_process.h
    src/media/track_denoise.cpp src/media/track_denoise.h
    src/media/clip_analysis.cpp src/media/clip_analysis.h
    src/media/gpu_video.cpp src/media/gpu_video.h
    src/media/gpu_preview.cpp src/media/gpu_preview.h
    src/media/audio_output.h ${CLIPSAPP_AUDIO_OUTPUT}
    src/platform/fine_wait.h
    src/platform/system_info.cpp src/platform/system_info.h
)
target_link_libraries(clipsapp_editor PUBLIC clipsapp_core Qt6::Gui Qt6::Concurrent PRIVATE clipsapp_media)
if(WIN32)
    target_compile_definitions(clipsapp_editor PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(clipsapp_editor PRIVATE ole32 oleaut32 shell32 dwmapi uuid mmdevapi winmm d3d11 dxgi dxguid powrprof)
endif()

# The capture: the replay engine, and what records the screen and the sound on this system.
# Built once, for the application and for the tests and probes that capture.
add_library(clipsapp_capture STATIC src/capture/replay_engine.cpp src/capture/replay_engine.h src/platform/source_catalog.h ${CLIPSAPP_PLATFORM_SOURCE})
target_sources(clipsapp_capture PRIVATE src/capture/history.cpp src/capture/history.h)
target_link_libraries(clipsapp_capture PUBLIC clipsapp_core Qt6::Gui Qt6::Concurrent PRIVATE clipsapp_media)
if(WIN32)
    target_compile_definitions(clipsapp_capture PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(clipsapp_capture PRIVATE ole32 uuid user32 gdi32 mmdevapi dxgi dwmapi)
endif()

# Only shared services are linked into Studio. Keep the old widget screens
# in a separate test library so their combined MOC object cannot pull them
# into the Quick executable.
add_library(clipsapp_services STATIC
    src/ui/diagnostic_report.cpp src/ui/diagnostic_report.h
    src/ui/theme.cpp src/ui/theme.h
    src/ui/thumbnail_cache.cpp src/ui/thumbnail_cache.h
    src/ui/discord_batch.cpp src/ui/discord_batch.h
    src/ui/compress_batch.cpp src/ui/compress_batch.h
    src/ui/update_service.cpp src/ui/update_service.h
    src/ui/clip_feedback.cpp src/ui/clip_feedback.h
    src/platform/global_hotkey.cpp src/platform/global_hotkey.h
    src/platform/gamepad.cpp src/platform/gamepad.h
    src/platform/steam_pad.cpp src/platform/steam_pad.h
    src/ui/release_notes.cpp src/ui/release_notes.h
    src/ui/image_tools.cpp src/ui/image_tools.h
    src/ui/file_drag.cpp src/ui/file_drag.h
)
file(GLOB_RECURSE PANORAMA_RES CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" resources/panorama05/*.jpg resources/panorama05/*.png resources/panorama05/*.json resources/panorama05/*.wav)
qt_add_resources(clipsapp_services "panorama" PREFIX "/" BASE resources/panorama05 FILES ${PANORAMA_RES})
if(WIN32)
    target_link_libraries(clipsapp_services PRIVATE xinput9_1_0 dinput8 dxguid hid)
endif()
target_link_libraries(clipsapp_services PUBLIC clipsapp_capture clipsapp_editor Qt6::Widgets Qt6::Concurrent Qt6::Network PRIVATE clipsapp_media)
target_compile_definitions(clipsapp_services PRIVATE CLIPSAPP_VERSION="${PROJECT_VERSION}")
if(WIN32)
    target_compile_definitions(clipsapp_services PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(clipsapp_services PRIVATE ole32 uuid user32 mmdevapi winmm)
endif()

add_library(clipsapp_app STATIC EXCLUDE_FROM_ALL
    src/ui/main_window.cpp src/ui/main_window.h
    src/ui/theme_editor.cpp src/ui/theme_editor.h
    src/ui/panorama.cpp src/ui/panorama.h
    src/ui/widgets.cpp src/ui/widgets.h
    src/ui/replay_strip.cpp src/ui/replay_strip.h
    src/ui/clip_list.cpp src/ui/clip_list.h
    src/ui/library_page.cpp src/ui/library_page.h
    src/ui/region_capture.cpp src/ui/region_capture.h
    src/ui/review_pane.cpp src/ui/review_pane.h
    src/ui/compressor_page.cpp src/ui/compressor_page.h
    src/ui/settings_page.cpp src/ui/settings_page.h
    src/ui/source_dialog.cpp src/ui/source_dialog.h
    src/ui/onboarding_page.cpp src/ui/onboarding_page.h
    src/ui/compressor_dialog.cpp src/ui/compressor_dialog.h
    src/ui/delete_prompt.cpp src/ui/delete_prompt.h
    src/ui/quality_tiles.cpp src/ui/quality_tiles.h
    src/ui/clip_editor.cpp src/ui/clip_editor.h
    src/ui/screenshot_editor.cpp src/ui/screenshot_editor.h
    src/ui/image_viewer.cpp src/ui/image_viewer.h
    src/ui/whats_new.cpp src/ui/whats_new.h
    src/ui/image_markup.cpp src/ui/image_markup.h
    src/ui/clip_viewer.cpp src/ui/clip_viewer.h
    src/ui/layout_keys.cpp src/ui/layout_keys.h
    src/ui/video_canvas.cpp src/ui/video_canvas.h
    src/ui/video_surface.cpp src/ui/video_surface.h
    src/ui/clip_timeline.cpp src/ui/clip_timeline.h
)
target_link_libraries(clipsapp_app PUBLIC clipsapp_services PRIVATE clipsapp_media)
target_compile_definitions(clipsapp_app PRIVATE CLIPSAPP_VERSION="${PROJECT_VERSION}")
if(WIN32)
    target_compile_definitions(clipsapp_app PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(clipsapp_app PRIVATE ole32 uuid user32 mmdevapi winmm)
endif()

# The installed UI is a native Qt Quick scene. The Widgets tests still exercise the
# earlier editing workflows and the shared media, notification and file services.
file(GLOB STUDIO_SOURCES CONFIGURE_DEPENDS src/quick/*.cpp src/quick/*.h)
file(GLOB STUDIO_QML CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" src/quick/qml/*.qml src/quick/qml/*.js)
add_library(clipsapp_quick STATIC ${STUDIO_SOURCES})
target_link_libraries(clipsapp_quick PUBLIC clipsapp_services Qt6::Quick Qt6::Qml PRIVATE clipsapp_media)
target_compile_definitions(clipsapp_quick PRIVATE CLIPSAPP_VERSION="${PROJECT_VERSION}" NOMINMAX WIN32_LEAN_AND_MEAN)
# Compile the module at build time. The shared scene context (studio, deck,
# palette, etc.) is dynamic, so keep its bindings in precompiled QML bytecode.
foreach(qml_file IN LISTS STUDIO_QML)
    get_filename_component(qml_name "${qml_file}" NAME)
    set_source_files_properties("${qml_file}" PROPERTIES QT_RESOURCE_ALIAS "${qml_name}")
endforeach()
set_target_properties(clipsapp_quick PROPERTIES QT_QMLCACHEGEN_ARGUMENTS "--only-bytecode")
qt_add_qml_module(clipsapp_quick URI Studio VERSION 1.0 RESOURCE_PREFIX "/"
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/Studio"
    NO_PLUGIN NO_GENERATE_QMLTYPES
    QML_FILES ${STUDIO_QML})
qt_add_shaders(clipsapp_quick "studio_shaders" PREFIX "/Studio" BASE src/quick/shaders
    FILES src/quick/shaders/round.frag src/quick/shaders/reveal.frag)
qt_add_executable(clipsapp src/main.cpp)
target_link_libraries(clipsapp PRIVATE clipsapp_quick)
# The journal of the versions travels inside the program: shown after an update, and from the version in the side bar.
qt_add_resources(clipsapp "changelog" PREFIX "/" FILES CHANGELOG.md)
if(WIN32)
    target_link_libraries(clipsapp PRIVATE winmm)
    # The icon of the executable: what Explorer, the Start menu and the taskbar show for it.
    enable_language(RC)
    # Compiled on its own, without the include folders of the application: windres hands them to
    # its preprocessor unquoted, and starts that preprocessor by its full path. Both fail as soon
    # as a path holds a space, which the folder of the project may.
    add_library(clipsapp_icon OBJECT resources/clipsapp.rc)
    set_target_properties(clipsapp_icon PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
    if(MINGW)
        set_source_files_properties(resources/clipsapp.rc PROPERTIES COMPILE_OPTIONS "--preprocessor=gcc;--preprocessor-arg=-E;--preprocessor-arg=-xc;--preprocessor-arg=-DRC_INVOKED")
    endif()
    target_sources(clipsapp PRIVATE $<TARGET_OBJECTS:clipsapp_icon>)
endif()
target_compile_definitions(clipsapp PRIVATE CLIPSAPP_VERSION="${PROJECT_VERSION}" CLIPSAPP_UPDATE_REPOSITORY="${CLIPSAPP_UPDATE_REPOSITORY}")
if(WIN32)
    target_compile_definitions(clipsapp PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(clipsapp PRIVATE clipsapp_media ole32 uuid user32 mmdevapi)
    file(GLOB CLIPSAPP_MEDIA_DLLS "${CLIPSAPP_FFMPEG_ROOT}/bin/*.dll")
    list(APPEND CLIPSAPP_MEDIA_DLLS "${CLIPSAPP_FFMPEG_ROOT}/bin/ffmpeg.exe")
    # What reduces the noise of a track in the editor (scripts/bootstrap-windows.ps1).
    if(EXISTS "${CMAKE_SOURCE_DIR}/.tools/deep-filter/deep-filter.exe")
        list(APPEND CLIPSAPP_MEDIA_DLLS "${CMAKE_SOURCE_DIR}/.tools/deep-filter/deep-filter.exe")
    endif()
    add_custom_command(TARGET clipsapp POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CLIPSAPP_MEDIA_DLLS} $<TARGET_FILE_DIR:clipsapp> COMMAND_EXPAND_LISTS)
    set_target_properties(clipsapp PROPERTIES WIN32_EXECUTABLE TRUE OUTPUT_NAME "Clipsapp")
endif()
foreach(target clipsapp_core clipsapp_editor clipsapp_capture clipsapp_services clipsapp_app clipsapp_quick clipsapp)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /utf-8)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    qt_add_executable(clipsapp_core_tests tests/core_tests.cpp)
    target_link_libraries(clipsapp_core_tests PRIVATE clipsapp_core Qt6::Test)
    add_test(NAME clipsapp_core_tests COMMAND clipsapp_core_tests)
    qt_add_executable(clipsapp_update_probe tests/update_probe.cpp src/ui/update_service.cpp src/ui/update_service.h)
    target_link_libraries(clipsapp_update_probe PRIVATE clipsapp_core Qt6::Network)
    set_target_properties(clipsapp_update_probe PROPERTIES WIN32_EXECUTABLE FALSE)
    qt_add_executable(clipsapp_trash_probe tests/trash_probe.cpp)
    target_link_libraries(clipsapp_trash_probe PRIVATE clipsapp_core)
    set_target_properties(clipsapp_trash_probe PROPERTIES WIN32_EXECUTABLE FALSE)
    if(WIN32)
        qt_add_executable(clipsapp_install_tests tests/install_tests.cpp)
        target_compile_definitions(clipsapp_install_tests PRIVATE CLIPSAPP_VERSION="${PROJECT_VERSION}")
        target_link_libraries(clipsapp_install_tests PRIVATE clipsapp_services Qt6::Test)
        set_target_properties(clipsapp_install_tests PROPERTIES WIN32_EXECUTABLE FALSE)
        add_test(NAME clipsapp_install_tests COMMAND clipsapp_install_tests)
        # Local interactive rehearsal. No test launcher or old updater is
        # linked into the product or included in either distribution.
        # Generated by tests/legacy-core.ps1 from the v0.8.5 tag.
        set(previous_core "${CMAKE_CURRENT_SOURCE_DIR}/build/compat-0.8.5/src/core")
        if(EXISTS "${previous_core}/update.cpp" AND EXISTS "${previous_core}/update.h")
            add_executable(clipsapp_legacy_trial EXCLUDE_FROM_ALL tests/legacy_update_probe.cpp "${previous_core}/update.cpp")
            target_include_directories(clipsapp_legacy_trial BEFORE PRIVATE "${previous_core}")
            target_link_libraries(clipsapp_legacy_trial PRIVATE Qt6::Core)
            qt_add_executable(clipsapp_setup_trial tests/setup_trial.cpp)
            target_sources(clipsapp_setup_trial PRIVATE $<TARGET_OBJECTS:clipsapp_icon>)
            qt_add_resources(clipsapp_setup_trial "trial" PREFIX "/" FILES tests/Trial.qml)
            target_link_libraries(clipsapp_setup_trial PRIVATE clipsapp_quick clipsapp_media Qt6::Test ole32 uuid user32 mmdevapi winmm)
            target_compile_definitions(clipsapp_setup_trial PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN CLIPSAPP_VERSION="${PROJECT_VERSION}")
            set_target_properties(clipsapp_setup_trial PROPERTIES WIN32_EXECUTABLE TRUE EXCLUDE_FROM_ALL TRUE)
            add_dependencies(clipsapp_setup_trial clipsapp_legacy_trial clipsapp)
            # Running the local test from Explorer must not depend on the
            # development shell having the Qt SDK on PATH.
            add_custom_command(TARGET clipsapp_setup_trial POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE_DIR:Qt6::Core>/Qt6OpenGL.dll" $<TARGET_FILE_DIR:clipsapp_setup_trial>
                VERBATIM)
        endif()
        qt_add_executable(clipsapp_pattern_probe tests/pattern_probe.cpp)
        target_link_libraries(clipsapp_pattern_probe PRIVATE clipsapp_capture clipsapp_media)
        set_target_properties(clipsapp_pattern_probe PROPERTIES WIN32_EXECUTABLE FALSE)
        qt_add_executable(clipsapp_tray_probe tests/tray_probe.cpp)
        target_link_libraries(clipsapp_tray_probe PRIVATE clipsapp_capture clipsapp_media Qt6::Widgets user32)
        set_target_properties(clipsapp_tray_probe PROPERTIES WIN32_EXECUTABLE FALSE)
        qt_add_executable(clipsapp_media_tests tests/media_tests.cpp)
        target_compile_definitions(clipsapp_media_tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(clipsapp_media_tests PRIVATE clipsapp_capture clipsapp_media Qt6::Test ole32 uuid user32 mmdevapi)
        add_test(NAME clipsapp_media_tests COMMAND clipsapp_media_tests)
        set_tests_properties(clipsapp_media_tests PROPERTIES TIMEOUT 90)
        qt_add_executable(clipsapp_distribution_tests tests/distribution_tests.cpp)
        target_compile_definitions(clipsapp_distribution_tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN CLIPSAPP_VERSION="${PROJECT_VERSION}")
        target_link_libraries(clipsapp_distribution_tests PRIVATE clipsapp_quick clipsapp_media Qt6::Test ole32 uuid user32 mmdevapi winmm)
        set_target_properties(clipsapp_distribution_tests PROPERTIES WIN32_EXECUTABLE FALSE)
        add_test(NAME clipsapp_distribution_tests COMMAND clipsapp_distribution_tests -o "${CMAKE_CURRENT_BINARY_DIR}/distribution-results.txt,txt")
        set_tests_properties(clipsapp_distribution_tests PROPERTIES TIMEOUT 65 ENVIRONMENT "QT_QPA_PLATFORM=windows")
        qt_add_executable(clipsapp_quick_tests tests/quick_tests.cpp)
        # Reuse the application icon to test game discovery without opening a real game.
        target_sources(clipsapp_quick_tests PRIVATE $<TARGET_OBJECTS:clipsapp_icon>)
        # The self-contained Quick tests create short local test media with the bundled encoder.
        add_dependencies(clipsapp_quick_tests clipsapp)
        qt_add_resources(clipsapp_quick_tests "changelog" PREFIX "/" FILES CHANGELOG.md)
        target_compile_definitions(clipsapp_quick_tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN CLIPSAPP_VERSION="${PROJECT_VERSION}")
        target_link_libraries(clipsapp_quick_tests PRIVATE clipsapp_quick clipsapp_media Qt6::Test ole32 uuid user32 mmdevapi winmm)
        set_target_properties(clipsapp_quick_tests PROPERTIES WIN32_EXECUTABLE FALSE)
        add_test(NAME clipsapp_quick_tests COMMAND clipsapp_quick_tests -o "${CMAKE_CURRENT_BINARY_DIR}/quick-test-results.txt,txt")
        set_tests_properties(clipsapp_quick_tests PROPERTIES TIMEOUT 200 ENVIRONMENT "QT_QPA_PLATFORM=windows")
        add_test(NAME clipsapp_focused_shortcuts COMMAND clipsapp_quick_tests focusedShortcuts -o "${CMAKE_CURRENT_BINARY_DIR}/shortcuts-test-results.txt,txt")
        file(TO_CMAKE_PATH "$ENV{WINDIR}/Fonts" windows_test_fonts)
        set_tests_properties(clipsapp_focused_shortcuts PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QPA_FONTDIR=${windows_test_fonts}")
        qt_add_executable(clipsapp_editor_tests tests/editor_tests.cpp)
        qt_add_resources(clipsapp_editor_tests "changelog" PREFIX "/" FILES CHANGELOG.md)
        target_compile_definitions(clipsapp_editor_tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN CLIPSAPP_VERSION="${PROJECT_VERSION}")
        target_link_libraries(clipsapp_editor_tests PRIVATE clipsapp_app clipsapp_media Qt6::Test ole32 uuid user32 mmdevapi winmm)
        set_target_properties(clipsapp_editor_tests PROPERTIES WIN32_EXECUTABLE FALSE)
        add_test(NAME clipsapp_editor_tests COMMAND clipsapp_editor_tests -o "${CMAKE_CURRENT_BINARY_DIR}/editor-test-results.txt,txt")
        set_tests_properties(clipsapp_editor_tests PROPERTIES TIMEOUT 180 ENVIRONMENT "QT_QPA_PLATFORM=windows")
        qt_add_executable(clipsapp_player_probe tests/player_probe.cpp)
        target_link_libraries(clipsapp_player_probe PRIVATE clipsapp_editor Qt6::Gui)
        qt_add_executable(clipsapp_presentation_probe tests/presentation_probe.cpp)
        target_compile_definitions(clipsapp_presentation_probe PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(clipsapp_presentation_probe PRIVATE clipsapp_editor Qt6::Gui)
        set_target_properties(clipsapp_presentation_probe PROPERTIES WIN32_EXECUTABLE FALSE)
        qt_add_executable(clipsapp_compatibility_probe tests/compatibility_probe.cpp)
        target_link_libraries(clipsapp_compatibility_probe PRIVATE clipsapp_editor Qt6::Gui)
        qt_add_executable(clipsapp_share_probe tests/share_probe.cpp)
        target_link_libraries(clipsapp_share_probe PRIVATE clipsapp_editor Qt6::Gui)
        set_target_properties(clipsapp_share_probe PROPERTIES WIN32_EXECUTABLE FALSE)
        # The export of the editor on a local clip, with the encoders of this machine.
        qt_add_executable(clipsapp_export_probe tests/export_probe.cpp)
        target_link_libraries(clipsapp_export_probe PRIVATE clipsapp_editor Qt6::Gui)
        set_target_properties(clipsapp_export_probe PROPERTIES WIN32_EXECUTABLE FALSE)
        qt_add_executable(clipsapp_memory_probe tests/memory_probe.cpp)
        target_compile_definitions(clipsapp_memory_probe PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN CLIPSAPP_VERSION="${PROJECT_VERSION}")
        target_link_libraries(clipsapp_memory_probe PRIVATE clipsapp_app clipsapp_media ole32 uuid user32 mmdevapi winmm)
        qt_add_executable(clipsapp_preview_probe tests/preview_probe.cpp)
        target_compile_definitions(clipsapp_preview_probe PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN CLIPSAPP_VERSION="${PROJECT_VERSION}")
        target_link_libraries(clipsapp_preview_probe PRIVATE clipsapp_app clipsapp_media ole32 uuid user32 mmdevapi winmm)
        set_target_properties(clipsapp_preview_probe PROPERTIES WIN32_EXECUTABLE FALSE)
        # The video of the README, made by hand from the real interface.
        qt_add_executable(clipsapp_readme_video tests/readme_video.cpp)
        target_compile_definitions(clipsapp_readme_video PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN CLIPSAPP_VERSION="${PROJECT_VERSION}")
        target_link_libraries(clipsapp_readme_video PRIVATE clipsapp_app clipsapp_media ole32 uuid user32 mmdevapi winmm)
        qt_add_resources(clipsapp_readme_video "changelog" PREFIX "/" FILES CHANGELOG.md)
        set_target_properties(clipsapp_readme_video PROPERTIES WIN32_EXECUTABLE FALSE)
        qt_add_executable(clipsapp_application_mix_probe tests/application_mix_probe.cpp)
        target_compile_definitions(clipsapp_application_mix_probe PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(clipsapp_application_mix_probe PRIVATE clipsapp_capture clipsapp_editor clipsapp_media ole32 uuid mmdevapi)
        qt_add_executable(clipsapp_capture_probe tests/capture_probe.cpp)
        target_compile_definitions(clipsapp_capture_probe PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(clipsapp_capture_probe PRIVATE clipsapp_capture clipsapp_media ole32 uuid user32 mmdevapi)
        # How many images per second Windows hands over for a screen that changes at every refresh.
        qt_add_executable(clipsapp_capture_rate_probe tests/capture_rate_probe.cpp)
        target_include_directories(clipsapp_capture_rate_probe PRIVATE src)
        target_compile_definitions(clipsapp_capture_rate_probe PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(clipsapp_capture_rate_probe PRIVATE clipsapp_core Qt6::Gui d3d11 dxgi runtimeobject ole32 uuid user32)
        # The noise of one track of a clip, reduced as the editor of Clipsapp Lab does it.
        qt_add_executable(clipsapp_denoise_probe tests/denoise_probe.cpp)
        target_link_libraries(clipsapp_denoise_probe PRIVATE clipsapp_editor)
        set_target_properties(clipsapp_denoise_probe PROPERTIES WIN32_EXECUTABLE FALSE)
        # The direct reading of a screen, which Windows 10 needs to capture without its yellow border.
        qt_add_executable(clipsapp_duplication_probe tests/duplication_probe.cpp)
        target_compile_definitions(clipsapp_duplication_probe PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(clipsapp_duplication_probe PRIVATE clipsapp_capture clipsapp_media d3d11 dxgi ole32 uuid user32)
        set_target_properties(clipsapp_player_probe clipsapp_compatibility_probe clipsapp_memory_probe clipsapp_capture_probe clipsapp_capture_rate_probe clipsapp_duplication_probe PROPERTIES WIN32_EXECUTABLE FALSE)
        qt_add_executable(clipsapp_audio_tests tests/audio_tests.cpp)
        target_link_libraries(clipsapp_audio_tests PRIVATE clipsapp_capture clipsapp_media Qt6::Test)
        add_test(NAME clipsapp_audio_tests COMMAND clipsapp_audio_tests)
        qt_add_executable(clipsapp_hotkey_tests tests/hotkey_tests.cpp src/platform/global_hotkey.cpp src/platform/global_hotkey.h)
        target_include_directories(clipsapp_hotkey_tests PRIVATE src)
        target_compile_definitions(clipsapp_hotkey_tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(clipsapp_hotkey_tests PRIVATE clipsapp_core Qt6::Test Qt6::Gui user32)
        add_test(NAME clipsapp_hotkey_tests COMMAND clipsapp_hotkey_tests)
        set_tests_properties(clipsapp_hotkey_tests PROPERTIES TIMEOUT 10 ENVIRONMENT "QT_QPA_PLATFORM=windows")
    endif()
endif()
install(TARGETS clipsapp RUNTIME DESTINATION bin)
