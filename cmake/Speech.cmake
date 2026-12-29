include("${CMAKE_CURRENT_LIST_DIR}/SpeechFiles.cmake")
# Local SDKs, just like FFmpeg/VLC. A fresh checkout can still build the
# existing player without downloading anything. Packages require this option.
if(NOT DEFINED ASTER_SPEECH)
  if(EXISTS "${whisper_source}/CMakeLists.txt")
    set(ASTER_SPEECH ON)
  else()
    message(STATUS "Speech disabled. Run cmake -P scripts/prepare-speech.cmake to enable it.")
  endif()
endif()
if(NOT ASTER_SPEECH)
  return()
endif()
if(NOT EXISTS "${whisper_source}/CMakeLists.txt")
  message(FATAL_ERROR "Missing whisper.cpp. Run cmake -P scripts/prepare-speech.cmake first.")
endif()

enable_language(C)
function(add_speech_engine)
  # Keep vendor options and compiler flags local. No tools, HTTP client,
  # extra DLLs, host-specific instruction selection or Qt autogen in ggml.
  set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
  set(CMAKE_AUTOMOC OFF)
  set(CMAKE_AUTORCC OFF)
  foreach(flag BUILD_SHARED_LIBS WHISPER_BUILD_IS_DEV WHISPER_BUILD_EXAMPLES
      WHISPER_BUILD_SERVER WHISPER_BUILD_TESTS WHISPER_CURL GGML_NATIVE
      GGML_OPENMP GGML_METAL GGML_BLAS GGML_BMI2)
    set(${flag} OFF)
  endforeach()
  add_subdirectory("${whisper_source}" whisper EXCLUDE_FROM_ALL)
endfunction()
add_speech_engine()

set(speech_files "${CMAKE_CURRENT_SOURCE_DIR}/resources/LICENSE-whisper.txt")
foreach(kind tiny vad)
  set(model "${speech_root}/${${kind}_model}")
  file(SHA256 "${model}" actual)
  if(NOT actual STREQUAL ${kind}_sha)
    message(FATAL_ERROR "Missing or damaged model. Check ${model} and run cmake -P scripts/prepare-speech.cmake")
  endif()
  list(APPEND speech_files "${model}")
endforeach()
configure_file(cmake/SpeechModels.h.in SpeechModels.h @ONLY)
target_sources(asterviewx_core PRIVATE src/speech/SpeechAudio.cpp src/speech/SpeechAudio.h
  src/speech/SpeechFocus.cpp src/speech/SpeechFocus.h
  src/speech/SpeechJob.cpp src/speech/SpeechJob.h src/speech/SpeechDialog.cpp src/speech/SpeechDialog.h)
target_compile_definitions(asterviewx_core PUBLIC ASTER_SPEECH)
target_link_libraries(asterviewx_core PRIVATE whisper FFmpeg::swresample)
if(APPLE)
  set_source_files_properties(${speech_files} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/speech)
  target_sources(asterviewx PRIVATE ${speech_files})
else()
  add_custom_command(TARGET asterviewx POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:asterviewx>/speech"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${speech_files} "$<TARGET_FILE_DIR:asterviewx>/speech/"
    VERBATIM)
  if(WIN32)
    install(FILES ${speech_files} DESTINATION bin/speech)
  else()
    install(FILES ${speech_files} DESTINATION share/asterviewx/speech)
  endif()
endif()
