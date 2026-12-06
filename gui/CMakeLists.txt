cmake_minimum_required(VERSION 3.16)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets OpenGLWidgets)

set(GUI_SOURCES
    main.cpp
    CameraController.cpp
    FrameGrabber.cpp
    ImageView.cpp
    ParameterPanel.cpp
    MainWindow.cpp
)

set(GUI_HEADERS
    CameraController.h
    FrameGrabber.h
    ImageView.h
    ParameterPanel.h
    MainWindow.h
)

add_executable(u3v_viewer ${GUI_SOURCES} ${GUI_HEADERS})

# Windows VERSIONINFO for u3v_viewer.exe: name + version only, no company,
# developer or copyright (user decision 2026-12-04). Version follows the root
# project() version.
if(WIN32)
    enable_language(RC)
    set(U3V_VERSION    "${PROJECT_VERSION}")
    set(U3V_VER_MAJOR  "${PROJECT_VERSION_MAJOR}")
    set(U3V_VER_MINOR  "${PROJECT_VERSION_MINOR}")
    set(U3V_VER_PATCH  "${PROJECT_VERSION_PATCH}")
    configure_file(${CMAKE_CURRENT_SOURCE_DIR}/viewer.rc.in
                   ${CMAKE_CURRENT_BINARY_DIR}/viewer.rc @ONLY)
    target_sources(u3v_viewer PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/viewer.rc)
endif()

target_link_libraries(u3v_viewer PRIVATE Qt6::Widgets Qt6::OpenGLWidgets u3v_cam)

set_target_properties(u3v_viewer PROPERTIES
    WIN32_EXECUTABLE $<CONFIG:Release>
)

# Deploy libusb DLL on Windows
if(WIN32)
    add_custom_command(TARGET u3v_viewer POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${U3V_LIBUSB_ROOT}/lib/x64/libusb-1.0.dll
            $<TARGET_FILE_DIR:u3v_viewer>
        COMMENT "Copying libusb-1.0.dll to output directory"
    )

    # Deploy u3v_cam.dll next to the viewer (built in sdk/ subdir).
    add_custom_command(TARGET u3v_viewer POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:u3v_cam>
            $<TARGET_FILE_DIR:u3v_viewer>
        COMMENT "Copying u3v_cam.dll to output directory"
    )

    # Deploy Qt runtime DLLs + plugins next to the executable via windeployqt.
    # Skipping this leaves the exe with "missing Qt6*.dll" popups on any
    # machine that doesn't have Qt in PATH.
    find_program(WINDEPLOYQT_EXECUTABLE windeployqt
        HINTS "${Qt6_DIR}/../../../bin" "$ENV{QT_DIR}/bin"
    )
    if(WINDEPLOYQT_EXECUTABLE)
        add_custom_command(TARGET u3v_viewer POST_BUILD
            COMMAND "${WINDEPLOYQT_EXECUTABLE}"
                --$<LOWER_CASE:$<CONFIG>>
                --no-translations --no-system-d3d-compiler --no-opengl-sw
                "$<TARGET_FILE:u3v_viewer>"
            COMMENT "Deploying Qt runtime via windeployqt"
        )
    else()
        message(WARNING "windeployqt not found — Qt DLLs will NOT be auto-deployed. "
                        "u3v_viewer.exe may fail with missing Qt6Core/Qt6Gui/Qt6Widgets. "
                        "Run windeployqt manually or set QT_DIR to your Qt install root.")
    endif()
endif()
