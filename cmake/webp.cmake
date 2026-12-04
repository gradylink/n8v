set(N8V_HAVE_WEBP FALSE)
option(N8V_WEBP "Decode WebP images, with libwebp loaded at runtime if it is there." ON)

if(N8V_WEBP AND NOT EMSCRIPTEN AND NOT N8V_LAZY_LOAD)
  find_library(_N8V_WEBP_LIB NAMES webp libwebp)
  find_library(_N8V_WEBPDEMUX_LIB NAMES webpdemux libwebpdemux)
  if(NOT _N8V_WEBP_LIB OR NOT _N8V_WEBPDEMUX_LIB)
    message(STATUS "[n8v] libwebp not found to link - WebP images are off (N8V_LAZY_LOAD is OFF)")
    set(N8V_WEBP OFF)
  endif()
endif()

if(N8V_WEBP AND NOT EMSCRIPTEN)
  set(N8V_HAVE_WEBP TRUE)
  n8v_add_wrapper(n8v_webp_lazy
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
  n8v_add_wrapper(n8v_webpdemux_lazy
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
