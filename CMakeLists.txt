cmake_minimum_required(VERSION 3.20)

project(PandocViewer VERSION 0.2.0 LANGUAGES CXX RC)

if(NOT WIN32)
    message(FATAL_ERROR "Pandoc Viewer is a native Windows Far Manager plugin")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Pandoc Viewer supports x64 builds only")
endif()

if(NOT MSVC)
    message(FATAL_ERROR "Pandoc Viewer currently supports Microsoft Visual C++")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(PANDOC_VIEWER_SOURCES
    src/filetypes.cpp
    src/globals.cpp
    src/logging.cpp
    src/pandoc.cpp
    src/path_utils.cpp
    src/plugin.cpp
    src/process.cpp
    src/settings.cpp
    src/settings_dialog.cpp
    src/temp_file.cpp
    src/viewer.cpp
    src/weavon.cpp
    src/win32_error.cpp
)

add_library(PandocViewer SHARED
    ${PANDOC_VIEWER_SOURCES}
    resources/PandocViewer.rc
    src/PandocViewer.def
)

target_include_directories(PandocViewer PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/far"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_definitions(PandocViewer PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

target_compile_options(PandocViewer PRIVATE /W4 /permissive- /utf-8 /EHsc)
target_link_libraries(PandocViewer PRIVATE Ole32 Shell32 Comdlg32)

set_target_properties(PandocViewer PROPERTIES
    OUTPUT_NAME "PandocViewer"
    PREFIX ""
)

include(CTest)
if(BUILD_TESTING)
    add_executable(PandocViewerTests
        tests/test_main.cpp
        tests/quoting_tests.cpp
        tests/parser_tests.cpp
        tests/filetype_tests.cpp
        tests/process_tests.cpp
        tests/discovery_tests.cpp
        tests/weavon_tests.cpp
        src/filetypes.cpp
        src/globals.cpp
        src/pandoc.cpp
        src/path_utils.cpp
        src/process.cpp
        src/settings.cpp
        src/weavon.cpp
        src/win32_error.cpp
    )
    target_include_directories(PandocViewerTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/far"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )
    target_compile_definitions(PandocViewerTests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_compile_options(PandocViewerTests PRIVATE /W4 /permissive- /utf-8 /EHsc)
    target_link_libraries(PandocViewerTests PRIVATE Shell32)
    add_test(NAME PandocViewerTests COMMAND PandocViewerTests)
    set_tests_properties(PandocViewerTests PROPERTIES TIMEOUT 120)

    # Section 63-65 harness: real conversions against the installed Pandoc.
    # Built with the test suite but not registered with CTest, because it needs
    # Pandoc and runs for minutes. Invoke it explicitly.
    add_executable(PandocViewerStress
        tests/stress_main.cpp
        src/filetypes.cpp
        src/globals.cpp
        src/logging.cpp
        src/pandoc.cpp
        src/path_utils.cpp
        src/process.cpp
        src/settings.cpp
        src/temp_file.cpp
        src/win32_error.cpp
    )
    target_include_directories(PandocViewerStress PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/far"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )
    target_compile_definitions(PandocViewerStress PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_compile_options(PandocViewerStress PRIVATE /W4 /permissive- /utf-8 /EHsc)
    target_link_libraries(PandocViewerStress PRIVATE Ole32 Shell32)

    add_executable(PandocViewerBinaryTests tests/dll_tests.cpp)
    target_include_directories(PandocViewerBinaryTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/far")
    target_compile_definitions(PandocViewerBinaryTests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_compile_options(PandocViewerBinaryTests PRIVATE /W4 /permissive- /utf-8 /EHsc)
    add_dependencies(PandocViewerBinaryTests PandocViewer)
    add_test(NAME PandocViewerBinaryTests
        COMMAND PandocViewerBinaryTests "$<TARGET_FILE:PandocViewer>")
endif()

install(TARGETS PandocViewer RUNTIME DESTINATION .)
install(FILES
    resources/PandocViewer_eng.lng
    resources/PandocViewer_eng.hlf
    README.md
    CHANGELOG.md
    LICENSE
    DESTINATION .
)

set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_NAME "PandocViewer")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_FILE_NAME "PandocViewer-${PROJECT_VERSION}-far3-x64")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
include(CPack)
