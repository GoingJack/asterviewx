cmake_minimum_required(VERSION 3.21)

project(AsterViewX VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

find_package(Qt6 QUIET COMPONENTS Widgets OpenGL OpenGLWidgets)
if(Qt6_FOUND)
  set(QT_PACKAGE Qt6)
else()
  find_package(Qt5 5.12 REQUIRED COMPONENTS Widgets OpenGL)
  set(QT_PACKAGE Qt5)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
find_package(LibVLC REQUIRED)
# Use the project-owned finder so every developer and CI runner resolve the
# fixed SDK layout identically instead of picking a platform CMake module.
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/FindFFmpeg.cmake")

add_executable(asterviewx
  src/main.cpp
  src/CommonWindow.cpp
  src/CommonWindow.h
  src/MainWindow.cpp
  src/MainWindow.h
  src/ImageViewerWindow.cpp
  src/ImageViewerWindow.h
  src/FolderScanner.cpp
  src/FolderScanner.h
  src/PlaylistModel.cpp
  src/PlaylistModel.h
  src/PlaylistPanel.cpp
  src/PlaylistPanel.h
  src/ThumbnailLoader.cpp
  src/ThumbnailLoader.h
  src/VideoPreviewLoader.cpp
  src/VideoPreviewLoader.h
  src/VideoMetadataLoader.cpp
  src/VideoMetadataLoader.h
  src/ScreenRecorderService.cpp
  src/ScreenRecorderService.h
  src/GifEncoder.cpp
  src/GifEncoder.h
  src/ScreenRecordOptions.h
  src/ScreenRecordCheckBox.cpp
  src/ScreenRecordCheckBox.h
  src/ScreenRecordRadioButton.cpp
  src/ScreenRecordRadioButton.h
  src/ScreenRecordSetupDialog.cpp
  src/ScreenRecordSetupDialog.h
  src/ScreenSelectionOverlay.cpp
  src/ScreenSelectionOverlay.h
  src/VideoEngine.cpp
  src/VideoEngine.h
  src/VideoFrame.h
  src/YuvOpenGLWidget.cpp
  src/YuvOpenGLWidget.h
  resources/player-icons.qrc
)

if(APPLE)
  set(ASTER_VIEW_X_APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/resources/AsterViewX.icns")
  set_source_files_properties("${ASTER_VIEW_X_APP_ICON}" PROPERTIES
    MACOSX_PACKAGE_LOCATION "Resources")
  target_sources(asterviewx PRIVATE "${ASTER_VIEW_X_APP_ICON}")
  target_sources(asterviewx PRIVATE
    src/ScreenRecorderService_mac.mm
    src/ScreenSelectionOverlay_mac.mm
  )
  target_link_libraries(asterviewx PRIVATE
    "-framework AVFoundation"
    "-framework CoreGraphics"
    "-framework CoreMedia"
    "-framework CoreVideo"
    "-framework ScreenCaptureKit"
    "-framework VideoToolbox"
  )
elseif(WIN32)
  target_sources(asterviewx PRIVATE
    src/ScreenRecorderService_win.cpp
  )
  # Windows Graphics Capture supplies the desktop frames; Media Foundation
  # performs the H.264/MP4 encoding without a bundled FFmpeg runtime.
  target_link_libraries(asterviewx PRIVATE
    d3d11
    dwmapi
    dxgi
    windowsapp
    mfplat
    mfreadwrite
    mfuuid
    ole32
  )
  target_compile_definitions(asterviewx PRIVATE
    WINVER=0x0A00
    _WIN32_WINNT=0x0A00
  )
endif()

target_include_directories(asterviewx PRIVATE ${LIBVLC_INCLUDE_DIRS})
if(MSVC)
  # Source files contain UTF-8 UI strings; MSVC otherwise decodes them using
  # the active Windows code page.
  target_compile_options(asterviewx PRIVATE /utf-8)
endif()
target_link_libraries(asterviewx PRIVATE
  ${QT_PACKAGE}::Widgets
  ${QT_PACKAGE}::OpenGL
  LibVLC::LibVLC
  FFmpeg::avcodec
  FFmpeg::avformat
  FFmpeg::avutil
  FFmpeg::swscale
)

if(TARGET Qt6::OpenGLWidgets)
  target_link_libraries(asterviewx PRIVATE Qt6::OpenGLWidgets)
endif()

if(LIBVLC_PLUGIN_DIR)
  target_compile_definitions(asterviewx PRIVATE
    ASTERVIEWX_DEFAULT_VLC_PLUGIN_PATH="${LIBVLC_PLUGIN_DIR}")
endif()

if(APPLE)
  set_target_properties(asterviewx PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_ICON_FILE "AsterViewX.icns"
    BUILD_RPATH "${LIBVLC_LIBRARY_DIR}"
    INSTALL_RPATH "@executable_path/../Frameworks"
    INSTALL_RPATH "@executable_path/../Frameworks"
  )
elseif(UNIX)
  set_target_properties(asterviewx PROPERTIES
    BUILD_RPATH "${LIBVLC_LIBRARY_DIR}"
  )
endif()

install(TARGETS asterviewx RUNTIME DESTINATION bin BUNDLE DESTINATION .)
