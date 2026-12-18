cmake_minimum_required(VERSION 3.24)
project(FBWDirector VERSION 0.25.0 LANGUAGES CXX)
set(FBWX_APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/branding/app-icon.ico")
configure_file(app-version.h.in "${CMAKE_CURRENT_BINARY_DIR}/app-version.h" @ONLY)
set(FBWX_RESOURCE_DESCRIPTION "FBW-X Director")
set(FBWX_RESOURCE_FILENAME "FBW-X Director.exe")
configure_file(version.rc "${CMAKE_CURRENT_BINARY_DIR}/director-version.rc" @ONLY)
set(FBWX_RESOURCE_DESCRIPTION "FBW-X Director Update Helper")
set(FBWX_RESOURCE_FILENAME "FBX-Updater.exe")
configure_file(version.rc "${CMAKE_CURRENT_BINARY_DIR}/updater-version.rc" @ONLY)
option(FBWX_DEVELOPER_BUILD "Include local developer execution and diagnostics" OFF)
set(FBWX_CLOUD_ORIGIN "https://frivolous.top" CACHE STRING "First-party account service origin")
include("${CMAKE_CURRENT_SOURCE_DIR}/../../work/cloud-origin.cmake" OPTIONAL)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Sql Network Multimedia MultimediaWidgets Concurrent OpenGLWidgets Svg Pdf)
qt_add_executable(FBWDirector WIN32 main.cpp store.cpp engine.cpp agent-tools.cpp model-selection.cpp model-selection-test.cpp direction-review.cpp direction-review-test.cpp audio-inspection.cpp audio-inspection-test.cpp image-production.cpp image-inspection.cpp window.cpp window-startup.cpp license.cpp local-provider.cpp local-media-adapter.cpp provider-settings-dialog.cpp stages.cpp queue.cpp archive.cpp archive-entrance.cpp archive-test.cpp selftest.cpp performance.cpp access.cpp cloud.cpp canvas.cpp canvas-core.cpp canvas-test.cpp canvas-engine.cpp canvas-providers.cpp frame.cpp frame-control-test.cpp dialog-frame.cpp dialog-frame-test.cpp documents.cpp attachment-test.cpp typography.qrc branding.qrc "${CMAKE_CURRENT_BINARY_DIR}/director-version.rc")
target_include_directories(FBWDirector PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_sources(FBWDirector PRIVATE native-protected-director.cpp native-protected-director-test.cpp)
target_sources(FBWDirector PRIVATE local-director-turn.cpp local-director-media.cpp local-production-grant.cpp)
target_sources(FBWDirector PRIVATE harness-sdk.cpp harness-director-turn.cpp harness-director-runtime.cpp harness.qrc)
target_sources(FBWDirector PRIVATE production-task.cpp)
target_sources(FBWDirector PRIVATE workspace-permissions.cpp unified-agent.cpp unified-agent-test.cpp)
target_sources(FBWDirector PRIVATE support-report.cpp)
set(FBWX_WEBVIEW2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../dependencies/webview2-1.0.2903.40" CACHE PATH "Microsoft.Web.WebView2 SDK")
if(NOT EXISTS "${FBWX_WEBVIEW2_DIR}/build/native/include/WebView2.h")
    message(FATAL_ERROR "Extract Microsoft.Web.WebView2 1.0.2903.40 to FBWX_WEBVIEW2_DIR (NuGet SHA256 ef128016dd1e51c59178c827ed5b8aa3322c57afa8675d930f8109505542ad74)")
endif()
target_include_directories(FBWDirector PRIVATE "${FBWX_WEBVIEW2_DIR}/build/native/include")
target_link_libraries(FBWDirector PRIVATE "${FBWX_WEBVIEW2_DIR}/build/native/x64/WebView2LoaderStatic.lib" version shlwapi ole32)
target_sources(FBWDirector PRIVATE agent-workbench.cpp theme.cpp h3-workbench.cpp engine-discovery.cpp onboarding-wizard.cpp workflow-engine.cpp workflow-studio.cpp pack-registry.cpp production-quality.cpp team-bundle.cpp team-center-dialog.cpp usage-analytics.cpp memory-bank.cpp mcp-bridge.cpp)
target_sources(FBWDirector PRIVATE legacy-workspace-import.cpp)
target_sources(FBWDirector PRIVATE native-protected-http.cpp)
target_sources(FBWDirector PRIVATE native-audio-transcription.cpp native-audio-transcription-test.cpp)
target_sources(FBWDirector PRIVATE native-protected-media.cpp native-protected-media-test.cpp)
target_sources(FBWDirector PRIVATE native-protected-generation.cpp native-protected-generation-test.cpp production-run.cpp)
target_sources(FBWDirector PRIVATE billing.cpp billing-test.cpp asset-inspection.cpp asset-inspection-test.cpp project-budget.cpp project-budget-test.cpp)
target_sources(FBWDirector PRIVATE image-production-test.cpp direction-contract.cpp direction-review-recovery.cpp direction-review-recovery-test.cpp)
target_sources(FBWDirector PRIVATE film-review.cpp film-review-test.cpp)
target_sources(FBWDirector PRIVATE direction-design.cpp direction-design-test.cpp)
target_sources(FBWDirector PRIVATE production-overview.cpp overview-deck.cpp window-overview.cpp)
target_sources(FBWDirector PRIVATE project-finder.cpp)
target_sources(FBWDirector PRIVATE edit-plan.cpp edit-plan-test.cpp)
target_sources(FBWDirector PRIVATE direction-trial.cpp)
target_sources(FBWDirector PRIVATE video-submission.cpp video-submission-test.cpp)
target_sources(FBWDirector PRIVATE production-input-review.cpp production-input-review-test.cpp)
target_sources(FBWDirector PRIVATE image-inspection-test.cpp storyboard-mode-test.cpp)
target_sources(FBWDirector PRIVATE updater.cpp updater-test.cpp)
target_sources(FBWDirector PRIVATE companion.cpp companion-test.cpp companion.qrc)
file(GLOB_RECURSE FBWX_HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.h" "${CMAKE_CURRENT_SOURCE_DIR}/*.hpp")
get_target_property(FBWX_SOURCES FBWDirector SOURCES)
foreach(FBWX_SOURCE IN LISTS FBWX_SOURCES)
    if(FBWX_SOURCE MATCHES "\\.cpp$")
        set_source_files_properties("${FBWX_SOURCE}" PROPERTIES OBJECT_DEPENDS "${FBWX_HEADERS}")
    endif()
endforeach()
set_property(SOURCE main.cpp APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/app-version.h")
target_compile_definitions(FBWDirector PRIVATE FBWX_DEVELOPER_BUILD=$<BOOL:${FBWX_DEVELOPER_BUILD}> FBWX_CLOUD_ORIGIN="${FBWX_CLOUD_ORIGIN}")
target_link_libraries(FBWDirector PRIVATE Qt6::Widgets Qt6::GuiPrivate Qt6::Sql Qt6::Network Qt6::Multimedia Qt6::MultimediaWidgets Qt6::Concurrent Qt6::OpenGLWidgets Qt6::Svg Qt6::Pdf crypt32 dwmapi bcrypt)
target_compile_options(FBWDirector PRIVATE /utf-8 /W4 /permissive- /EHsc)
set_source_files_properties(canvas-core.cpp PROPERTIES COMPILE_OPTIONS "/std:c++17")
set_target_properties(FBWDirector PROPERTIES OUTPUT_NAME "FBW-X Director")
install(TARGETS FBWDirector RUNTIME DESTINATION .)
set(FBWX_HARNESS_PACKAGE_DIR "" CACHE PATH "Staged standalone Windows Harness runtime")
if(FBWX_HARNESS_PACKAGE_DIR)
    foreach(FBWX_HARNESS_FILE node.exe NODE-LICENSE.txt package-lock.json node_modules/@deepseek-ai/dsh/lib/bin.js)
        if(NOT EXISTS "${FBWX_HARNESS_PACKAGE_DIR}/${FBWX_HARNESS_FILE}")
            message(FATAL_ERROR "Harness runtime is incomplete: ${FBWX_HARNESS_FILE}")
        endif()
    endforeach()
    install(DIRECTORY "${FBWX_HARNESS_PACKAGE_DIR}/" DESTINATION runtime/harness)
endif()
add_executable(FBXUpdater WIN32 updater-helper.cpp "${CMAKE_CURRENT_BINARY_DIR}/updater-version.rc")
set_target_properties(FBXUpdater PROPERTIES OUTPUT_NAME "FBX-Updater" AUTOMOC OFF AUTORCC OFF
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/tools"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/bin/tools"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/bin/tools")
target_compile_options(FBXUpdater PRIVATE /utf-8 /W4 /permissive- /EHsc)
target_link_options(FBXUpdater PRIVATE /MANIFESTUAC:level='asInvoker')
target_link_libraries(FBXUpdater PRIVATE bcrypt shell32 ole32 user32 version)
install(TARGETS FBXUpdater RUNTIME DESTINATION tools)
# Never part of ALL/install or the release payload. Only marked disposable NSIS fixtures use it.
add_executable(FBXUpdaterTest WIN32 EXCLUDE_FROM_ALL updater-helper.cpp "${CMAKE_CURRENT_BINARY_DIR}/updater-version.rc")
set_target_properties(FBXUpdaterTest PROPERTIES OUTPUT_NAME "FBX-Updater.TEST-ONLY" AUTOMOC OFF AUTORCC OFF
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/test-only"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/test-only")
target_compile_definitions(FBXUpdaterTest PRIVATE FBWX_UPDATER_TEST=1)
target_compile_options(FBXUpdaterTest PRIVATE /utf-8 /W4 /permissive- /EHsc)
target_link_options(FBXUpdaterTest PRIVATE /MANIFESTUAC:level='asInvoker')
target_link_libraries(FBXUpdaterTest PRIVATE bcrypt shell32 ole32 user32 version)



add_executable(FBWX-Install WIN32 installer-oneclick.cpp)
target_link_libraries(FBWX-Install PRIVATE shell32 ole32)
target_compile_options(FBWX-Install PRIVATE /utf-8)

add_executable(FBWXHarnessProbe EXCLUDE_FROM_ALL harness-sdk.cpp harness-probe.cpp)
set_source_files_properties(harness-probe.cpp PROPERTIES OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/harness-sdk.h")
set_target_properties(FBWXHarnessProbe PROPERTIES AUTOMOC OFF AUTORCC OFF)
target_link_libraries(FBWXHarnessProbe PRIVATE Qt6::Core)
target_compile_options(FBWXHarnessProbe PRIVATE /utf-8 /W4 /permissive- /EHsc)

add_executable(FBWXSceneDeckPreview EXCLUDE_FROM_ALL overview-deck-preview.cpp overview-deck.cpp)
set_target_properties(FBWXSceneDeckPreview PROPERTIES AUTOMOC OFF AUTORCC OFF)
target_link_libraries(FBWXSceneDeckPreview PRIVATE Qt6::Widgets Qt6::Sql)
target_compile_options(FBWXSceneDeckPreview PRIVATE /utf-8 /W4 /permissive- /EHsc)

add_executable(FBWXHarnessProjectTool EXCLUDE_FROM_ALL harness-project-tool.cpp harness-project-tool-main.cpp)
set_target_properties(FBWXHarnessProjectTool PROPERTIES AUTOMOC OFF AUTORCC OFF)
target_link_libraries(FBWXHarnessProjectTool PRIVATE Qt6::Core)
target_compile_options(FBWXHarnessProjectTool PRIVATE /utf-8 /W4 /permissive- /EHsc)













