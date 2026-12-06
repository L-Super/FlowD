set(APP_DESCRIPTION "An Efficient Multi-threaded Download Manager")
set(APP_COPYRIGHT "Copyright 2024-2077 The FlowD Ltd.")

if (WIN32)
    # Keep the console available outside Release, including with multi-config generators.
    set_target_properties(FlowD PROPERTIES WIN32_EXECUTABLE "$<CONFIG:Release>")

    set(APP_ICON "logo.ico")
    set(APP_RC_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/win/${APP_ICON}")
    set(APP_VERSION_TUPLE "${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},${PROJECT_VERSION_TWEAK}")
    set(APP_MANIFEST "${CMAKE_CURRENT_BINARY_DIR}/app.manifest")
    set(APP_RC "${CMAKE_CURRENT_BINARY_DIR}/app.rc")
    configure_file(win/app.manifest.xml.in "${APP_MANIFEST}" @ONLY)

    if (MSVC)
        # With the MSVC toolchain, let the linker merge the application manifest.
        set(APP_EMBED_MANIFEST OFF)
        target_sources(FlowD PRIVATE "${APP_MANIFEST}")
    else ()
        # With MinGW, embed the manifest via the resource compiler instead.
        set(APP_EMBED_MANIFEST ON)
        list(APPEND APP_RC_DEPENDS "${APP_MANIFEST}")
    endif ()

    configure_file(win/app.rc.in "${APP_RC}" @ONLY)
    # Resolve logo.ico through the resource compiler search path.
    set_source_files_properties("${APP_RC}" TARGET_DIRECTORY FlowD PROPERTIES
            INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/win"
            OBJECT_DEPENDS "${APP_RC_DEPENDS}")
    target_sources(FlowD PRIVATE "${APP_RC}")
elseif (APPLE)
    set(APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/mac/logo.icns")
    set(APP_BUNDLE_VERSION "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH}")
    target_sources(FlowD PRIVATE "${APP_ICON}")
    set_target_properties(FlowD PROPERTIES
            RESOURCE "${APP_ICON}"
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/mac/Info.plist.in"
            MACOSX_BUNDLE_BUNDLE_NAME "${PROJECT_NAME}"
            MACOSX_BUNDLE_ICON_FILE "logo.icns"
            MACOSX_BUNDLE_GUI_IDENTIFIER "com.flowd.flowd"
            MACOSX_BUNDLE_INFO_STRING "${APP_DESCRIPTION}"
            MACOSX_BUNDLE_BUNDLE_VERSION "${APP_BUNDLE_VERSION}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${APP_BUNDLE_VERSION}"
            MACOSX_BUNDLE_COPYRIGHT "${APP_COPYRIGHT}")
endif ()
