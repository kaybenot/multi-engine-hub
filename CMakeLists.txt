cmake_minimum_required(VERSION 3.20)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
# The hub's own version (its releases are tagged hub-v<version>, independent of engine versions).
# macOS: Apple Silicon, macOS 14+ (as the engine)
if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "14.0" CACHE STRING "Oldest macOS the hub runs on")
endif()
project(MultiEngineHub VERSION 0.4.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(MSVC)
    # one self-contained executable: the C/C++ runtime linked in
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

option(HUB_BUILD_APP "Build the hub application (downloads SDL3 and Dear ImGui)" ON)
option(HUB_BUILD_TESTS "Build the tests of the hub's logic" ON)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

include(cmake/Dependencies.cmake)

configure_file(src/core/HubVersion.h.in ${CMAKE_BINARY_DIR}/generated/HubVersion.h @ONLY)

# ---- the logic: releases, engines, projects, settings, processes (no UI; the tests link only this)
add_library(hub_core STATIC
    src/core/Engines.cpp
    src/core/Http.cpp
    src/core/Paths.cpp
    src/core/Process.cpp
    src/core/Projects.cpp
    src/core/Packages.cpp
    src/core/Releases.cpp
    src/core/Settings.cpp
    src/core/Sha256.cpp
    src/core/Shell.cpp
    src/core/Version.cpp)
# included as "core/Process.h": a bare "Process.h" would shadow the CRT's <process.h> on Windows
target_include_directories(hub_core PUBLIC src ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(hub_core PUBLIC nlohmann_json::nlohmann_json)
if(WIN32)
    target_link_libraries(hub_core PUBLIC winhttp shell32 ole32)
    target_compile_definitions(hub_core PUBLIC UNICODE _UNICODE)
else()
    find_package(CURL REQUIRED)
    target_link_libraries(hub_core PUBLIC CURL::libcurl)
    if(APPLE)
        target_link_libraries(hub_core PUBLIC "-framework Foundation" objc)  # the Trash (NSFileManager, Shell.cpp)
    endif()
endif()
if(MSVC)
    target_compile_options(hub_core PRIVATE /W4 /utf-8)
else()
    target_compile_options(hub_core PRIVATE -Wall -Wextra)
endif()

# ---- the application
if(HUB_BUILD_APP)
    # the translations, compiled in
    file(GLOB HUB_LOCALES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/locales/*.json)
    add_custom_command(
        OUTPUT ${CMAKE_BINARY_DIR}/generated/Locales.inc
        COMMAND ${CMAKE_COMMAND} -DLOCALES_DIR=${CMAKE_CURRENT_SOURCE_DIR}/locales -DOUTPUT=${CMAKE_BINARY_DIR}/generated/Locales.inc
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedLocales.cmake
        DEPENDS ${HUB_LOCALES} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedLocales.cmake
        COMMENT "Embedding the hub's translations")
    # the UI font for systems without Segoe UI or San Francisco, compiled in
    set(HUB_FONT ${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/DejaVuSans.ttf)
    add_custom_command(
        OUTPUT ${CMAKE_BINARY_DIR}/generated/DejaVuSans.inc
        COMMAND ${CMAKE_COMMAND} -DINPUT=${HUB_FONT} -DOUTPUT=${CMAKE_BINARY_DIR}/generated/DejaVuSans.inc -DNAME=kDejaVuSans
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedFile.cmake
        DEPENDS ${HUB_FONT} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedFile.cmake
        COMMENT "Embedding DejaVuSans.ttf")
    # a windowed program on Windows (no console), an application bundle on macOS (MultiEngineHub.app)
    add_executable(MultiEngineHub WIN32 MACOSX_BUNDLE
        src/app/main.cpp
        src/app/HubApp.cpp
        src/app/I18n.cpp
        src/app/Theme.cpp
        ${CMAKE_BINARY_DIR}/generated/DejaVuSans.inc
        ${CMAKE_BINARY_DIR}/generated/Locales.inc)
    target_include_directories(MultiEngineHub PRIVATE ${CMAKE_BINARY_DIR}/generated)
    target_link_libraries(MultiEngineHub PRIVATE hub_core hub_imgui)
    if(MSVC)
        target_compile_options(MultiEngineHub PRIVATE /W4 /utf-8)
    else()
        target_compile_options(MultiEngineHub PRIVATE -Wall -Wextra)
    endif()
    set_target_properties(MultiEngineHub PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME "Multi Engine Hub"
        MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.kaybenot.multi-engine-hub"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}")
    # the icon (assets/, made in the engine repository's branding/): a resource of the .exe, the bundle's .icns, on Linux
    # a PNG compiled in for the window
    set(HUB_ASSETS ${CMAKE_CURRENT_SOURCE_DIR}/assets)
    if(WIN32)
        file(WRITE ${CMAKE_BINARY_DIR}/generated/hub.rc.tmp "1 ICON \"${HUB_ASSETS}/hub.ico\"\n")
        file(COPY_FILE ${CMAKE_BINARY_DIR}/generated/hub.rc.tmp ${CMAKE_BINARY_DIR}/generated/hub.rc ONLY_IF_DIFFERENT)
        set_source_files_properties(${CMAKE_BINARY_DIR}/generated/hub.rc PROPERTIES OBJECT_DEPENDS ${HUB_ASSETS}/hub.ico)
        target_sources(MultiEngineHub PRIVATE ${CMAKE_BINARY_DIR}/generated/hub.rc)
    elseif(APPLE)
        set_source_files_properties(${HUB_ASSETS}/hub.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
        target_sources(MultiEngineHub PRIVATE ${HUB_ASSETS}/hub.icns)
        set_target_properties(MultiEngineHub PROPERTIES MACOSX_BUNDLE_ICON_FILE hub.icns)
    else()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${HUB_ASSETS}/hub.png)
        file(READ ${HUB_ASSETS}/hub.png HUB_ICON HEX)
        string(REGEX REPLACE "(..)" "0x\\1," HUB_ICON "${HUB_ICON}")
        file(WRITE ${CMAKE_BINARY_DIR}/generated/HubIcon.inc.tmp "constexpr unsigned char kHubIcon[] = {${HUB_ICON}};\n")
        file(COPY_FILE ${CMAKE_BINARY_DIR}/generated/HubIcon.inc.tmp ${CMAKE_BINARY_DIR}/generated/HubIcon.inc ONLY_IF_DIFFERENT)
    endif()
    install(TARGETS MultiEngineHub RUNTIME DESTINATION . BUNDLE DESTINATION .)
endif()

# ---- tests
if(HUB_BUILD_TESTS)
    enable_testing()
    add_executable(hub_tests tests/hub_tests.cpp)
    target_link_libraries(hub_tests PRIVATE hub_core)
    target_compile_definitions(hub_tests PRIVATE HUB_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
    add_test(NAME hub_tests COMMAND hub_tests)
endif()
