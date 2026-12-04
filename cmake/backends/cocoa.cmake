option(N8V_BACKEND_COCOA "Build the Cocoa (AppKit) native backend, on macOS." ON)

set(N8V_HAVE_COCOA FALSE)

if(N8V_BACKEND_COCOA AND APPLE)
  set(N8V_HAVE_COCOA TRUE)
  set_source_files_properties(source/backends/native_cocoa/cocoa_tree_backend.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
endif()
