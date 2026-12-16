set(N8V_HAVE_WEBP FALSE)
option(N8V_WEBP "Decode WebP images, with libwebp loaded at runtime if it is there." ON)

set(_N8V_WEBP_DIRECT "")
if(N8V_WEBP AND NOT EMSCRIPTEN)
  find_library(_N8V_WEBP_LIB NAMES webp libwebp)
  find_library(_N8V_WEBPDEMUX_LIB NAMES webpdemux libwebpdemux)
  set(_N8V_WEBP_SHARED_ONLY FALSE)
  if(_N8V_WEBP_LIB AND NOT N8V_LAZY_LOAD AND N8V_PREFER_STATIC AND N8V_SOURCE_FALLBACK AND NOT _N8V_WEBP_LIB MATCHES "\\.(a|lib)$")
    set(_N8V_WEBP_SHARED_ONLY TRUE)
  endif()
  if(NOT _N8V_WEBP_LIB OR NOT _N8V_WEBPDEMUX_LIB OR _N8V_WEBP_SHARED_ONLY)
    if(N8V_SOURCE_FALLBACK)
      if(_N8V_WEBP_SHARED_ONLY)
        message(STATUS "[n8v] libwebp is only installed as a shared library - building it from source to link it in")
      else()
        message(STATUS "[n8v] libwebp isn't installed - building it from source")
      endif()
      cl_add_dep(libwebp STATIC OPTIONS "WEBP_BUILD_EXTRAS" "OFF")
      set(_N8V_WEBP_LIB webp)
      set(_N8V_WEBPDEMUX_LIB webpdemux)
      set(_N8V_WEBP_DIRECT DIRECT)
    elseif(NOT N8V_LAZY_LOAD)
      message(STATUS "[n8v] libwebp not found to link - WebP images are off (N8V_LAZY_LOAD is OFF; N8V_SOURCE_FALLBACK builds it)")
      set(N8V_WEBP OFF)
    endif()
  endif()
endif()

if(N8V_WEBP AND NOT EMSCRIPTEN)
  set(N8V_HAVE_WEBP TRUE)
  n8v_add_wrapper(n8v_webp_lazy ${_N8V_WEBP_DIRECT}
    LINK "${_N8V_WEBP_LIB}"
    LIBRARY_NAMES
      "libwebp.so.7"
      "libwebp.so"
      "libwebp.7.dylib"
      "libwebp.dylib"
      "libwebp-7.dll"
      "libwebp.dll"
    SYMBOLS
      WebPDecodeRGBA
      WebPFree
    REPLACE_PREFIX WebP n8v_WebP
  )
  n8v_add_wrapper(n8v_webpdemux_lazy ${_N8V_WEBP_DIRECT}
    LINK "${_N8V_WEBPDEMUX_LIB}" "${_N8V_WEBP_LIB}"
    LIBRARY_NAMES
      "libwebpdemux.so.2"
      "libwebpdemux.so"
      "libwebpdemux.2.dylib"
      "libwebpdemux.dylib"
      "libwebpdemux-2.dll"
      "libwebpdemux.dll"
    SYMBOLS
      WebPAnimDecoderOptionsInitInternal
      WebPAnimDecoderNewInternal
      WebPAnimDecoderGetInfo
      WebPAnimDecoderGetNext
      WebPAnimDecoderDelete
    REPLACE_PREFIX WebP n8v_WebP
  )
endif()
