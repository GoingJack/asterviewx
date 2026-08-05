include(FindPackageHandleStandardArgs)

set(VLC_ROOT "" CACHE PATH "Root directory containing the libVLC SDK")

set(_vlc_roots)
if(VLC_ROOT)
  list(APPEND _vlc_roots "${VLC_ROOT}")
endif()
if(DEFINED ENV{VLC_ROOT})
  list(APPEND _vlc_roots "$ENV{VLC_ROOT}")
endif()
if(APPLE)
  list(APPEND _vlc_roots "/Applications/VLC.app/Contents/MacOS" "/opt/homebrew" "/usr/local")
elseif(WIN32)
  # CMake cannot parse an environment-variable reference whose name contains
  # parentheses (for example, ProgramFiles(x86)).  ProgramFiles covers the
  # native installation location; callers can use VLC_ROOT for custom paths.
  if(DEFINED ENV{ProgramFiles})
    list(APPEND _vlc_roots "$ENV{ProgramFiles}/VideoLAN/VLC")
  endif()
else()
  list(APPEND _vlc_roots "/usr" "/usr/local")
endif()

if(APPLE)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
    set(_vlc_arch_dir macOS-arm64)
  else()
    set(_vlc_arch_dir macOS-x64)
  endif()
elseif(WIN32)
  if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(_vlc_arch_dir win64)
  else()
    set(_vlc_arch_dir win32)
  endif()
endif()

set(_vlc_include_hints)
set(_vlc_library_hints)
set(_vlc_plugin_hints)
foreach(_root IN LISTS _vlc_roots)
  list(APPEND _vlc_include_hints
    "${_root}/include"
    "${_root}/include/vlc"
    "${_root}/sdk/include"
    "${_root}/sdk/include/vlc"
  )
  list(APPEND _vlc_library_hints
    "${_root}/lib"
    "${_root}/lib/${_vlc_arch_dir}"
    "${_root}/sdk/lib"
  )
  list(APPEND _vlc_plugin_hints
    "${_root}/plugins"
    "${_root}/lib/${_vlc_arch_dir}/plugins"
  )
endforeach()

find_path(LIBVLC_INCLUDE_DIR NAMES vlc.h libvlc.h HINTS ${_vlc_include_hints})
# VLC's Windows SDK also ships tiny vlc.lib/vlccore.lib placeholder files.
# Prefer the real MSVC import libraries, libvlc.lib and libvlccore.lib.
find_library(LIBVLC_LIBRARY NAMES libvlc vlc HINTS ${_vlc_library_hints})
find_library(LIBVLCCORE_LIBRARY NAMES libvlccore vlccore HINTS ${_vlc_library_hints})
find_path(LIBVLC_PLUGIN_DIR NAMES libdummy_plugin.dylib libdummy_plugin.so libdummy_plugin.dll
  HINTS ${_vlc_plugin_hints} NO_DEFAULT_PATH)

find_package_handle_standard_args(LibVLC REQUIRED_VARS LIBVLC_INCLUDE_DIR LIBVLC_LIBRARY)

if(LibVLC_FOUND AND NOT TARGET LibVLC::LibVLC)
  add_library(LibVLC::LibVLC UNKNOWN IMPORTED)
  set_target_properties(LibVLC::LibVLC PROPERTIES
    IMPORTED_LOCATION "${LIBVLC_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${LIBVLC_INCLUDE_DIR}"
  )
  if(LIBVLCCORE_LIBRARY)
    set_property(TARGET LibVLC::LibVLC APPEND PROPERTY
      INTERFACE_LINK_LIBRARIES "${LIBVLCCORE_LIBRARY}")
  endif()
endif()

set(LIBVLC_INCLUDE_DIRS "${LIBVLC_INCLUDE_DIR}")
get_filename_component(LIBVLC_LIBRARY_DIR "${LIBVLC_LIBRARY}" DIRECTORY)
mark_as_advanced(LIBVLC_INCLUDE_DIR LIBVLC_LIBRARY LIBVLCCORE_LIBRARY LIBVLC_PLUGIN_DIR)
