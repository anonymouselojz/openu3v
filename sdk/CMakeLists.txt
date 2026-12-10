cmake_minimum_required(VERSION 3.16)
project(u3v_cam_sdk VERSION 3.0.0 LANGUAGES C)
if(WIN32)
    enable_language(RC)   # for the VERSIONINFO resource (version.rc)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# --- Branding / version metadata (single source of truth) ---
# These feed BOTH the Windows VERSIONINFO resource (version.rc) and the
# u3v_get_version() string, so version + identity live in exactly one place.
set(U3V_VERSION     "${PROJECT_VERSION}")
set(U3V_VER_MAJOR   "${PROJECT_VERSION_MAJOR}")
set(U3V_VER_MINOR   "${PROJECT_VERSION_MINOR}")
set(U3V_VER_PATCH   "${PROJECT_VERSION_PATCH}")
set(U3V_DEVELOPER   "Joe Zou")
set(U3V_PRODUCT     "U3V Camera SDK")
set(U3V_DESCRIPTION "USB3 Vision Camera SDK")
set(U3V_COMMENTS    "Developer: Joe Zou")
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/u3v_buildinfo.h.in
               ${CMAKE_CURRENT_BINARY_DIR}/u3v_buildinfo.h @ONLY)
if(WIN32)
    configure_file(${CMAKE_CURRENT_SOURCE_DIR}/version.rc.in
                   ${CMAKE_CURRENT_BINARY_DIR}/version.rc @ONLY)
endif()

# --- libusb setup ---
if(WIN32)
    # Use bundled libusb for Windows.
    # Resolved relative to sdk/ so this works whether sdk/CMakeLists.txt is
    # added as subdirectory of the root project OR configured standalone.
    # U3V_LIBUSB_ROOT may point at another libusb tree with the same
    # include/ + lib/x64/ layout (e.g. to try a newer libusb build).
    set(U3V_LIBUSB_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/libusb" CACHE PATH
        "libusb tree for the Windows build (include/, lib/x64/)")
    set(LIBUSB_INCLUDE_DIR ${U3V_LIBUSB_ROOT}/include)
    set(LIBUSB_LIBRARY ${U3V_LIBUSB_ROOT}/lib/x64/libusb-1.0.lib)
    set(LIBUSB_DLL ${U3V_LIBUSB_ROOT}/lib/x64/libusb-1.0.dll)
else()
    # Use system libusb on Linux/macOS
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LIBUSB REQUIRED libusb-1.0)
    set(LIBUSB_INCLUDE_DIR ${LIBUSB_INCLUDE_DIRS})
    # Full paths, so a libusb outside the default search path (Homebrew) links.
    set(LIBUSB_LIBRARY ${LIBUSB_LINK_LIBRARIES})
endif()

# --- SDK library ---
set(SDK_SOURCES
    src/u3v_usb.c
    src/u3v_protocol.c
    src/u3v_camera.c
    src/u3v_stream.c
    src/u3v_xml.c
    src/u3v_sensors.c
    src/u3v_pipeline.c
    src/u3v_plugin_loader.c
    src/miniz.c
    src/miniz_zip.c
    src/miniz_tinfl.c
    src/miniz_tdef.c
)

# Declared here (before the library) so the library's export policy can depend
# on it: the diagnostic tools (u3v_probe) reach non-public symbols.
option(U3V_BUILD_TOOLS "Build the diagnostic tools (u3v_probe, loss_bench). Exports all library symbols." OFF)

add_library(u3v_cam SHARED ${SDK_SOURCES})
# Windows VERSIONINFO resource (branding + version). Configured above.
if(WIN32)
    target_sources(u3v_cam PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/version.rc)
endif()
set_target_properties(u3v_cam PROPERTIES
    VERSION ${PROJECT_VERSION}
    SOVERSION 2
)
target_include_directories(u3v_cam
    PUBLIC include
    PRIVATE ${LIBUSB_INCLUDE_DIR} ${CMAKE_CURRENT_BINARY_DIR}
)
target_link_libraries(u3v_cam PUBLIC ${LIBUSB_LIBRARY})
if(UNIX)
    target_link_libraries(u3v_cam PRIVATE ${CMAKE_DL_LIBS})
endif()

# --- Public ABI surface control ---
# Public API functions are tagged U3V_API in the 7 public headers. Building the
# DLL defines U3V_DLL_EXPORTS so U3V_API resolves to dllexport / default
# visibility.
target_compile_definitions(u3v_cam PRIVATE U3V_DLL_EXPORTS)
if(U3V_BUILD_TOOLS)
    # Tool builds: u3v_probe links non-public symbols, so export everything.
    set_target_properties(u3v_cam PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
else()
    # Release build: export ONLY the public U3V_API surface, which keeps the
    # binary interface small and stable. On MSVC this follows from NOT
    # setting WINDOWS_EXPORT_ALL_SYMBOLS.
    set_target_properties(u3v_cam PROPERTIES
        C_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
endif()

# --- Examples ---
option(U3V_BUILD_EXAMPLES "Build example applications" ON)
if(U3V_BUILD_EXAMPLES)
    add_executable(basic_capture examples/basic_capture.c)
    target_link_libraries(basic_capture PRIVATE u3v_cam)

    add_executable(multi_frame_capture examples/multi_frame_capture.c)
    target_link_libraries(multi_frame_capture PRIVATE u3v_cam)
endif()

# --- Diagnostic tools (opt-in) ---
# U3V_BUILD_TOOLS is declared above (it also drives the library's export
# policy). Build with -DU3V_BUILD_TOOLS=ON.
if(U3V_BUILD_TOOLS)
    add_executable(u3v_probe tools/u3v_probe.c)
    target_link_libraries(u3v_probe PRIVATE u3v_cam)
    target_include_directories(u3v_probe PRIVATE include src)  # src: u3v_internal.h

    add_executable(loss_bench tools/loss_bench.c)
    target_link_libraries(loss_bench PRIVATE u3v_cam)
    target_include_directories(loss_bench PRIVATE include)
    find_package(Threads REQUIRED)
    target_link_libraries(loss_bench PRIVATE Threads::Threads)
    # loss_bench carries embedded version info (same source as the DLL).
    # Windows only.
    if(WIN32)
        configure_file(${CMAKE_CURRENT_SOURCE_DIR}/tools/loss_bench.rc.in
                       ${CMAKE_CURRENT_BINARY_DIR}/loss_bench.rc @ONLY)
        target_sources(loss_bench PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/loss_bench.rc)
    endif()
endif()

# --- Plugin example (opt-in) ---
option(U3V_BUILD_PLUGIN_EXAMPLES "Build the example processing plugin (plugin_passthrough)." OFF)
if(U3V_BUILD_PLUGIN_EXAMPLES)
    add_library(plugin_passthrough SHARED examples/plugin_passthrough/plugin_passthrough.c)
    target_include_directories(plugin_passthrough PRIVATE include)
    target_compile_definitions(plugin_passthrough PRIVATE U3V_PLUGIN_BUILD)
    set_target_properties(plugin_passthrough PROPERTIES PREFIX "" WINDOWS_EXPORT_ALL_SYMBOLS ON)
endif()
