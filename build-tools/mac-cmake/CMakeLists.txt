# Parallel macOS build configuration.
# Lives outside the main tree so the original sdk/ and gui/ CMakeLists.txt
# (tuned for Windows STATIC + Qt6/MSVC) remain untouched.
#
# References sdk/src/ and gui/ source files directly: single source of truth.
# Produces a SHARED library (.dylib) with default-visibility symbols, plus
# the Qt6 GUI executable.
#
# Universal binary by default: arm64 + x86_64. Set CMAKE_OSX_ARCHITECTURES
# from the command line to override (e.g. -DCMAKE_OSX_ARCHITECTURES=arm64).

cmake_minimum_required(VERSION 3.16)
project(u3v_cam_mac VERSION 3.0.1 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# --- macOS specifics ---
if(NOT APPLE)
    message(FATAL_ERROR "This CMakeLists.txt is macOS-only. For Linux use build-tools/linux-cmake/.")
endif()

# Default to universal binary unless caller overrides.
if(NOT DEFINED CMAKE_OSX_ARCHITECTURES OR CMAKE_OSX_ARCHITECTURES STREQUAL "")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Build architectures" FORCE)
endif()
message(STATUS "macOS architectures: ${CMAKE_OSX_ARCHITECTURES}")

# Deployment target. 11.0 (Big Sur) is the first macOS that natively supports
# Apple Silicon — anything older can't run arm64 anyway. Set explicitly so
# linker doesn't pick whatever the build host happens to be.
if(NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET OR CMAKE_OSX_DEPLOYMENT_TARGET STREQUAL "")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Min macOS version" FORCE)
endif()
message(STATUS "macOS deployment target: ${CMAKE_OSX_DEPLOYMENT_TARGET}")

# Use @rpath for the dylib install name so consumers can drop libu3v_cam.dylib
# anywhere and pair it with -Wl,-rpath,@loader_path or @executable_path/../lib.
set(CMAKE_MACOSX_RPATH ON)
set(CMAKE_INSTALL_RPATH "@loader_path")
set(CMAKE_BUILD_WITH_INSTALL_RPATH ON)

# Resolve repo root: <repo>/build-tools/mac-cmake/CMakeLists.txt → repo
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
message(STATUS "Repo root: ${REPO_ROOT}")

# --- Dependency discovery (Qt6 + libusb) ---
# Default: auto-detect via Homebrew (host arch). A CROSS-ARCH CI build — e.g.
# x86_64 on an Apple Silicon runner — CANNOT use Homebrew (it ships only the host
# arch, so the Intel viewer would try to link arm64 Qt and fail). Such a build
# opts out and supplies target-arch paths itself, so NO per-copy CMakeLists patch
# is ever needed:
#   -DU3V_USE_BREW_DEPS=OFF
#   -DCMAKE_PREFIX_PATH=<x86_64 Qt 6.8.3 dir>                  (Qt for find_package)
#   -DLIBUSB_INCLUDE_DIRS=<hdr dir> -DLIBUSB_LIBRARIES=<.../libusb-1.0.a>
option(U3V_USE_BREW_DEPS "Auto-detect Qt6 + libusb via Homebrew (host arch)" ON)
if(U3V_USE_BREW_DEPS)
    # Apple Silicon Homebrew lives in /opt/homebrew, Intel in /usr/local.
    execute_process(
        COMMAND brew --prefix
        OUTPUT_VARIABLE BREW_PREFIX
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE BREW_RESULT
    )
    if(BREW_RESULT EQUAL 0 AND BREW_PREFIX)
        message(STATUS "Homebrew prefix: ${BREW_PREFIX}")
        list(APPEND CMAKE_PREFIX_PATH
            "${BREW_PREFIX}"
            "${BREW_PREFIX}/opt/qt@6"
            "${BREW_PREFIX}/opt/libusb"
        )
        set(ENV{PKG_CONFIG_PATH} "${BREW_PREFIX}/opt/libusb/lib/pkgconfig:$ENV{PKG_CONFIG_PATH}")
    else()
        message(WARNING "brew --prefix failed — Qt6 / libusb discovery may fail. "
                        "Install Homebrew, or pass -DU3V_USE_BREW_DEPS=OFF with paths.")
    endif()
endif()

# --- libusb --- use caller-provided paths if given (cross-arch static libusb),
# otherwise fall back to pkg-config (Homebrew dynamic).
if(LIBUSB_LIBRARIES AND LIBUSB_INCLUDE_DIRS)
    message(STATUS "Using caller-provided libusb: ${LIBUSB_LIBRARIES}")
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LIBUSB REQUIRED libusb-1.0)
endif()

option(U3V_BUILD_GUI "Build Qt6 GUI viewer" ON)
if(U3V_BUILD_GUI)
    find_package(Qt6 REQUIRED COMPONENTS Widgets OpenGLWidgets)   # respects CMAKE_PREFIX_PATH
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
    # macOS dylib install name — consumers will resolve via @rpath
    INSTALL_NAME_DIR "@rpath"
)
# Public API is tagged U3V_API (= visibility default) in the 7 public headers,
# so a release build exports only that surface (same as Windows/Linux). Tool
# builds keep all symbols so u3v_probe can link the non-public ones.
if(NOT U3V_BUILD_TOOLS)
    set_target_properties(u3v_cam PROPERTIES
        C_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
endif()
target_link_libraries(u3v_cam PRIVATE ${CMAKE_DL_LIBS})
target_include_directories(u3v_cam
    PUBLIC ${SDK_DIR}/include
    PRIVATE ${LIBUSB_INCLUDE_DIRS} ${CMAKE_CURRENT_BINARY_DIR}
)
target_link_directories(u3v_cam PUBLIC ${LIBUSB_LIBRARY_DIRS})
target_link_libraries(u3v_cam PUBLIC ${LIBUSB_LIBRARIES})

# libusb on macOS uses IOKit for USB device enumeration and CoreFoundation
# for CFRunLoop callbacks; Security is pulled in transitively by libcrypto
# / TLS callbacks on some setups. When Homebrew ships libusb as a static
# archive, or its pkg-config .pc file omits these from Libs.private, the
# link step for u3v_cam fails with "Undefined symbols for architecture
# arm64: _CFRelease, _IOServiceGetMatchingServices, ...".
#
# Linked unconditionally on Apple targets: the frameworks always exist on
# macOS and the linker deduplicates if libusb already provides them.
target_link_libraries(u3v_cam PUBLIC
    "-framework CoreFoundation"
    "-framework IOKit"
    "-framework Security"
)

# --- Examples (optional CLI tools) ---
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
    # sdk/examples/u3v_diag.c is Windows-only (uses windows.h / Win32 API).
    # Skipped on macOS just like on Linux.
endif()

# --- Diagnostic tools (opt-in) ---
# U3V_BUILD_TOOLS is declared above (it also drives the dylib export policy).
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
    # MACOSX_BUNDLE wraps the executable into u3v_viewer.app so it's
    # double-clickable. macdeployqt (run from build_mac.sh) populates
    # Contents/Frameworks/ with Qt + plugins.
    add_executable(u3v_viewer MACOSX_BUNDLE ${GUI_SOURCES} ${GUI_HEADERS})
    target_include_directories(u3v_viewer PRIVATE ${GUI_DIR})
    target_link_libraries(u3v_viewer PRIVATE Qt6::Widgets Qt6::OpenGLWidgets u3v_cam)

    set_target_properties(u3v_viewer PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME "U3V Viewer"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.u3v.viewer"
        # Embed @executable_path/../Frameworks so the .app finds bundled Qt
        # and our libu3v_cam.dylib at runtime without DYLD_LIBRARY_PATH.
        INSTALL_RPATH "@executable_path/../Frameworks"
        BUILD_WITH_INSTALL_RPATH ON
    )
endif()
