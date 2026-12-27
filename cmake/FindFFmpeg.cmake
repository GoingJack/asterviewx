include(FindPackageHandleStandardArgs)

set(FFMPEG_ROOT "" CACHE PATH "Root directory containing an FFmpeg SDK")

set(_ffmpeg_roots)
if(FFMPEG_ROOT)
  list(APPEND _ffmpeg_roots "${FFMPEG_ROOT}")
endif()
if(DEFINED ENV{FFMPEG_ROOT})
  list(APPEND _ffmpeg_roots "$ENV{FFMPEG_ROOT}")
endif()

find_path(FFMPEG_INCLUDE_DIR NAMES libavcodec/avcodec.h
  HINTS ${_ffmpeg_roots} PATH_SUFFIXES include)

foreach(_component IN ITEMS avcodec avformat avutil swscale swresample)
  find_library(FFMPEG_${_component}_LIBRARY NAMES ${_component}
    HINTS ${_ffmpeg_roots} PATH_SUFFIXES lib)
endforeach()

set(FFmpeg_FIND_REQUIRED TRUE)
find_package_handle_standard_args(FFmpeg REQUIRED_VARS
  FFMPEG_INCLUDE_DIR
  FFMPEG_avcodec_LIBRARY
  FFMPEG_avformat_LIBRARY
  FFMPEG_avutil_LIBRARY
  FFMPEG_swscale_LIBRARY
  FFMPEG_swresample_LIBRARY)

if(FFmpeg_FOUND)
  foreach(_component IN ITEMS avcodec avformat avutil swscale swresample)
    if(NOT TARGET FFmpeg::${_component})
      add_library(FFmpeg::${_component} UNKNOWN IMPORTED)
      set_target_properties(FFmpeg::${_component} PROPERTIES
        IMPORTED_LOCATION "${FFMPEG_${_component}_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${FFMPEG_INCLUDE_DIR}")
    endif()
  endforeach()
endif()

mark_as_advanced(FFMPEG_INCLUDE_DIR FFMPEG_avcodec_LIBRARY FFMPEG_avformat_LIBRARY
  FFMPEG_avutil_LIBRARY FFMPEG_swscale_LIBRARY FFMPEG_swresample_LIBRARY)
