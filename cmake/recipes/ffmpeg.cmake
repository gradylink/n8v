function(_recipe_ffmpeg_source)
  set(FFMPEG_VERSION "7.1.1")
  if(CL_REQ_VERSION)
    set(FFMPEG_VERSION "${CL_REQ_VERSION}")
  endif()
  cl_set_version("${FFMPEG_VERSION}")

  if(MSVC)
    _catalog_log(FATAL_ERROR "ffmpeg: building FFmpeg from source needs a GNU toolchain (MinGW), not MSVC")
  endif()

  cl_import_source(
    NAME ffmpeg
    DOWNLOAD_ONLY
    URL https://ffmpeg.org/releases/ffmpeg-${FFMPEG_VERSION}.tar.xz
  )
  if(NOT EXISTS "${CL_SOURCE_DIR}/configure")
    _catalog_log(FATAL_ERROR "ffmpeg: configure not found under ${CL_SOURCE_DIR}")
  endif()

  set(_prefix "${CMAKE_BINARY_DIR}/_deps/ffmpeg-install")
  set(_args
    "--prefix=${_prefix}"
    --enable-static --disable-shared --enable-pic
    --disable-programs --disable-doc --disable-debug
    --disable-autodetect
    --disable-avdevice --disable-avfilter --disable-postproc
    --disable-everything
    --enable-network
    --enable-protocol=file,http,https,tcp,tls,httpproxy,crypto,data
    --enable-demuxer=mov,matroska,ogg,mp3,flac,wav,aac,gif,mpegts,m4v,h264,hevc,webm_dash_manifest
    --enable-decoder=aac,aac_latm,opus,vorbis,mp3,mp3float,mp2,flac,alac,pcm_s16le,pcm_s16be,pcm_s24le,pcm_s32le,pcm_f32le,pcm_u8,h264,hevc,vp8,vp9,mpeg4,gif,mjpeg,theora
    --enable-parser=aac,aac_latm,opus,vorbis,flac,mpegaudio,h264,hevc,vp8,vp9,mpeg4video,mjpeg
    --enable-bsf=aac_adtstoasc,h264_mp4toannexb,hevc_mp4toannexb,vp9_superframe_split
    "--cc=${CMAKE_C_COMPILER}"
  )
  if(CMAKE_C_COMPILER_TARGET)
    list(APPEND _args "--extra-cflags=--target=${CMAKE_C_COMPILER_TARGET}" "--extra-ldflags=--target=${CMAKE_C_COMPILER_TARGET}")
  endif()
  if(CMAKE_SYSROOT)
    list(APPEND _args "--sysroot=${CMAKE_SYSROOT}")
  endif()
  if(CMAKE_C_FLAGS)
    list(APPEND _args "--extra-cflags=${CMAKE_C_FLAGS}")
  endif()
  if(CMAKE_EXE_LINKER_FLAGS)
    list(APPEND _args "--extra-ldflags=${CMAKE_EXE_LINKER_FLAGS}")
  endif()
  set(_system_libs "")
  if(APPLE)
    list(APPEND _args --enable-securetransport)
    list(APPEND _system_libs "-framework Security" "-framework CoreFoundation")
    if(CMAKE_OSX_DEPLOYMENT_TARGET)
      list(APPEND _args "--extra-cflags=-mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}" "--extra-ldflags=-mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}")
    endif()
    list(LENGTH CMAKE_OSX_ARCHITECTURES _arch_count)
    if(_arch_count EQUAL 1)
      list(APPEND _args "--arch=${CMAKE_OSX_ARCHITECTURES}" "--extra-cflags=-arch ${CMAKE_OSX_ARCHITECTURES}" "--extra-ldflags=-arch ${CMAKE_OSX_ARCHITECTURES}")
    elseif(_arch_count GREATER 1)
      _catalog_log(FATAL_ERROR "ffmpeg: building FFmpeg from source for several architectures at once isn't supported")
    endif()
  elseif(WIN32)
    list(APPEND _args --enable-schannel)
    list(APPEND _system_libs ws2_32 secur32 bcrypt crypt32 ole32 user32)
  else()
    list(APPEND _system_libs m Threads::Threads)
    find_package(Threads REQUIRED)
  endif()

  if(CMAKE_CROSSCOMPILING)
    if(WIN32)
      set(_target_os mingw32)
    elseif(APPLE)
      set(_target_os darwin)
    elseif(ANDROID)
      set(_target_os android)
    else()
      string(TOLOWER "${CMAKE_SYSTEM_NAME}" _target_os)
    endif()
    list(APPEND _args --enable-cross-compile "--target-os=${_target_os}" "--arch=${CMAKE_SYSTEM_PROCESSOR}")
    foreach(_tool AR RANLIB NM STRIP)
      if(CMAKE_${_tool})
        string(TOLOWER "${_tool}" _flag)
        list(APPEND _args "--${_flag}=${CMAKE_${_tool}}")
      endif()
    endforeach()
    if(CMAKE_CXX_COMPILER)
      list(APPEND _args "--cxx=${CMAKE_CXX_COMPILER}")
    endif()
    find_program(_ffmpeg_host_cc NAMES cc gcc clang)
    if(_ffmpeg_host_cc)
      list(APPEND _args "--host-cc=${_ffmpeg_host_cc}")
    endif()
  endif()

  if(N8V_FFMPEG_CONFIGURE_ARGS)
    separate_arguments(_extra UNIX_COMMAND "${N8V_FFMPEG_CONFIGURE_ARGS}")
    list(APPEND _args ${_extra})
  endif()

  if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64|i[3-6]86|x86)$")
    find_program(_ffmpeg_nasm nasm)
    if(NOT _ffmpeg_nasm)
      _catalog_log(STATUS "ffmpeg: nasm not found - building without x86 assembly (slower decoding)")
      list(APPEND _args --disable-x86asm)
    endif()
  endif()

  find_program(_ffmpeg_make NAMES gmake make mingw32-make REQUIRED)
  include(ProcessorCount)
  ProcessorCount(_jobs)
  if(_jobs EQUAL 0)
    set(_jobs 4)
  endif()

  set(_libs avformat avcodec swscale swresample avutil)
  set(_byproducts "")
  foreach(_lib IN LISTS _libs)
    list(APPEND _byproducts "${_prefix}/lib/lib${_lib}.a")
  endforeach()

  include(ExternalProject)
  ExternalProject_Add(ffmpeg_build
    SOURCE_DIR "${CL_SOURCE_DIR}"
    BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/ffmpeg-build"
    CONFIGURE_COMMAND sh "${CL_SOURCE_DIR}/configure" ${_args}
    BUILD_COMMAND "${_ffmpeg_make}" -j${_jobs}
    INSTALL_COMMAND "${_ffmpeg_make}" install
    BUILD_BYPRODUCTS ${_byproducts}
    LOG_CONFIGURE ON
    LOG_BUILD ON
    LOG_INSTALL ON
    LOG_OUTPUT_ON_FAILURE ON
    USES_TERMINAL_BUILD ON
  )

  file(MAKE_DIRECTORY "${_prefix}/include")
  foreach(_lib IN LISTS _libs)
    add_library(ffmpeg::${_lib} STATIC IMPORTED GLOBAL)
    set_target_properties(ffmpeg::${_lib} PROPERTIES
      IMPORTED_LOCATION "${_prefix}/lib/lib${_lib}.a"
      INTERFACE_INCLUDE_DIRECTORIES "${_prefix}/include"
    )
  endforeach()
  set_property(TARGET ffmpeg::avutil PROPERTY INTERFACE_LINK_LIBRARIES "${_system_libs}")
  set_property(TARGET ffmpeg::swscale PROPERTY INTERFACE_LINK_LIBRARIES ffmpeg::avutil)
  set_property(TARGET ffmpeg::swresample PROPERTY INTERFACE_LINK_LIBRARIES ffmpeg::avutil)
  set_property(TARGET ffmpeg::avcodec PROPERTY INTERFACE_LINK_LIBRARIES ffmpeg::swresample ffmpeg::avutil)
  set_property(TARGET ffmpeg::avformat PROPERTY INTERFACE_LINK_LIBRARIES ffmpeg::avcodec ffmpeg::avutil)

  add_library(ffmpeg INTERFACE)
  target_link_libraries(ffmpeg INTERFACE ffmpeg::avformat ffmpeg::avcodec ffmpeg::swscale ffmpeg::swresample ffmpeg::avutil)
endfunction()
