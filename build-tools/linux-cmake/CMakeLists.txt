# Parallel Linux build configuration.
# Lives outside the main tree so the original sdk/ and gui/ CMakeLists.txt
# (which are tuned for Windows STATIC + Qt6/MSVC) remain untouched.
#
# References sdk/src/ and gui/ source files directly: single source of truth.
# Produces a SHARED library (.so). Release builds export only the public
# U3V_API surface (see below); tool builds (U3V_BUILD_TOOLS=ON) export all.

cmake_minimum_required(VERSION 3.16)
project(u3v_cam_linux VERSION 3.0.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Relocatable rpath: the shipped viewer finds libu3v_cam.so relative to itself
# ($ORIGIN/../lib) instead of via an absolute build-tree path. run_viewer.sh also
# sets LD_LIBRARY_PATH as a fallback.
set(CMAKE_BUILD_WITH_INSTALL_RPATH ON)
set(CMAKE_INSTALL_RPATH "$ORIGIN/../lib")
set(CMAKE_INSTALL_RPATH_USE_LINK_PATH OFF)

# Resolve repo root: <repo>/build-tools/linux-cmake/CMakeLists.txt → repo
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
message(STATUS "Repo root: ${REPO_ROOT}")

# Strip absolute build/source paths from __FILE__ (and similar) so no build path
# is baked into the shipped binaries (release gate). Maps e.g. the container's
# /src/build-linux-x64 build dir and the source root to '.'. GCC 8+ / Clang 10+.
add_compile_options(
    "-ffile-prefix-map=${CMAKE_BINARY_DIR}=."
    "-ffile-prefix-map=${REPO_ROOT}=.")

# --- Dependencies ---
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBUSB REQUIRED libusb-1.0)

option(U3V_BUILD_GUI "Build Qt6 GUI viewer" ON)
if(U3V_BUILD_GUI)
    find_package(Qt6 REQUIRED COMPONENTS Widgets OpenGLWidgets)
endif()

# --- SDK shared library ---
set(SDK_DIR ${REPO_ROOT}/sdk)
set(SDK_SOURCES
    ${SDK_DIR}/src/u3v_usb.c
    ${SDK_DIR}/src/u3v_protocol.c
    ${SDK_DIR}/src/u3v_camera.c
    ${SDK_DIR}/src/u3v_stream.c
    ${SDK_DIR}/src/u3v_xml.c
    ${SDK_DIR}/src/u3v_sensors.c
    ${SDK_DIR}/src/u3v_pipeline.c
    ${SDK_DIR}/src/u3v_plugin_loader.c
    ${SDK_DIR}/src/miniz.c
    ${SDK_DIR}/src/miniz_zip.c
    ${SDK_DIR}/src/miniz_tinfl.c
    ${SDK_DIR}/src/miniz_tdef.c
)

# u3v_camera.c #includes u3v_buildinfo.h (for u3v_get_version()); generated from
# the shared template, same as sdk/CMakeLists.txt does on Windows. This parallel
# config MUST generate it too or u3v_camera.c fails to compile.
set(U3V_DEVELOPER "Joe Zou")
set(U3V_PRODUCT "U3V Camera SDK")
set(U3V_VERSION "${PROJECT_VERSION}")
configure_file(${SDK_DIR}/u3v_buildinfo.h.in
               ${CMAKE_CURRENT_BINARY_DIR}/u3v_buildinfo.h @ONLY)

# Declared before the library so its export policy can depend on it.
option(U3V_BUILD_TOOLS "Build the diagnostic tools (u3v_probe). Exports all library symbols." OFF)

add_library(u3v_cam SHARED ${SDK_SOURCES})
set_target_properties(u3v_cam PROPERTIES
    VERSION ${PROJECT_VERSION}
    SOVERSION 2   # ABI major: stays 2 while the C API is unchanged
)
# Public API is tagged U3V_API (= visibility default) in the 7 public headers,
# so a release build exports only that surface (same as Windows). Tool builds
# keep all symbols so u3v_probe can link the non-public ones.
if(NOT U3V_BUILD_TOOLS)
    set_target_properties(u3v_cam PROPERTIES
        C_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
endif()
target_include_directories(u3v_cam
    PUBLIC ${SDK_DIR}/include
    PRIVATE ${LIBUSB_INCLUDE_DIRS} ${CMAKE_CURRENT_BINARY_DIR}
)
target_link_libraries(u3v_cam PUBLIC ${LIBUSB_LIBRARIES})
target_link_libraries(u3v_cam PRIVATE ${CMAKE_DL_LIBS})

# --- Examples (optional CLI tools, mirror sdk/CMakeLists.txt) ---
option(U3V_BUILD_EXAMPLES "Build CLI example tools" ON)
if(U3V_BUILD_EXAMPLES)
    if(EXISTS ${SDK_DIR}/examples/basic_capture.c)
        add_executable(basic_capture ${SDK_DIR}/examples/basic_capture.c)
        target_link_libraries(basic_capture PRIVATE u3v_cam)
    endif()
    if(EXISTS ${SDK_DIR}/examples/multi_frame_capture.c)
        add_executable(multi_frame_capture ${SDK_DIR}/examples/multi_frame_capture.c)
        target_link_libraries(multi_frame_capture PRIVATE u3v_cam)
    endif()
    # Note: sdk/examples/u3v_diag.c is Windows-only (uses windows.h /
    # Win32 API for USB enumeration). Skipped on Linux.
endif()

# --- Diagnostic tools (opt-in) ---
# U3V_BUILD_TOOLS is declared above (it also drives the .so export policy).
if(U3V_BUILD_TOOLS)
    if(EXISTS ${SDK_DIR}/tools/u3v_probe.c)
        add_executable(u3v_probe ${SDK_DIR}/tools/u3v_probe.c)
        target_link_libraries(u3v_probe PRIVATE u3v_cam)
        target_include_directories(u3v_probe PRIVATE ${SDK_DIR}/src)  # u3v_internal.h
    endif()
endif()

# --- GUI ---
if(U3V_BUILD_GUI)
    set(GUI_DIR ${REPO_ROOT}/gui)
    set(GUI_SOURCES
        ${GUI_DIR}/main.cpp
        ${GUI_DIR}/CameraController.cpp
        ${GUI_DIR}/FrameGrabber.cpp
        ${GUI_DIR}/ImageView.cpp
        ${GUI_DIR}/ParameterPanel.cpp
        ${GUI_DIR}/MainWindow.cpp
    )
    set(GUI_HEADERS
        ${GUI_DIR}/CameraController.h
        ${GUI_DIR}/FrameGrabber.h
        ${GUI_DIR}/ImageView.h
        ${GUI_DIR}/ParameterPanel.h
        ${GUI_DIR}/MainWindow.h
    )
    add_executable(u3v_viewer ${GUI_SOURCES} ${GUI_HEADERS})
    target_include_directories(u3v_viewer PRIVATE ${GUI_DIR})
    target_link_libraries(u3v_viewer PRIVATE Qt6::Widgets Qt6::OpenGLWidgets u3v_cam)
    # Relocatable rpath: the shipped viewer finds libu3v_cam.so next to it
    # ($ORIGIN/../lib) and carries NO absolute build path (release gate). Set on
    # the target directly — the global CMAKE_*_RPATH vars don't override the auto
    # build-tree rpath that Ninja bakes in for a build-tree-linked library.
    set_target_properties(u3v_viewer PROPERTIES
        BUILD_RPATH "$ORIGIN/../lib"
        INSTALL_RPATH "$ORIGIN/../lib")
endif()
