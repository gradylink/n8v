cmake_minimum_required(VERSION 3.18)
project(n8v VERSION 0.1.0 LANGUAGES CXX C)
if(APPLE)
  enable_language(OBJC OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(CL_DISABLE_system_clay TRUE CACHE BOOL "" FORCE)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/cl-bootstrap.cmake)
set(N8V_PATCH_DIR "${CMAKE_CURRENT_SOURCE_DIR}/cmake/patches")
cl_repo()
cl_repo("${CMAKE_CURRENT_SOURCE_DIR}/cmake/recipes")

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/lzy-bootstrap.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/lazy_wrapper.cmake)

function(n8v_restrict_to_build_interface TARGET_NAME)
  get_target_property(_n8v_rtbi_includes ${TARGET_NAME} INTERFACE_INCLUDE_DIRECTORIES)
  if(NOT _n8v_rtbi_includes)
    return()
  endif()
  set(_n8v_rtbi_wrapped "")
  foreach(_n8v_rtbi_dir ${_n8v_rtbi_includes})
    list(APPEND _n8v_rtbi_wrapped "$<BUILD_INTERFACE:${_n8v_rtbi_dir}>")
  endforeach()
  set_target_properties(${TARGET_NAME} PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${_n8v_rtbi_wrapped}")
endfunction()

function(n8v_export_dependency_closure TARGET_NAME)
  if(NOT TARGET ${TARGET_NAME})
    return()
  endif()
  get_property(_n8v_visited GLOBAL PROPERTY "_N8V_EXPORT_VISITED_${TARGET_NAME}")
  if(_n8v_visited)
    return()
  endif()
  set_property(GLOBAL PROPERTY "_N8V_EXPORT_VISITED_${TARGET_NAME}" TRUE)

  get_target_property(_n8v_alias_of ${TARGET_NAME} ALIASED_TARGET)
  if(_n8v_alias_of)
    n8v_export_dependency_closure(${_n8v_alias_of})
    return()
  endif()

  get_target_property(_n8v_imported ${TARGET_NAME} IMPORTED)
  if(_n8v_imported)
    set_property(GLOBAL APPEND PROPERTY N8V_EXTERNAL_LINK_TARGETS "${TARGET_NAME}")
    if(TARGET_NAME MATCHES "^PkgConfig::(.+)$")
      set_property(GLOBAL APPEND PROPERTY N8V_FIND_PKGCONFIG_MODULES "${CMAKE_MATCH_1}")
    else()
      string(REGEX REPLACE "::.*" "" _n8v_pkg_guess "${TARGET_NAME}")
      set_property(GLOBAL APPEND PROPERTY N8V_FIND_DEPENDENCY_PACKAGES "${_n8v_pkg_guess}")
    endif()
    return()
  endif()

  n8v_restrict_to_build_interface(${TARGET_NAME})
  install(TARGETS ${TARGET_NAME} EXPORT n8vTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}/n8v)
  set_property(GLOBAL APPEND PROPERTY N8V_EXPORTED_DEP_TARGETS "n8v::${TARGET_NAME}")

  foreach(_n8v_prop INTERFACE_LINK_LIBRARIES LINK_LIBRARIES)
    get_target_property(_n8v_libs ${TARGET_NAME} ${_n8v_prop})
    if(_n8v_libs)
      foreach(_n8v_lib ${_n8v_libs})
        if(TARGET ${_n8v_lib})
          n8v_export_dependency_closure(${_n8v_lib})
        endif()
      endforeach()
    endif()
    unset(_n8v_libs)
  endforeach()
endfunction()

if(NOT EMSCRIPTEN)
  if(NOT DEFINED _N8V_SDL2_INCLUDE_DIRS)
    if(NOT N8V_LAZY_LOAD)
      cl_add_dep(SDL2 STATIC OPTIONS "SDL_TEST" "OFF")
    elseif(WIN32)
      cl_add_dep(SDL2 SHARED)
    else()
      cl_add_dep(SDL2)
    endif()
    get_target_property(_N8V_SDL2_INCLUDE_DIRS deps::SDL2 INTERFACE_INCLUDE_DIRECTORIES)
    if(NOT _N8V_SDL2_INCLUDE_DIRS)
      set(_N8V_SDL2_INCLUDE_DIRS "")
    endif()
    set(_n8v_sdl2_dirs ${_N8V_SDL2_INCLUDE_DIRS})
    foreach(_n8v_sdl2_dir ${_N8V_SDL2_INCLUDE_DIRS})
      foreach(_n8v_sdl2_candidate "${_n8v_sdl2_dir}/SDL2" "${_n8v_sdl2_dir}/..")
        if(EXISTS "${_n8v_sdl2_candidate}/SDL.h" OR EXISTS "${_n8v_sdl2_candidate}/SDL2/SDL.h")
          get_filename_component(_n8v_sdl2_candidate "${_n8v_sdl2_candidate}" ABSOLUTE)
          list(APPEND _n8v_sdl2_dirs "${_n8v_sdl2_candidate}")
        endif()
      endforeach()
    endforeach()
    list(REMOVE_DUPLICATES _n8v_sdl2_dirs)
    set(_N8V_SDL2_INCLUDE_DIRS ${_n8v_sdl2_dirs})
  endif()

  set(_n8v_sdl2_names "libSDL2-2.0.so.0" "libSDL2-2.0.so" "libSDL2.so" "libSDL2.dylib" "SDL2.dll")
  if(APPLE)
    list(APPEND _n8v_sdl2_names
      "libSDL2-2.0.0.dylib"
      "/opt/homebrew/lib/libSDL2.dylib"
      "/opt/homebrew/lib/libSDL2-2.0.0.dylib"
      "/usr/local/lib/libSDL2.dylib"
      "/usr/local/lib/libSDL2-2.0.0.dylib"
      "/opt/local/lib/libSDL2.dylib"
    )
  endif()
  n8v_add_wrapper(sdl2_lazy
    LINK deps::SDL2
    LIBRARY_NAMES
      ${_n8v_sdl2_names}
    SYMBOLS
      SDL_Init
      SDL_Quit
      SDL_GetError
      SDL_CreateWindow
      SDL_DestroyWindow
      SDL_CreateRenderer
      SDL_DestroyRenderer
      SDL_GL_SetAttribute
      SDL_SetRenderDrawColor
      SDL_SetRenderDrawBlendMode
      SDL_RenderClear
      SDL_RenderFillRect
      SDL_RenderPresent
      SDL_PollEvent
      SDL_GetWindowSize
      SDL_RaiseWindow
      SDL_RestoreWindow
      SDL_CreateTexture
      SDL_DestroyTexture
      SDL_SetTextureBlendMode
      SDL_SetHint
      SDL_UpdateTexture
      SDL_RenderCopy
      SDL_RenderGeometry
      SDL_RenderDrawLine
      SDL_RenderSetClipRect
      SDL_IntersectRect
      SDL_CreateSystemCursor
      SDL_SetCursor
      SDL_FreeCursor
      SDL_StartTextInput
      SDL_StopTextInput
      SDL_GetClipboardText
      SDL_SetClipboardText
      SDL_free
      SDL_GetTicks
      SDL_SetTextureAlphaMod
      SDL_SetTextureColorMod
      SDL_ShowMessageBox
      SDL_GetModState
      SDL_GetWindowFlags
      SDL_GetWindowDisplayIndex
      SDL_GetDisplayDPI
      SDL_GetRendererOutputSize
      SDL_RenderSetScale
      SDL_RenderCopyF
      SDL_SetWindowSize
      SDL_SetWindowPosition
      SDL_InitSubSystem
      SDL_QuitSubSystem
      SDL_OpenAudioDevice
      SDL_PauseAudioDevice
      SDL_CloseAudioDevice
  )
  target_include_directories(sdl2_lazy PUBLIC ${_N8V_SDL2_INCLUDE_DIRS})
  if(TARGET sdl_headers_copy)
    add_dependencies(sdl2_lazy sdl_headers_copy)
  endif()
endif()

cl_import_source(
  NAME bundle_cmake
  DOWNLOAD_ONLY
  REPO https://github.com/gradylink/bundle.cmake.git
  REF 01f64897efe84f97033293edc3aa5a6b5e6296c0
)
include("${CL_SOURCE_DIR}/cmake/bundle.cmake")

set(_N8V_FONT_STAGE "${CMAKE_CURRENT_BINARY_DIR}/n8v_fonts")

cl_import_source(
  NAME dejavu_fonts
  DOWNLOAD_ONLY
  URL https://github.com/dejavu-fonts/dejavu-fonts/releases/download/version_2_37/dejavu-fonts-ttf-2.37.tar.bz2
)
foreach(_face DejaVuSans DejaVuSans-Bold DejaVuSans-Oblique DejaVuSans-BoldOblique)
  configure_file("${CL_SOURCE_DIR}/ttf/${_face}.ttf" "${_N8V_FONT_STAGE}/${_face}.ttf" COPYONLY)
endforeach()

cl_import_source(
  NAME roboto_fonts
  DOWNLOAD_ONLY
  URL https://github.com/googlefonts/roboto/releases/download/v2.138/roboto-unhinted.zip
)
foreach(_face Roboto-Regular Roboto-Bold Roboto-Italic Roboto-BoldItalic)
  configure_file("${CL_SOURCE_DIR}/${_face}.ttf" "${_N8V_FONT_STAGE}/${_face}.ttf" COPYONLY)
endforeach()

cl_import_source(
  NAME inter_fonts
  DOWNLOAD_ONLY
  URL https://github.com/rsms/inter/releases/download/v3.19/Inter-3.19.zip
)
foreach(_face Inter-Regular Inter-Bold Inter-Italic Inter-BoldItalic)
  configure_file("${CL_SOURCE_DIR}/Inter Hinted for Windows/Desktop/${_face}.ttf" "${_N8V_FONT_STAGE}/${_face}.ttf" COPYONLY)
endforeach()

cl_import_source(
  NAME selawik_fonts
  DOWNLOAD_ONLY
  URL https://github.com/microsoft/Selawik/releases/download/1.01/Selawik_Release.zip
)
configure_file("${CL_SOURCE_DIR}/selawk.ttf" "${_N8V_FONT_STAGE}/Selawik-Regular.ttf" COPYONLY)
configure_file("${CL_SOURCE_DIR}/selawkb.ttf" "${_N8V_FONT_STAGE}/Selawik-Bold.ttf" COPYONLY)

set(_N8V_NOTO_REV 0e03236297f1d4827976821753e93efc2bce365a)
foreach(_noto
    "NotoSans|NotoSans-Regular|478c558ea716033cd60c03438f628dfa75694dcf6b5f6d505a2f05fd2b4f3823"
    "NotoSansSymbols|NotoSansSymbols-Regular|d0e98e9a2c046594c5021437273943be7e79e0fd980fde125279e22302212595"
    "NotoSansSymbols2|NotoSansSymbols2-Regular|c4a0a80f0041ce4be81e2478faad22776d23edb98ae3f0d19bd37044820ecf9d"
    "NotoSansMath|NotoSansMath-Regular|d51afd5739c7ba6c44fcab35a88160e25dfb69a2d4ad0bd99533f8d894af1f96")
  string(REPLACE "|" ";" _noto_parts "${_noto}")
  list(GET _noto_parts 0 _noto_family)
  list(GET _noto_parts 1 _noto_face)
  list(GET _noto_parts 2 _noto_hash)
  if(NOT EXISTS "${_N8V_FONT_STAGE}/${_noto_face}.ttf")
    file(DOWNLOAD
      "https://github.com/notofonts/notofonts.github.io/raw/${_N8V_NOTO_REV}/fonts/${_noto_family}/hinted/ttf/${_noto_face}.ttf"
      "${_N8V_FONT_STAGE}/${_noto_face}.ttf"
      EXPECTED_HASH SHA256=${_noto_hash}
      STATUS _noto_status)
    list(GET _noto_status 0 _noto_code)
    if(NOT _noto_code EQUAL 0)
      file(REMOVE "${_N8V_FONT_STAGE}/${_noto_face}.ttf")
      message(FATAL_ERROR "[n8v] couldn't download ${_noto_face}.ttf: ${_noto_status}")
    endif()
  endif()
endforeach()

if(NOT EXISTS "${_N8V_FONT_STAGE}/NotoSansCJKsc-Regular.otf")
  file(DOWNLOAD
    "https://github.com/notofonts/noto-cjk/raw/f8d157532fbfaeda587e826d4cd5b21a49186f7c/Sans/OTF/SimplifiedChinese/NotoSansCJKsc-Regular.otf"
    "${_N8V_FONT_STAGE}/NotoSansCJKsc-Regular.otf"
    EXPECTED_HASH SHA256=2c76254f6fc379fddfce0a7e84fb5385bb135d3e399294f6eeb6680d0365b74b
    STATUS _noto_status)
  list(GET _noto_status 0 _noto_code)
  if(NOT _noto_code EQUAL 0)
    file(REMOVE "${_N8V_FONT_STAGE}/NotoSansCJKsc-Regular.otf")
    message(FATAL_ERROR "[n8v] couldn't download NotoSansCJKsc-Regular.otf: ${_noto_status}")
  endif()
endif()

bundle_add(n8v_fonts
  BASE_DIR "${_N8V_FONT_STAGE}"
  DIRECTORIES "${_N8V_FONT_STAGE}"
)

set(_N8V_ICON_STAGE "${CMAKE_CURRENT_BINARY_DIR}/n8v_icons")

function(_n8v_sparse_import name repo ref out_var)
  set(_dir "${CMAKE_CURRENT_BINARY_DIR}/n8v_icon_src/${name}")
  string(SHA256 _stamp "${repo}\n${ref}\n${ARGN}")
  set(_old "")
  if(EXISTS "${_dir}/.n8v-stamp")
    file(READ "${_dir}/.n8v-stamp" _old)
  endif()
  if(NOT "${_old}" STREQUAL "${_stamp}")
    find_program(_N8V_GIT git REQUIRED)
    file(REMOVE_RECURSE "${_dir}")
    file(MAKE_DIRECTORY "${_dir}")
    set(_patterns "")
    foreach(_f ${ARGN})
      string(APPEND _patterns "/${_f}\n")
    endforeach()
    file(WRITE "${_dir}/.n8v-patterns" "${_patterns}")
    foreach(_step
      "init"
      "remote;add;origin;${repo}"
      "sparse-checkout;set;--no-cone;--stdin"
      "fetch;--depth;1;--filter=blob:none;origin;${ref}"
      "checkout;FETCH_HEAD"
    )
      set(_input "")
      if(_step MATCHES "^sparse-checkout")
        set(_input INPUT_FILE "${_dir}/.n8v-patterns")
      endif()
      execute_process(
        COMMAND "${_N8V_GIT}" ${_step}
        WORKING_DIRECTORY "${_dir}"
        RESULT_VARIABLE _rc
        OUTPUT_QUIET ERROR_VARIABLE _err
        ${_input}
      )
      if(NOT _rc EQUAL 0)
        file(REMOVE_RECURSE "${_dir}")
        message(FATAL_ERROR "[n8v] git ${_step} failed for ${repo}: ${_err}")
      endif()
    endforeach()
    file(WRITE "${_dir}/.n8v-stamp" "${_stamp}")
  endif()
  set(${out_var} "${_dir}" PARENT_SCOPE)
endfunction()

function(_n8v_raw_import name slug ref out_var)
  set(_dir "${CMAKE_CURRENT_BINARY_DIR}/n8v_icon_src/${name}")
  foreach(_f ${ARGN})
    if(NOT EXISTS "${_dir}/${_f}")
      string(REPLACE " " "%20" _url_path "${_f}")
      file(
        DOWNLOAD "https://raw.githubusercontent.com/${slug}/${ref}/${_url_path}" "${_dir}/${_f}"
        TLS_VERIFY ON
        STATUS _status
      )
      list(GET _status 0 _rc)
      if(NOT _rc EQUAL 0)
        file(REMOVE "${_dir}/${_f}")
        message(FATAL_ERROR "[n8v] Could not fetch ${_f} from ${slug}: ${_status}")
      endif()
    endif()
  endforeach()
  set(${out_var} "${_dir}" PARENT_SCOPE)
endfunction()

set(_N8V_PLAIN_ICONS
  "settings:settings" "search:search" "check:check" "close:x" "menu:menu"
  "add:plus" "remove:minus" "delete:trash" "edit:pencil" "copy:copy"
  "download:download" "upload:upload" "refresh:refresh-cw" "share:share-2"
  "star:star" "heart:heart" "home:house" "info:info" "warning:triangle-exclamation-point"
  "error:circle-exclamation-point" "notification:bell" "notification-off:bell-off" "calendar:calendar" "clock:clock"
  "mail:mail" "folder:folder" "file:file" "image:image" "link:link" "lock:lock"
  "unlock:lock-open" "visibility:eye" "visibility-off:eye-off" "wifi:wifi"
  "volume:volume-2" "mute:volume-x" "play:play" "pause:pause" "fullscreen:maximize" "fullscreen-exit:minimize" "chevron-left:chevron-left" "chevron-right:chevron-right"
  "chevron-up:chevron-up" "chevron-down:chevron-down" "arrow-left:arrow-left"
  "arrow-right:arrow-right" "arrow-up:arrow-up" "arrow-down:arrow-down"
  "external-link:external-link" "user:user" "pin:pin" "mention:at-sign"
)
set(_files "")
foreach(_pair ${_N8V_PLAIN_ICONS})
  string(REPLACE ":" ";" _pair "${_pair}")
  list(GET _pair 1 _src)
  list(APPEND _files "icons/${_src}.svg")
endforeach()
_n8v_sparse_import(lucide_icons https://github.com/lucide-icons/lucide.git main _src_dir ${_files})
foreach(_pair ${_N8V_PLAIN_ICONS})
  string(REPLACE ":" ";" _pair "${_pair}")
  list(GET _pair 0 _name)
  list(GET _pair 1 _src)
  configure_file("${_src_dir}/icons/${_src}.svg" "${_N8V_ICON_STAGE}/plain/${_name}.svg" COPYONLY)
endforeach()

set(_N8V_CUPERTINO_ICONS
  "settings:settings" "search:search" "check:check" "close:x" "menu:menu"
  "add:plus" "remove:minus" "delete:trash" "edit:pencil" "copy:copy"
  "download:download" "upload:upload" "refresh:refresh" "share:share-2"
  "star:star" "heart:heart" "home:home" "info:info-circle" "warning:alert-triangle"
  "error:alert-circle" "notification:bell" "notification-off:bell-off" "calendar:calendar" "clock:clock"
  "mail:mail" "folder:folder" "file:file" "image:photo" "link:link" "lock:lock"
  "unlock:lock-open" "visibility:eye" "visibility-off:eye-off" "wifi:wifi"
  "volume:volume-2" "mute:volume-off" "play:player-play" "pause:player-pause" "fullscreen:maximize" "fullscreen-exit:minimize" "chevron-left:chevron-left" "chevron-right:chevron-right"
  "chevron-up:chevron-up" "chevron-down:chevron-down" "arrow-left:arrow-left"
  "arrow-right:arrow-right" "arrow-up:arrow-up" "arrow-down:arrow-down"
  "external-link:external-link" "user:user" "pin:pin" "mention:at"
)
set(_files "")
foreach(_pair ${_N8V_CUPERTINO_ICONS})
  string(REPLACE ":" ";" _pair "${_pair}")
  list(GET _pair 1 _src)
  list(APPEND _files "icons/outline/${_src}.svg")
endforeach()
_n8v_sparse_import(tabler_icons https://github.com/tabler/tabler-icons.git main _src_dir ${_files})
foreach(_pair ${_N8V_CUPERTINO_ICONS})
  string(REPLACE ":" ";" _pair "${_pair}")
  list(GET _pair 0 _name)
  list(GET _pair 1 _src)
  configure_file("${_src_dir}/icons/outline/${_src}.svg" "${_N8V_ICON_STAGE}/cupertino/${_name}.svg" COPYONLY)
endforeach()

set(_N8V_MATERIAL_ICONS
  "settings:settings" "search:search" "check:check" "close:close" "menu:menu"
  "add:add" "remove:remove" "delete:delete" "edit:edit" "copy:content_copy"
  "download:download" "upload:upload" "refresh:refresh" "share:share"
  "star:star" "heart:favorite" "home:home" "info:info" "warning:warning"
  "error:error" "notification:notifications" "notification-off:notifications_off" "calendar:calendar_today" "clock:schedule"
  "mail:mail" "folder:folder" "file:description" "image:image" "link:link" "lock:lock"
  "unlock:lock_open" "visibility:visibility" "visibility-off:visibility_off" "wifi:wifi"
  "volume:volume_up" "mute:volume_off" "play:play_arrow" "pause:pause" "fullscreen:fullscreen" "fullscreen-exit:fullscreen_exit" "chevron-left:chevron_left" "chevron-right:chevron_right"
  "chevron-up:expand_less" "chevron-down:expand_more" "arrow-left:arrow_back"
  "arrow-right:arrow_forward" "arrow-up:arrow_upward" "arrow-down:arrow_downward"
  "external-link:open_in_new" "user:person" "pin:keep" "mention:alternate_email"
)
set(_files "")
foreach(_pair ${_N8V_MATERIAL_ICONS})
  string(REPLACE ":" ";" _pair "${_pair}")
  list(GET _pair 1 _src)
  list(APPEND _files "symbols/web/${_src}/materialsymbolsoutlined/${_src}_24px.svg")
endforeach()
# The material repo's tree alone is several hundred MB, so fetch its files individually instead
_n8v_raw_import(material_icons google/material-design-icons master _src_dir ${_files})
foreach(_pair ${_N8V_MATERIAL_ICONS})
  string(REPLACE ":" ";" _pair "${_pair}")
  list(GET _pair 0 _name)
  list(GET _pair 1 _src)
  configure_file(
    "${_src_dir}/symbols/web/${_src}/materialsymbolsoutlined/${_src}_24px.svg"
    "${_N8V_ICON_STAGE}/material/${_name}.svg"
    COPYONLY
  )
endforeach()

set(_N8V_FLUENT_ICONS
  "settings:Settings:settings" "search:Search:search" "check:Checkmark:checkmark"
  "close:Dismiss:dismiss" "menu:Line Horizontal 3:line_horizontal_3" "add:Add:add"
  "remove:Subtract:subtract" "delete:Delete:delete" "edit:Edit:edit" "copy:Copy:copy"
  "download:Arrow Download:arrow_download" "upload:Arrow Upload:arrow_upload"
  "refresh:Arrow Sync:arrow_sync" "share:Share:share" "star:Star:star" "heart:Heart:heart"
  "home:Home:home" "info:Info:info" "warning:Warning:warning" "error:Error Circle:error_circle"
  "notification:Alert:alert" "notification-off:Alert Off:alert_off" "calendar:Calendar:calendar" "clock:Clock:clock" "mail:Mail:mail"
  "folder:Folder:folder" "file:Document:document" "image:Image:image" "link:Link:link"
  "lock:Lock Closed:lock_closed" "unlock:Lock Open:lock_open" "visibility:Eye:eye"
  "visibility-off:Eye Off:eye_off" "wifi:WiFi 1:wifi_1" "volume:Speaker 2:speaker_2" "mute:Speaker Mute:speaker_mute"
  "play:Play:play" "pause:Pause:pause" "fullscreen:Full Screen Maximize:full_screen_maximize" "fullscreen-exit:Full Screen Minimize:full_screen_minimize"
  "chevron-left:Chevron Left:chevron_left" "chevron-right:Chevron Right:chevron_right"
  "chevron-up:Chevron Up:chevron_up" "chevron-down:Chevron Down:chevron_down"
  "arrow-left:Arrow Left:arrow_left" "arrow-right:Arrow Right:arrow_right"
  "arrow-up:Arrow Up:arrow_up" "arrow-down:Arrow Down:arrow_down" "external-link:Open:open"
  "user:Person:person" "pin:Pin:pin" "mention:Mention:mention"
)
set(_files "")
foreach(_triple ${_N8V_FLUENT_ICONS})
  string(REPLACE ":" ";" _triple "${_triple}")
  list(GET _triple 1 _dir)
  list(GET _triple 2 _src)
  list(APPEND _files "assets/${_dir}/SVG/ic_fluent_${_src}_24_regular.svg")
endforeach()
_n8v_sparse_import(fluent_icons https://github.com/microsoft/fluentui-system-icons.git main _src_dir ${_files})
foreach(_triple ${_N8V_FLUENT_ICONS})
  string(REPLACE ":" ";" _triple "${_triple}")
  list(GET _triple 0 _name)
  list(GET _triple 1 _dir)
  list(GET _triple 2 _src)
  configure_file(
    "${_src_dir}/assets/${_dir}/SVG/ic_fluent_${_src}_24_regular.svg"
    "${_N8V_ICON_STAGE}/fluent/${_name}.svg"
    COPYONLY
  )
endforeach()

bundle_add(n8v_icons
  BASE_DIR "${_N8V_ICON_STAGE}"
  DIRECTORIES "${_N8V_ICON_STAGE}"
)

if(NOT EMSCRIPTEN)
  include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/backends/gtk4.cmake")
  include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/backends/qt.cmake")
  include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/backends/ftxui.cmake")
  include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/backends/winui3.cmake")
  include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/backends/cocoa.cmake")
endif()
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/backends/html.cmake")

# Qt can't draw the SVG-in-OpenType emoji fonts which have become the standard on some systems, and the SDL2 backend only has a grayscale glyph atlas
if(N8V_HAVE_QT OR TRUE)
  set(_N8V_EMOJI_STAGE "${CMAKE_CURRENT_BINARY_DIR}/n8v_emoji")
  set(_N8V_EMOJI_FONT "${_N8V_EMOJI_STAGE}/Twemoji.Mozilla.ttf")
  if(NOT EXISTS "${_N8V_EMOJI_FONT}")
    file(
      DOWNLOAD "https://github.com/mozilla/twemoji-colr/releases/download/v0.7.0/Twemoji.Mozilla.ttf" "${_N8V_EMOJI_FONT}"
      EXPECTED_HASH SHA256=6d90152ee0d29e82fe2a87793af5aa4b7ad13e6538360889e141e81ed299ee8e
      TLS_VERIFY ON
      STATUS _N8V_EMOJI_STATUS
    )
    list(GET _N8V_EMOJI_STATUS 0 _N8V_EMOJI_CODE)
    if(NOT _N8V_EMOJI_CODE EQUAL 0)
      file(REMOVE "${_N8V_EMOJI_FONT}")
      message(WARNING "[n8v] Could not fetch the Twemoji font (${_N8V_EMOJI_STATUS}); the Qt and SDL2 backends will only show emoji the system can draw.")
    endif()
  endif()
  if(EXISTS "${_N8V_EMOJI_FONT}")
    bundle_add(n8v_emoji
      BASE_DIR "${_N8V_EMOJI_STAGE}"
      DIRECTORIES "${_N8V_EMOJI_STAGE}"
    )
  endif()
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Debug" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
  option(N8V_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" ON)
else()
  option(N8V_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
endif()

if(N8V_SANITIZE AND (MSVC OR (WIN32 AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")))
  message(STATUS "[n8v] N8V_SANITIZE requested but the -fsanitize flags are not supported by this Windows toolchain - skipping sanitizers")
  set(N8V_SANITIZE OFF)
endif()

if(N8V_SANITIZE AND N8V_HAVE_QT)
  message(STATUS "[n8v] N8V_SANITIZE requested but Qt is enabled (incompatible lzy RTTI shims) - skipping sanitizers")
  set(N8V_SANITIZE OFF)
endif()

if(N8V_SANITIZE)
  message(STATUS "[n8v] Sanitizers enabled (ASan + UBSan)")
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dialogs.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/webp.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/ffmpeg.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/mpv.cmake")

set(N8V_SOURCES
  ${N8V_DIALOG_SOURCES}
  source/core/clay_impl.cpp
  source/core/open_url.cpp
  source/core/ui_core.cpp
  source/core/ui_core_c_api.cpp
  source/core/n8v_ffi.c
  source/core/image_loader.cpp
  source/core/webp_decode.cpp
  source/core/media/animated_video.cpp
  source/core/media/video_source.cpp
  source/core/media/ffmpeg_video.cpp
  source/core/media/mpv_player.cpp
  source/core/audio/decoder.cpp
  source/core/audio/decoder_dr.cpp
  source/core/audio/decoder_vorbis.cpp
  source/core/audio/decoder_ffmpeg.cpp
  source/core/audio/output.cpp
  source/core/audio/output_null.cpp
  source/core/audio/mixer.cpp
  source/core/audio/player.cpp
  source/core/icon_registry.cpp
  source/core/icon_loader.cpp
  source/core/tree/recorder.cpp
  source/core/tree/walker.cpp
  source/core/tree/props.cpp
  source/core/tree/reconcile.cpp
  source/core/tree/dispatch.cpp
  source/core/widgets/leaf.cpp
  source/core/widgets/checkbox.cpp
  source/core/widgets/radio.cpp
  source/core/widgets/toggle.cpp
  source/core/widgets/entry.cpp
  source/core/widgets/dropdown.cpp
  source/core/widgets/tabs.cpp
  source/core/widgets/slider.cpp
  source/core/widgets/image.cpp
  source/core/widgets/video.cpp
  source/core/widgets/divider.cpp
  source/core/widgets/icon.cpp
  source/core/widgets/sidebar.cpp
  source/core/widgets/panel.cpp
  source/core/widgets/document.cpp
  source/core/markdown/markdown.cpp
  source/core/markdown/markdown_to_html.cpp
  source/styles/style_registry.cpp
  source/styles/plain/plain_style.cpp
  source/styles/material/material_style.cpp
  source/styles/cupertino/cupertino_style.cpp
  source/styles/fluent/fluent_style.cpp
  source/styles/custom/custom_style.cpp
  source/backends/clay_fallback/backend_select.cpp
  source/backends/clay_fallback/text/bundled_font.cpp
  source/backends/clay_fallback/text/font_atlas.cpp
  source/backends/clay_fallback/text/line_layout.cpp
  source/backends/clay_fallback/text/emoji.cpp
)

if(EMSCRIPTEN)
  list(APPEND N8V_SOURCES
    source/backends/html/html_tree_backend.cpp
    source/backends/html/html_css.cpp
    source/backends/html/html_assets.cpp
    source/backends/html/js_bridge.cpp
  )
else()
  list(APPEND N8V_SOURCES
    source/core/freedesktop_icon_theme.cpp
    source/backends/clay_fallback/renderers/sdl2/sdl2_backend.cpp
    source/backends/clay_fallback/renderers/sdl2/entry_field.cpp
    source/backends/clay_fallback/renderers/sdl2/text_selection.cpp
    source/backends/clay_fallback/renderers/sdl2/indicators.cpp
    source/backends/clay_fallback/renderers/sdl2/draw_primitives.cpp
    source/backends/clay_fallback/renderers/sdl2/image_field.cpp
    source/backends/clay_fallback/renderers/sdl2/clipboard_files.cpp
    source/backends/clay_fallback/renderers/sdl2/document_field.cpp
    source/core/audio/output_sdl2.cpp
  )
endif()

option(N8V_BUILD_STATIC "Build a shared libn8v.so." ON)
option(N8V_BUILD_SHARED "Build a shared libn8v.so." ON)
if(EMSCRIPTEN)
  set(N8V_BUILD_SHARED OFF)
  set(N8V_BUILD_STATIC ON)
elseif(NOT N8V_BUILD_STATIC AND NOT N8V_BUILD_SHARED)
  message(FATAL_ERROR "You must enable either 'N8V_BUILD_STATIC' or 'N8V_BUILD_SHARED'.")
endif()

set(_n8v_targets "")
if(N8V_BUILD_STATIC)
  add_library(n8v STATIC ${N8V_SOURCES})
  list(APPEND _n8v_targets n8v)
endif()
if(N8V_BUILD_SHARED)
  add_library(n8v_shared SHARED ${N8V_SOURCES})
  set_target_properties(n8v_shared PROPERTIES OUTPUT_NAME n8v)
  list(APPEND _n8v_targets n8v_shared)
  if(NOT APPLE AND NOT MSVC)
    target_link_options(n8v_shared PRIVATE "LINKER:--exclude-libs,ALL")
  endif()
endif()

foreach(_n8v_target ${_n8v_targets})
  set_target_properties(${_n8v_target} PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
  target_include_directories(${_n8v_target} PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
  target_include_directories(${_n8v_target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/source)
  target_link_libraries(${_n8v_target} PUBLIC n8v_fonts n8v_icons)
  if(WIN32)
    target_link_libraries(${_n8v_target} PRIVATE user32 shell32)
  endif()
  if(TARGET n8v_emoji)
    target_compile_definitions(${_n8v_target} PRIVATE N8V_HAVE_BUNDLED_EMOJI)
    target_link_libraries(${_n8v_target} PUBLIC n8v_emoji)
  endif()
  cl_add_dep(${_n8v_target} plutosvg PUBLIC)
  cl_add_dep(${_n8v_target} clay PRIVATE)
  cl_add_dep(${_n8v_target} stb_truetype PRIVATE)
  cl_add_dep(${_n8v_target} stb_image PRIVATE)
  cl_add_dep(${_n8v_target} dr_libs PRIVATE)
  cl_add_dep(${_n8v_target} stb_vorbis PRIVATE)
  cl_add_dep(${_n8v_target} md4c PRIVATE)

  if(NOT EMSCRIPTEN)
    target_link_libraries(${_n8v_target} PUBLIC sdl2_lazy)
  endif()

  if(N8V_HAVE_HTML)
    if(NOT N8V_HTML_SHELL)
      set(N8V_HTML_SHELL "${CMAKE_CURRENT_SOURCE_DIR}/source/backends/html/shell_minimal.html")
    endif()
    target_link_options(${_n8v_target} INTERFACE
      "SHELL:-sASYNCIFY=1"
      "SHELL:-sALLOW_MEMORY_GROWTH=1"
      "SHELL:-sFORCE_FILESYSTEM=1"
      "SHELL:-sEXPORTED_RUNTIME_METHODS=[\"ccall\"]"
      "--bind"
      "SHELL:--shell-file ${N8V_HTML_SHELL}"
    )
  endif()

  if(N8V_HAVE_DBUS)
    target_link_libraries(${_n8v_target} PUBLIC dbus_lazy)
  endif()
  if(N8V_HAVE_WEBP)
    target_link_libraries(${_n8v_target} PUBLIC n8v_webp_lazy n8v_webpdemux_lazy)
    target_compile_definitions(${_n8v_target} PRIVATE N8V_HAVE_WEBP)
  endif()
  if(N8V_HAVE_FFMPEG)
    target_link_libraries(${_n8v_target} PUBLIC ${_N8V_FFMPEG_WRAPPER_TARGETS})
    if(TARGET ffmpeg_build)
      add_dependencies(${_n8v_target} ffmpeg_build)
    endif()
    target_include_directories(${_n8v_target} PRIVATE "${N8V_FFMPEG_GEN_DIR}")
    target_compile_definitions(${_n8v_target} PRIVATE N8V_HAVE_FFMPEG)
  endif()
  if(N8V_HAVE_MPV)
    target_link_libraries(${_n8v_target} PUBLIC n8v_mpv_lazy)
    target_include_directories(${_n8v_target} PRIVATE "${N8V_MPV_GEN_DIR}")
    target_compile_definitions(${_n8v_target} PRIVATE N8V_HAVE_MPV)
  endif()
  if(WIN32)
    target_link_libraries(${_n8v_target} PRIVATE ole32 shell32 uuid advapi32)
  elseif(APPLE)
    target_link_libraries(${_n8v_target} PRIVATE "-framework AppKit" "-framework Foundation" "-framework CoreFoundation" "-framework UserNotifications")
  endif()

  if(N8V_HAVE_GTK4)
    target_sources(${_n8v_target} PRIVATE source/backends/native_gtk4/gtk4_tree_backend.cpp source/backends/native_gtk4/gtk4_media_view.cpp)
    target_compile_definitions(${_n8v_target} PRIVATE N8V_HAS_GTK4_BACKEND)
    target_link_libraries(${_n8v_target} PUBLIC gtk4_lazy gobject_lazy glib_lazy gio_lazy pango_lazy)
    if(N8V_HAVE_ADWAITA)
      target_link_libraries(${_n8v_target} PUBLIC adwaita_lazy)
      target_compile_definitions(${_n8v_target} PRIVATE N8V_HAVE_ADWAITA)
    endif()
  endif()

  if(N8V_HAVE_QT)
    target_sources(${_n8v_target} PRIVATE source/backends/native_qt/qt_tree_backend.cpp)
    target_compile_definitions(${_n8v_target} PRIVATE N8V_HAS_QT_BACKEND)
    target_link_libraries(${_n8v_target} PUBLIC qt6widgets_lazy qt6gui_lazy qt6core_lazy)
    if(TARGET n8v_emoji)
      target_compile_definitions(${_n8v_target} PRIVATE N8V_HAVE_BUNDLED_EMOJI)
      target_link_libraries(${_n8v_target} PUBLIC n8v_emoji)
    endif()
    if(N8V_HAVE_QT_MULTIMEDIA)
      target_compile_definitions(${_n8v_target} PRIVATE N8V_HAVE_QT_MULTIMEDIA)
      target_link_libraries(${_n8v_target} PUBLIC qt6multimedia_lazy qt6multimediawidgets_lazy)
    endif()
  endif()

  if(N8V_HAVE_WINUI3)
    target_sources(${_n8v_target} PRIVATE source/backends/native_winui3/winui3_tree_backend.cpp)
    target_compile_definitions(${_n8v_target} PRIVATE N8V_HAS_WINUI3_BACKEND)
    target_include_directories(${_n8v_target} SYSTEM PRIVATE ${N8V_WINUI3_INCLUDE_DIRS})
    target_link_libraries(${_n8v_target} PRIVATE user32 shell32 ole32 oleaut32 runtimeobject)
  endif()

  if(N8V_HAVE_COCOA)
    target_sources(${_n8v_target} PRIVATE source/backends/native_cocoa/cocoa_tree_backend.mm)
    target_compile_definitions(${_n8v_target} PRIVATE N8V_HAS_COCOA_BACKEND)
    target_link_libraries(${_n8v_target} PRIVATE "-framework AVKit" "-framework AVFoundation" "-framework CoreMedia" "-framework QuartzCore")
  endif()

  if(N8V_HAVE_FTXUI)
    target_sources(${_n8v_target} PRIVATE source/backends/native_ftxui/ftxui_tree_backend.cpp source/backends/native_ftxui/kitty_graphics.cpp)
    target_compile_definitions(${_n8v_target} PRIVATE N8V_HAS_FTXUI_BACKEND)
    cl_add_dep(${_n8v_target} ftxui PRIVATE)
  endif()
endforeach()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/packaging/n8vRuntime.cmake")
set(_n8v_runtime_files "")
set(_n8v_runtime_targets "")
set(_N8V_RUNTIME_DLL_NAMES "")
if(WIN32)
  if(N8V_HAVE_WINUI3 AND EXISTS "${N8V_WINUI3_BOOTSTRAP_DLL}")
    list(APPEND _n8v_runtime_files "${N8V_WINUI3_BOOTSTRAP_DLL}")
    list(APPEND _N8V_RUNTIME_DLL_NAMES "Microsoft.WindowsAppRuntime.Bootstrap.dll")
  endif()
  if(TARGET SDL2::SDL2)
    get_target_property(_n8v_sdl2_type SDL2::SDL2 TYPE)
    get_target_property(_n8v_sdl2_real SDL2::SDL2 ALIASED_TARGET)
    if(_n8v_sdl2_type STREQUAL "SHARED_LIBRARY" AND _n8v_sdl2_real)
      list(APPEND _n8v_runtime_files "$<TARGET_FILE:${_n8v_sdl2_real}>")
      list(APPEND _n8v_runtime_targets ${_n8v_sdl2_real})
      list(APPEND _N8V_RUNTIME_DLL_NAMES "SDL2.dll")
    endif()
  endif()
endif()
set_property(GLOBAL PROPERTY N8V_RUNTIME_DLLS "${_n8v_runtime_files}")
set_property(GLOBAL PROPERTY N8V_RUNTIME_DLL_TARGETS "${_n8v_runtime_targets}")

option(N8V_INSTALL "Install n8v and generate its CMake package config + pkg-config files." ${PROJECT_IS_TOP_LEVEL})
if(N8V_INSTALL AND NOT EMSCRIPTEN)
  include(GNUInstallDirs)
  include(CMakePackageConfigHelpers)

  install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(FILES cmake/packaging/n8vRuntime.cmake cmake/packaging/n8v.manifest DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/n8v)
  n8v_install_runtime()

  if(N8V_BUILD_STATIC)
    install(TARGETS n8v
      LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
      ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
      RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    )
  endif()
  if(N8V_BUILD_SHARED)
    install(TARGETS n8v_shared
      EXPORT n8vTargets
      LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
      ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
      RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
      INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    )
  endif()

  set(_n8v_lazy_export_targets sdl2_lazy)
  if(N8V_HAVE_DBUS)
    list(APPEND _n8v_lazy_export_targets dbus_lazy)
  endif()
  if(N8V_HAVE_WEBP)
    list(APPEND _n8v_lazy_export_targets n8v_webp_lazy n8v_webpdemux_lazy)
  endif()
  if(N8V_HAVE_FFMPEG)
    list(APPEND _n8v_lazy_export_targets ${_N8V_FFMPEG_WRAPPER_TARGETS})
  endif()
  if(N8V_HAVE_MPV)
    list(APPEND _n8v_lazy_export_targets n8v_mpv_lazy)
  endif()
  if(N8V_HAVE_GTK4)
    list(APPEND _n8v_lazy_export_targets gtk4_lazy gobject_lazy glib_lazy gio_lazy pango_lazy)
    if(N8V_HAVE_ADWAITA)
      list(APPEND _n8v_lazy_export_targets adwaita_lazy)
    endif()
  endif()
  if(N8V_HAVE_QT)
    list(APPEND _n8v_lazy_export_targets qt6widgets_lazy qt6gui_lazy qt6core_lazy)
    if(N8V_HAVE_QT_MULTIMEDIA)
      list(APPEND _n8v_lazy_export_targets qt6multimedia_lazy qt6multimediawidgets_lazy)
    endif()
  endif()
  foreach(_n8v_lazy_target ${_n8v_lazy_export_targets})
    get_target_property(_n8v_direct_wrapper ${_n8v_lazy_target} N8V_DIRECT_WRAPPER)
    if(_n8v_direct_wrapper)
      n8v_export_dependency_closure(${_n8v_lazy_target})
      continue()
    endif()
    n8v_restrict_to_build_interface(${_n8v_lazy_target})
    install(TARGETS ${_n8v_lazy_target}
      EXPORT n8vTargets
      ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}/n8v
    )
  endforeach()

  if(N8V_BUILD_STATIC)
    n8v_export_dependency_closure(n8v_fonts)
    n8v_export_dependency_closure(n8v_emoji)
    n8v_export_dependency_closure(n8v_icons)
    n8v_export_dependency_closure(deps::plutosvg)
    n8v_export_dependency_closure(deps::md4c)
    n8v_export_dependency_closure(md4c)
    if(N8V_HAVE_FTXUI)
      n8v_export_dependency_closure(deps::ftxui)
    endif()
  endif()
  get_property(_N8V_FIND_DEPENDENCY_PACKAGES GLOBAL PROPERTY N8V_FIND_DEPENDENCY_PACKAGES)
  get_property(_N8V_FIND_PKGCONFIG_MODULES GLOBAL PROPERTY N8V_FIND_PKGCONFIG_MODULES)
  get_property(_N8V_EXPORTED_DEP_TARGETS GLOBAL PROPERTY N8V_EXPORTED_DEP_TARGETS)
  get_property(_N8V_EXTERNAL_LINK_TARGETS GLOBAL PROPERTY N8V_EXTERNAL_LINK_TARGETS)
  list(REMOVE_DUPLICATES _N8V_FIND_DEPENDENCY_PACKAGES)
  list(REMOVE_DUPLICATES _N8V_FIND_PKGCONFIG_MODULES)

  install(EXPORT n8vTargets
    FILE n8vTargets.cmake
    NAMESPACE n8v::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/n8v
  )

  configure_package_config_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/packaging/n8vConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/n8vConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/n8v
    PATH_VARS CMAKE_INSTALL_INCLUDEDIR CMAKE_INSTALL_LIBDIR
  )
  write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/n8vConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
  )
  install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/n8vConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/n8vConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/n8v
  )

  set(_N8V_PC_LIBS_PRIVATE "")
  if(N8V_BUILD_STATIC)
    set(_n8v_pc_archives ${_n8v_lazy_export_targets} n8v_fonts n8v_icons)
    if(TARGET n8v_emoji)
      list(APPEND _n8v_pc_archives n8v_emoji)
    endif()
    if(N8V_HAVE_FTXUI)
      list(APPEND _n8v_pc_archives ftxui-component ftxui-dom ftxui-screen)
    endif()
    list(APPEND _n8v_pc_archives md4c bundle_runtime)
    set(_N8V_PC_LIBS_PRIVATE "-L\${libdir}/n8v")
    foreach(_n8v_pc_archive ${_n8v_pc_archives})
      string(APPEND _N8V_PC_LIBS_PRIVATE " -l${_n8v_pc_archive}")
    endforeach()
    string(APPEND _N8V_PC_LIBS_PRIVATE " -ldl")
  endif()

  configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/packaging/n8v.pc.in
    ${CMAKE_CURRENT_BINARY_DIR}/n8v.pc
    @ONLY
  )
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/n8v.pc DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
endif()

option(N8V_EXAMPLES "Build the n8v example apps." ${PROJECT_IS_TOP_LEVEL})
if(N8V_EXAMPLES)
  add_subdirectory(examples/basic)
  add_subdirectory(examples/basic_c)
  add_subdirectory(examples/custom_style)
  add_subdirectory(examples/file_dialog)
  add_subdirectory(examples/message_dialog)
  add_subdirectory(examples/sidebar_badges)
  add_subdirectory(examples/sidebar_collapsed)
  add_subdirectory(examples/modal)
  add_subdirectory(examples/toggle_button)
  add_subdirectory(examples/multiline_entry)
endif()

option(N8V_BUILD_JS_BINDING "Build the n8v.node N-API addon for the JS/TS bindings (bindings/js)." OFF)
if(N8V_BUILD_JS_BINDING)
  add_subdirectory(bindings/js/native)
endif()
