# These targets can be configured without VLC, FFmpeg or speech models.
add_library(asterviewx_build_options INTERFACE)
target_include_directories(asterviewx_build_options INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src")
if(MSVC)
  target_compile_options(asterviewx_build_options INTERFACE /utf-8 /MP /bigobj)
endif()
if(WIN32)
  target_compile_definitions(asterviewx_build_options INTERFACE WINVER=0x0A00 _WIN32_WINNT=0x0A00)
endif()

add_library(asterviewx_base STATIC
  src/base/FileUtils.cpp
  src/base/FileUtils.h
  src/base/Format.cpp
  src/base/Format.h
)
target_link_libraries(asterviewx_base PUBLIC asterviewx_build_options ${QT_PACKAGE}::Core)

add_library(asterviewx_platform STATIC
  src/platform/GlobalShortcut.cpp
  src/platform/GlobalShortcut.h
)
target_link_libraries(asterviewx_platform PUBLIC asterviewx_build_options ${QT_PACKAGE}::Gui)
if(APPLE)
  target_sources(asterviewx_platform PRIVATE src/platform/MacWindow.h src/platform/MacWindow.mm)
  set_target_properties(asterviewx_platform PROPERTIES OBJCXX_STANDARD 17 OBJCXX_STANDARD_REQUIRED ON)
  set_source_files_properties(src/platform/MacWindow.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  target_link_libraries(asterviewx_platform PRIVATE "-framework AppKit" "-framework Carbon")
elseif(WIN32)
  target_sources(asterviewx_platform PRIVATE src/platform/WindowsMonitor.h)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(XCB_KEYS REQUIRED IMPORTED_TARGET xcb xcb-keysyms)
  target_compile_definitions(asterviewx_platform PRIVATE ASTER_X11)
  target_link_libraries(asterviewx_platform PRIVATE PkgConfig::XCB_KEYS)
endif()

add_library(asterviewx_ui STATIC
  src/ui/AppIcons.cpp
  src/ui/AppIcons.h
  src/ui/AppStyle.cpp
  src/ui/AppStyle.h
  src/ui/controls/AppCheckBox.cpp
  src/ui/controls/AppCheckBox.h
  src/ui/controls/AppControls.cpp
  src/ui/controls/AppControls.h
  src/ui/controls/AppRadioButton.cpp
  src/ui/controls/AppRadioButton.h
  src/ui/controls/AppSlider.cpp
  src/ui/controls/AppSlider.h
  src/ui/feedback/AppToolTip.cpp
  src/ui/feedback/AppToolTip.h
  src/ui/menu/AppMenu.h
  src/ui/views/AppItemView.cpp
  src/ui/views/AppItemView.h
  src/ui/window/CommonWindow.cpp
  src/ui/window/CommonWindow.h
  resources/player-icons.qrc
)
target_link_libraries(asterviewx_ui
  PUBLIC asterviewx_build_options ${QT_PACKAGE}::Widgets
  PRIVATE asterviewx_platform
)
if(WIN32)
  target_sources(asterviewx_ui PRIVATE src/ui/menu/MenuPosition.cpp src/ui/menu/MenuPosition.h)
  target_link_libraries(asterviewx_ui PRIVATE dwmapi)
endif()

add_library(asterviewx_media_common STATIC
  src/media/ImageExport.cpp
  src/media/ImageExport.h
  src/media/MediaTypes.cpp
  src/media/MediaTypes.h
  src/media/PlayerSession.cpp
  src/media/PlayerSession.h
  src/media/library/FolderScanner.cpp
  src/media/library/FolderScanner.h
  src/media/library/LibraryController.cpp
  src/media/library/LibraryController.h
  src/media/library/PlaylistModel.cpp
  src/media/library/PlaylistModel.h
  src/media/library/PlaylistNavigation.cpp
  src/media/library/PlaylistNavigation.h
)
target_link_libraries(asterviewx_media_common PUBLIC asterviewx_base ${QT_PACKAGE}::Gui)

# Mirror the module tree in IDEs, excluding generated files and resources.
function(aster_group_sources)
  foreach(target IN LISTS ARGN)
    if(TARGET ${target})
      get_target_property(module_sources ${target} SOURCES)
      list(FILTER module_sources INCLUDE REGEX "^src/")
      source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/src" PREFIX src FILES ${module_sources})
    endif()
  endforeach()
endfunction()
aster_group_sources(asterviewx_base asterviewx_platform asterviewx_ui asterviewx_media_common)

if(BUILD_TESTING)
  add_executable(asterviewx_ui_tests tests/UiTests.cpp)
  target_link_libraries(asterviewx_ui_tests PRIVATE asterviewx_ui ${QT_PACKAGE}::Test)
  add_test(NAME ui COMMAND asterviewx_ui_tests)
  set_tests_properties(ui PROPERTIES TIMEOUT 30 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1")
  if(WIN32)
    set_property(TEST ui APPEND PROPERTY ENVIRONMENT "QT_QPA_FONTDIR=$ENV{SystemRoot}/Fonts")
  endif()

  add_executable(asterviewx_media_common_tests tests/MediaCommonTests.cpp)
  target_link_libraries(asterviewx_media_common_tests PRIVATE asterviewx_media_common ${QT_PACKAGE}::Test)
  add_test(NAME media_common COMMAND asterviewx_media_common_tests)
  set_tests_properties(media_common PROPERTIES TIMEOUT 30)
endif()
