cmake_minimum_required(VERSION 3.21)

project(AsterViewX VERSION 1.2.1 LANGUAGES CXX)

option(BUILD_TESTING "Build the Qt regression tests" OFF)
include(CTest)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

find_package(Qt6 QUIET COMPONENTS Widgets OpenGL OpenGLWidgets Network)
if(Qt6_FOUND)
  set(QT_PACKAGE Qt6)
else()
  find_package(Qt5 5.12 REQUIRED COMPONENTS Widgets OpenGL Network)
  set(QT_PACKAGE Qt5)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
find_package(LibVLC REQUIRED)
# Use the project-owned finder so every developer and CI runner resolve the
# fixed SDK layout identically instead of picking a platform CMake module.
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/FindFFmpeg.cmake")

add_library(asterviewx_core STATIC
  src/app/AppStartup.cpp
  src/app/AppStartup.h
  src/app/MainWindow.cpp
  src/app/MainWindow.h
  src/app/MainWindowPreview.cpp
  src/app/MainWindowTray.cpp
  src/app/SingleInstance.cpp
  src/app/SingleInstance.h
  src/app/settings/AppSettings.cpp
  src/app/settings/AppSettings.h
  src/app/settings/AppSettingsDialog.cpp
  src/app/settings/AppSettingsDialog.h

  src/ui/AppIcons.h
  src/ui/controls/AppCheckBox.cpp
  src/ui/controls/AppCheckBox.h
  src/ui/controls/AppControls.cpp
  src/ui/controls/AppControls.h
  src/ui/controls/AppRadioButton.cpp
  src/ui/controls/AppRadioButton.h
  src/ui/feedback/AppToolTip.cpp
  src/ui/feedback/AppToolTip.h
  src/ui/menu/AppMenu.h
  src/ui/views/AppItemView.cpp
  src/ui/views/AppItemView.h
  src/ui/window/CommonWindow.cpp
  src/ui/window/CommonWindow.h

  src/platform/GlobalShortcut.cpp
  src/platform/GlobalShortcut.h

  src/media/MediaFiles.cpp
  src/media/MediaFiles.h
  src/media/VideoFrame.cpp
  src/media/VideoFrame.h
  src/media/VideoMetadataLoader.cpp
  src/media/VideoMetadataLoader.h
  src/media/VideoPreviewLoader.cpp
  src/media/VideoPreviewLoader.h
  src/media/library/FolderScanner.cpp
  src/media/library/FolderScanner.h
  src/media/library/PlaylistModel.cpp
  src/media/library/PlaylistModel.h
  src/media/library/PlaylistPanel.cpp
  src/media/library/PlaylistPanel.h
  src/media/library/ThumbnailLoader.cpp
  src/media/library/ThumbnailLoader.h
  src/media/player/PlayerSlider.cpp
  src/media/player/PlayerSlider.h
  src/media/player/VideoEngine.cpp
  src/media/player/VideoEngine.h
  src/media/player/VideoStill.h
  src/media/player/YuvOpenGLWidget.cpp
  src/media/player/YuvOpenGLWidget.h
  src/media/viewer/ImageViewerWindow.cpp
  src/media/viewer/ImageViewerWindow.h
  src/media/viewer/PinnedScreenshot.cpp
  src/media/viewer/PinnedScreenshot.h

  src/capture/ScreenSelectionOverlay.cpp
  src/capture/ScreenSelectionOverlay.h
  src/capture/ScreenSelectionOverlay_desktop.cpp
  src/capture/ScreenSelectionOverlay_scroll.cpp
  src/capture/recording/GifEncoder.cpp
  src/capture/recording/GifEncoder.h
  src/capture/recording/RecordingWriter.cpp
  src/capture/recording/RecordingWriter.h
  src/capture/recording/ScreenRecordSetupDialog.cpp
  src/capture/recording/ScreenRecordSetupDialog.h
  src/capture/recording/ScreenRecorderService.cpp
  src/capture/recording/ScreenRecorderService.h
  src/capture/screenshot/ScreenshotDesktop.cpp
  src/capture/screenshot/ScreenshotDesktop.h
  src/capture/screenshot/ScreenshotEditor.cpp
  src/capture/screenshot/ScreenshotEditor.h
  src/capture/screenshot/ScreenshotPicker.cpp
  src/capture/screenshot/ScreenshotPicker.h
  src/capture/screenshot/ScreenshotSize.h
  src/capture/screenshot/ScreenshotToolbar.cpp
  src/capture/screenshot/ScreenshotToolbar.h
  src/capture/scroll/ScrollAlignment.cpp
  src/capture/scroll/ScrollAlignment.h
  src/capture/scroll/ScrollCapture.cpp
  src/capture/scroll/ScrollCapture.h
  src/capture/scroll/ScrollCapturePanel.cpp
  src/capture/scroll/ScrollCapturePanel.h
  src/capture/scroll/ScrollStitcher.cpp
  src/capture/scroll/ScrollStitcher.h
  src/capture/scroll/ScrollWheel.cpp
  src/capture/scroll/ScrollWheel.h
  src/capture/source/RecordingAudio.cpp
  src/capture/source/RecordingAudio.h
  src/capture/source/ScreenCaptureSource.h
  src/capture/source/ScreenRecordOptions.h

  src/clipboard/ClipboardDialog.cpp
  src/clipboard/ClipboardDialog.h
  src/clipboard/ClipboardHistory.cpp
  src/clipboard/ClipboardHistory.h
  src/clipboard/ClipboardOptions.h
  src/clipboard/ClipboardPlatform.h
  src/clipboard/ClipboardStore.cpp
  src/clipboard/ClipboardStore.h

  src/ocr/OcrEngine.h
  src/ocr/OcrJob.cpp
  src/ocr/OcrJob.h
  src/ocr/OcrLayout.cpp
  src/ocr/OcrLayout.h
  src/ocr/OcrOverlay.cpp
  src/ocr/OcrOverlay.h
  src/ocr/OcrPanel.cpp
  src/ocr/OcrPanel.h
)

add_executable(asterviewx src/app/main.cpp resources/player-icons.qrc)
target_link_libraries(asterviewx PRIVATE asterviewx_core)
target_include_directories(asterviewx_core PUBLIC src)

if(APPLE OR WIN32)
  add_library(asterviewx_file_index STATIC
    src/filesearch/Cache.cpp src/filesearch/Cache.h
    src/filesearch/Changes.h
    src/filesearch/Index.cpp src/filesearch/Index.h src/filesearch/IndexMemory.h
    src/filesearch/Query.cpp src/filesearch/Query.h
    src/filesearch/Reconcile.cpp
    src/filesearch/ResultSort.cpp src/filesearch/ResultSort.h
    src/filesearch/Scanner.cpp src/filesearch/Scanner.h)
  target_include_directories(asterviewx_file_index PUBLIC src)
  target_link_libraries(asterviewx_file_index PUBLIC ${QT_PACKAGE}::Core)
  if(APPLE)
    target_sources(asterviewx_file_index PRIVATE src/filesearch/Scanner_mac.cpp src/filesearch/Changes_mac.cpp)
    target_link_libraries(asterviewx_file_index PRIVATE "-framework CoreServices")
  else()
    target_sources(asterviewx_file_index PRIVATE
      src/filesearch/Scanner_win.cpp src/filesearch/Scanner_win.h src/filesearch/Changes_win.cpp)
    target_compile_definitions(asterviewx_file_index PRIVATE WINVER=0x0A00 _WIN32_WINNT=0x0A00)
    target_link_libraries(asterviewx_file_index PRIVATE advapi32)
    if(MSVC)
      target_compile_options(asterviewx_file_index PRIVATE /utf-8)
    endif()
  endif()
  target_sources(asterviewx_core PRIVATE
    src/filesearch/Engine.cpp src/filesearch/Engine.h
    src/filesearch/FileSearchDialog.cpp src/filesearch/FileSearchDialog.h)
  target_compile_definitions(asterviewx_core PUBLIC ASTER_FILE_SEARCH)
  target_link_libraries(asterviewx_core PUBLIC asterviewx_file_index)
endif()

# Keep source strings as a fallback on minimal Qt installations.
find_package(${QT_PACKAGE}LinguistTools QUIET)
if(TARGET ${QT_PACKAGE}::lrelease)
  set(translation_source "${CMAKE_CURRENT_SOURCE_DIR}/resources/asterviewx_zh_CN.ts")
  set(translation_file "${CMAKE_CURRENT_BINARY_DIR}/asterviewx_zh_CN.qm")
  add_custom_command(OUTPUT "${translation_file}"
    COMMAND ${QT_PACKAGE}::lrelease "${translation_source}" -qm "${translation_file}"
    DEPENDS "${translation_source}" VERBATIM)
  file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/aster_translations.qrc"
    CONTENT [=[<RCC><qresource prefix="/i18n"><file>asterviewx_zh_CN.qm</file></qresource></RCC>]=])
  target_sources(asterviewx_core PRIVATE "${translation_file}"
    "${CMAKE_CURRENT_BINARY_DIR}/aster_translations.qrc")
  target_compile_definitions(asterviewx_core PRIVATE ASTER_TRANSLATIONS)
endif()

if(APPLE)
  enable_language(OBJCXX)
  set_target_properties(asterviewx_core PROPERTIES OBJCXX_STANDARD 17 OBJCXX_STANDARD_REQUIRED ON)
  set(arc_sources
    src/platform/MacWindow.mm
    src/capture/source/ScreenRecorderService_mac.mm
    src/clipboard/ClipboardPlatform_mac.mm
    src/ocr/OcrEngine_mac.mm
  )
  set_source_files_properties(${arc_sources} PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  set(ASTER_VIEW_X_APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/resources/AsterViewX.icns")
  set_source_files_properties("${ASTER_VIEW_X_APP_ICON}" PROPERTIES
    MACOSX_PACKAGE_LOCATION "Resources")
  target_sources(asterviewx PRIVATE "${ASTER_VIEW_X_APP_ICON}")
  target_sources(asterviewx_core PRIVATE
    ${arc_sources}
    src/platform/MacWindow.h
    src/capture/scroll/ScrollWheel_mac.mm
    src/capture/ScreenSelectionOverlay_mac.mm
    src/capture/screenshot/ScreenshotPicker_mac.mm
  )
  target_link_libraries(asterviewx_core PRIVATE
    "-framework AVFoundation"
    "-framework AppKit"
    "-framework ApplicationServices"
    "-framework Carbon"
    "-framework AudioToolbox"
    "-framework CoreGraphics"
    "-framework CoreMedia"
    "-framework CoreVideo"
    "-framework ScreenCaptureKit"
    "-framework VideoToolbox"
    "-framework Vision"
  )
elseif(WIN32)
  enable_language(RC)
  set(windows_resource "${CMAKE_CURRENT_BINARY_DIR}/asterviewx.rc")
  configure_file(resources/asterviewx.rc.in "${windows_resource}" @ONLY)
  target_sources(asterviewx PRIVATE "${windows_resource}")
  target_include_directories(asterviewx PRIVATE resources)
  set_source_files_properties("${windows_resource}" PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/AsterViewX.ico")
  # Launch the desktop application without opening a companion console.
  # The test runners keep their console entry points.
  set_target_properties(asterviewx PROPERTIES WIN32_EXECUTABLE TRUE)
  target_sources(asterviewx_core PRIVATE
    src/ui/menu/MenuPosition.cpp
    src/ui/menu/MenuPosition.h
    src/ocr/OcrEngine_win.cpp
    src/clipboard/ClipboardPlatform_win.cpp
    src/ocr/OcrEngine_win.h
    src/ocr/OcrTesseract.cpp
    src/ocr/OcrTesseract.h
    src/capture/source/ScreenRecorderService_win.cpp
    src/platform/WindowsMonitor.h
    src/capture/screenshot/ScreenshotPicker_win.cpp
    src/capture/source/AudioEndpoint_win.cpp
    src/capture/source/AudioEndpoint_win.h
  )
  # Windows Graphics Capture and WASAPI feed the shared FFmpeg encoder.
  target_link_libraries(asterviewx_core PRIVATE
    d3d11
    dwmapi
    dxgi
    windowsapp
    ole32
  )
  target_compile_definitions(asterviewx_core PUBLIC
    WINVER=0x0A00
    _WIN32_WINNT=0x0A00
  )
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(XCB REQUIRED IMPORTED_TARGET x11 xcb xcb-xfixes xcb-keysyms)
  pkg_check_modules(PULSE REQUIRED IMPORTED_TARGET libpulse)
  target_sources(asterviewx_core PRIVATE
    src/capture/source/ScreenRecorderService_linux.cpp
    src/capture/screenshot/ScreenshotPicker_x11.cpp
    src/clipboard/ClipboardPlatform_x11.cpp
    src/ocr/OcrTesseract.cpp src/ocr/OcrTesseract.h)
  target_compile_definitions(asterviewx_core PRIVATE ASTER_X11)
  target_link_libraries(asterviewx_core PRIVATE PkgConfig::XCB PkgConfig::PULSE)
else()
  message(FATAL_ERROR "Screen capture currently supports Windows, macOS and Linux.")
endif()

target_include_directories(asterviewx_core PRIVATE ${LIBVLC_INCLUDE_DIRS})
if(MSVC)
  # Source files contain UTF-8 UI strings; MSVC otherwise decodes them using
  # the active Windows code page.
  target_compile_options(asterviewx_core PUBLIC /utf-8 /MP /bigobj)
endif()
target_link_libraries(asterviewx_core PUBLIC
  ${QT_PACKAGE}::Widgets
  ${QT_PACKAGE}::Network
  ${QT_PACKAGE}::OpenGL
  LibVLC::LibVLC
  FFmpeg::avcodec
  FFmpeg::avformat
  FFmpeg::avutil
  FFmpeg::swscale
)

if(TARGET Qt6::OpenGLWidgets)
  target_link_libraries(asterviewx_core PUBLIC Qt6::OpenGLWidgets)
endif()

if(LIBVLC_PLUGIN_DIR)
  target_compile_definitions(asterviewx_core PUBLIC
    ASTERVIEWX_DEFAULT_VLC_PLUGIN_PATH="${LIBVLC_PLUGIN_DIR}")
endif()

if(APPLE)
  option(ASTER_MACOS_DEV "Build with a separate local development profile" OFF)
  set(aster_bundle_id "com.asterviewx.player")
  if(ASTER_MACOS_DEV)
    # Only the signed package gets the final development identifier.
    set(aster_bundle_id "com.asterviewx.player.dev.build")
    target_compile_definitions(asterviewx PRIVATE ASTER_MACOS_DEV)
  endif()
  set_target_properties(asterviewx PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_GUI_IDENTIFIER "${aster_bundle_id}"
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/cmake/Info.plist.in"
    MACOSX_BUNDLE_ICON_FILE "AsterViewX.icns"
    BUILD_RPATH "${LIBVLC_LIBRARY_DIR}"
    INSTALL_RPATH "@executable_path/../Frameworks"
  )
elseif(UNIX)
  set_target_properties(asterviewx PROPERTIES
    BUILD_RPATH "${LIBVLC_LIBRARY_DIR}"
  )
endif()

install(TARGETS asterviewx RUNTIME DESTINATION bin BUNDLE DESTINATION .)
include(cmake/Speech.cmake)

# Show the same module tree in IDEs, excluding generated files and resources.
foreach(target IN ITEMS asterviewx asterviewx_core asterviewx_file_index)
  if(TARGET ${target})
    get_target_property(module_sources ${target} SOURCES)
    list(FILTER module_sources INCLUDE REGEX "^src/")
    source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/src" PREFIX src FILES ${module_sources})
  endif()
endforeach()

if(BUILD_TESTING)
  find_package(${QT_PACKAGE} REQUIRED COMPONENTS Test)
  if(TARGET asterviewx_file_index)
    add_executable(asterviewx_file_search_tests tests/FileSearchTests.cpp resources/player-icons.qrc)
    target_link_libraries(asterviewx_file_search_tests PRIVATE asterviewx_core ${QT_PACKAGE}::Test)
    add_test(NAME file_search COMMAND asterviewx_file_search_tests)
    set_tests_properties(file_search PROPERTIES TIMEOUT 90 ENVIRONMENT
      "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1")
    if(WIN32)
      set_property(TEST file_search APPEND PROPERTY ENVIRONMENT "QT_QPA_FONTDIR=$ENV{SystemRoot}/Fonts")
    endif()
  endif()
  if(APPLE)
    # This is a manual benchmark, never run a full-disk scan as a side effect of ctest.
    add_executable(asterviewx_index_benchmark EXCLUDE_FROM_ALL tests/FileSearchBenchmark.cpp)
    target_link_libraries(asterviewx_index_benchmark PRIVATE asterviewx_file_index)
    add_executable(asterviewx_cache_benchmark EXCLUDE_FROM_ALL tests/FileSearchCacheBenchmark.cpp)
    target_link_libraries(asterviewx_cache_benchmark PRIVATE asterviewx_core)
  endif()
  if(ASTER_SPEECH)
    add_executable(asterviewx_speech_audio_tests tests/SpeechAudioTests.cpp)
    target_link_libraries(asterviewx_speech_audio_tests PRIVATE asterviewx_core ${QT_PACKAGE}::Test)
    add_test(NAME speech_audio COMMAND asterviewx_speech_audio_tests)
    add_executable(asterviewx_speech_tests tests/SpeechTests.cpp resources/player-icons.qrc)
    add_dependencies(asterviewx_speech_tests asterviewx)
    if(APPLE)
      set_target_properties(asterviewx_speech_tests PROPERTIES MACOSX_BUNDLE TRUE)
      target_sources(asterviewx_speech_tests PRIVATE ${speech_files})
    endif()
    target_link_libraries(asterviewx_speech_tests PRIVATE asterviewx_core ${QT_PACKAGE}::Test)
    target_compile_definitions(asterviewx_speech_tests PRIVATE
      SPEECH_SAMPLE="${whisper_source}/samples/jfk.wav"
      SPEECH_MODELS="${speech_root}")
    add_test(NAME speech COMMAND asterviewx_speech_tests)
    set_tests_properties(speech speech_audio PROPERTIES TIMEOUT 120 ENVIRONMENT
      "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1")
    if(WIN32)
      set_property(TEST speech APPEND PROPERTY ENVIRONMENT "QT_QPA_FONTDIR=$ENV{SystemRoot}/Fonts")
    endif()
  endif()
  add_executable(asterviewx_tests tests/MediaTests.cpp resources/player-icons.qrc)
  target_link_libraries(asterviewx_tests PRIVATE asterviewx_core ${QT_PACKAGE}::Test)
  add_executable(asterviewx_scroll_tests tests/ScrollTests.cpp resources/player-icons.qrc)
  target_link_libraries(asterviewx_scroll_tests PRIVATE asterviewx_core ${QT_PACKAGE}::Test)
  add_test(NAME scroll COMMAND asterviewx_scroll_tests)
  set_tests_properties(scroll PROPERTIES TIMEOUT 90 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1")
  if(WIN32)
    set_property(TEST scroll APPEND PROPERTY ENVIRONMENT "QT_QPA_FONTDIR=$ENV{SystemRoot}/Fonts")
  endif()
  add_executable(asterviewx_clipboard_tests tests/ClipboardTests.cpp resources/player-icons.qrc)
  target_link_libraries(asterviewx_clipboard_tests PRIVATE asterviewx_core ${QT_PACKAGE}::Test)
  add_test(NAME clipboard COMMAND asterviewx_clipboard_tests)
  set_tests_properties(clipboard PROPERTIES TIMEOUT 60 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1")
  if(WIN32)
    set_property(TEST clipboard APPEND PROPERTY ENVIRONMENT "QT_QPA_FONTDIR=$ENV{SystemRoot}/Fonts")
    add_executable(asterviewx_clipboard_windows_tests tests/ClipboardWindowsTests.cpp)
    target_link_libraries(asterviewx_clipboard_windows_tests PRIVATE asterviewx_core ${QT_PACKAGE}::Test)
    add_test(NAME clipboard_windows COMMAND asterviewx_clipboard_windows_tests)
    set_tests_properties(clipboard_windows PROPERTIES TIMEOUT 45 SKIP_RETURN_CODE 77
      ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
  endif()
  add_executable(asterviewx_ocr_layout_tests tests/OcrLayoutTests.cpp)
  target_link_libraries(asterviewx_ocr_layout_tests PRIVATE asterviewx_core ${QT_PACKAGE}::Test)
  add_test(NAME ocr_layout COMMAND asterviewx_ocr_layout_tests)
  add_executable(asterviewx_ocr_overlay_tests tests/OcrOverlayTests.cpp)
  target_link_libraries(asterviewx_ocr_overlay_tests PRIVATE asterviewx_core ${QT_PACKAGE}::Test)
  add_test(NAME ocr_overlay COMMAND asterviewx_ocr_overlay_tests)
  add_executable(asterviewx_ocr_viewer_tests tests/OcrViewerTests.cpp resources/player-icons.qrc)
  target_link_libraries(asterviewx_ocr_viewer_tests PRIVATE asterviewx_core ${QT_PACKAGE}::Test)
  add_test(NAME ocr_viewer COMMAND asterviewx_ocr_viewer_tests)
  set_tests_properties(ocr_viewer PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1")
  if(WIN32)
    set_property(TEST ocr_viewer APPEND PROPERTY ENVIRONMENT "QT_QPA_FONTDIR=$ENV{SystemRoot}/Fonts")
    add_executable(asterviewx_ocr_windows_tests tests/OcrWindowsTests.cpp resources/player-icons.qrc)
    target_link_libraries(asterviewx_ocr_windows_tests PRIVATE asterviewx_core ${QT_PACKAGE}::Test)
    add_test(NAME ocr_windows COMMAND asterviewx_ocr_windows_tests)
    set_tests_properties(ocr_windows PROPERTIES TIMEOUT 90 ENVIRONMENT
      "QT_QPA_PLATFORM=offscreen;QT_QPA_FONTDIR=$ENV{SystemRoot}/Fonts;QT_FORCE_STDERR_LOGGING=1")
  endif()
  add_executable(asterviewx_desktop_tests tests/DesktopTests.cpp resources/player-icons.qrc)
  target_link_libraries(asterviewx_desktop_tests PRIVATE asterviewx_core ${QT_PACKAGE}::Test)
  if(QT_PACKAGE STREQUAL "Qt6" AND Qt6Core_VERSION VERSION_GREATER_EQUAL 6.5)
    add_executable(asterviewx_multiscreen_tests tests/MultiScreenTests.cpp resources/player-icons.qrc)
    target_link_libraries(asterviewx_multiscreen_tests PRIVATE asterviewx_core Qt6::Test)
    foreach(layout IN ITEMS horizontal vertical triple)
      set(config "virtual-screens")
      if(NOT layout STREQUAL "horizontal")
        string(APPEND config "-${layout}")
      endif()
      add_test(NAME screenshot_${layout} COMMAND asterviewx_multiscreen_tests)
      # Keep the platform option free of drive-letter colons on Windows.
      set_tests_properties(screenshot_${layout} PROPERTIES TIMEOUT 30
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tests"
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen:configfile=${config}.json;QT_FORCE_STDERR_LOGGING=1")
      if(WIN32)
        set_property(TEST screenshot_${layout} APPEND PROPERTY ENVIRONMENT "QT_QPA_FONTDIR=$ENV{SystemRoot}/Fonts")
      endif()
    endforeach()
  endif()
  set(clipboard_integration_tests clipboardHistoryIntegration settingsPageTabs)
  if(APPLE)
    target_sources(asterviewx_desktop_tests PRIVATE tests/DesktopTests_mac.mm)
    set_target_properties(asterviewx_desktop_tests PROPERTIES OBJCXX_STANDARD 17)
    list(APPEND clipboard_integration_tests macPlayerActivation)
  endif()
  add_test(NAME screenshot_visibility COMMAND asterviewx_desktop_tests
    screenshotKeepsPlayerVisible screenshotHoverColors)
  add_test(NAME scroll_output COMMAND asterviewx_desktop_tests scrollingScreenshotOutput)
  add_test(NAME playback_settings COMMAND asterviewx_desktop_tests playbackSettings)
  add_test(NAME window_frame COMMAND asterviewx_desktop_tests commonWindowFrame)
  if(TARGET asterviewx_file_index)
    add_test(NAME file_search_player COMMAND asterviewx_desktop_tests fileSearchIntegration)
    set_tests_properties(file_search_player PROPERTIES TIMEOUT 45 ENVIRONMENT
      "QT_QPA_PLATFORM=offscreen;ASTERVIEWX_TEST_DESKTOP=1;QT_FORCE_STDERR_LOGGING=1")
    if(WIN32)
      set_property(TEST file_search_player APPEND PROPERTY ENVIRONMENT "QT_QPA_FONTDIR=$ENV{SystemRoot}/Fonts")
    endif()
  endif()
  add_test(NAME clipboard_integration COMMAND asterviewx_desktop_tests ${clipboard_integration_tests})
  set_tests_properties(screenshot_visibility scroll_output playback_settings clipboard_integration window_frame
    PROPERTIES TIMEOUT 60 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;ASTERVIEWX_TEST_DESKTOP=1;QT_FORCE_STDERR_LOGGING=1")
  if(QT_PACKAGE STREQUAL "Qt5")
    # The Qt 5 offscreen plugin compares native grab bounds to logical window bounds.
    set_property(TEST screenshot_visibility APPEND PROPERTY ENVIRONMENT "QT_FONT_DPI=96")
  endif()
  if(WIN32)
    set(menu_platform offscreen)
    if(QT_PACKAGE STREQUAL "Qt6" AND Qt6Core_VERSION VERSION_GREATER_EQUAL 6.5)
      set(menu_platform "offscreen:configfile=virtual-screens.json")
    endif()
    add_test(NAME menu_work_area COMMAND asterviewx_desktop_tests menuWorkArea)
    set_tests_properties(menu_work_area PROPERTIES TIMEOUT 30
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tests"
      ENVIRONMENT "QT_QPA_PLATFORM=${menu_platform};QT_QPA_FONTDIR=$ENV{SystemRoot}/Fonts;ASTERVIEWX_TEST_DESKTOP=1;QT_FORCE_STDERR_LOGGING=1")
    set_property(TEST screenshot_visibility scroll_output playback_settings clipboard_integration window_frame
      APPEND PROPERTY ENVIRONMENT "QT_QPA_FONTDIR=$ENV{SystemRoot}/Fonts")
    target_link_libraries(asterviewx_desktop_tests PRIVATE winmm ole32)
  endif()
  add_executable(asterviewx_soak tests/RecorderSoak.cpp)
  target_link_libraries(asterviewx_soak PRIVATE asterviewx_core)
  add_test(NAME media COMMAND asterviewx_tests)
  set_tests_properties(media PROPERTIES TIMEOUT 120 ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
endif()
