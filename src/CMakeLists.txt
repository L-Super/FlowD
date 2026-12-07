# configure version
configure_file(version.h.in ${CMAKE_CURRENT_SOURCE_DIR}/version.h @ONLY)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt6 REQUIRED GLOBAL COMPONENTS Core Network)
if (BUILD_GUI)
    find_package(Qt6 REQUIRED GLOBAL COMPONENTS Gui Widgets Sql Svg LinguistTools)
endif ()
find_package(Threads REQUIRED)

CPMAddPackage(NAME mio
        GITHUB_REPOSITORY vimpunk/mio
        GIT_TAG 8b6b7d878c89e81614d05edca7936de41ccdd2da)

CPMAddPackage(
        NAME spdlog
        VERSION 1.17.0
        # Use the tagged source archive instead of cloning the full Git history.
        URL https://github.com/gabime/spdlog/archive/refs/tags/v1.17.0.tar.gz
)

CPMAddPackage(
        NAME json
        VERSION 3.12.0
        # The git repo is incredibly large, so we download the archived include directory
        URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
        OPTIONS "JSON_BuildTests OFF"
)

if (BUILD_GUI)
    set(QAPPLICATION_CLASS QApplication)
    CPMAddPackage(
            NAME SingleApplication
            VERSION 3.5.6
            URL https://github.com/itay-grudev/SingleApplication/archive/refs/tags/v3.5.6.tar.gz
    )
endif ()

qt_standard_project_setup()
add_subdirectory(core)
add_subdirectory(utils)

add_executable(flowd-cli cli/main.cpp)
target_link_libraries(flowd-cli PRIVATE flowd_core)
target_compile_definitions(flowd-cli PRIVATE FLOWD_VERSION="${PROJECT_VERSION}")
install(TARGETS flowd-cli RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")

if (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Set the plugin path at install time, before either Qt deploy script runs.
    install(CODE "set(QT_DEPLOY_PLUGINS_DIR \"${CMAKE_INSTALL_BINDIR}/plugins\")")
endif ()

# Qt's deployment API on macOS only handles app bundles, not the standalone CLI.
if (NOT APPLE)
    qt_generate_deploy_app_script(
            TARGET flowd-cli
            OUTPUT_SCRIPT flowd_cli_deploy_script
            NO_TRANSLATIONS
            NO_UNSUPPORTED_PLATFORM_ERROR
    )
    install(SCRIPT "${flowd_cli_deploy_script}")
endif ()

if (BUILD_GUI)
    set(SRC_FILES
            MainWindow.cpp MainWindow.h MainWindow.ui
            GuiLanguage.cpp GuiLanguage.h
            GuiTheme.cpp GuiTheme.h
            DownloadListWidget.cpp DownloadListWidget.h DownloadListWidget.ui
            DownloadItemWidget.cpp DownloadItemWidget.h DownloadItemWidget.ui
            HelpWidget.cpp HelpWidget.h HelpWidget.ui
            LoginStartup.cpp LoginStartup.h
            SettingsWidget.cpp SettingsWidget.h SettingsWidget.ui
            SettingsBasicWidget.cpp SettingsBasicWidget.h SettingsBasicWidget.ui
            SettingsAdvancedWidget.cpp SettingsAdvancedWidget.h SettingsAdvancedWidget.ui
            NewDownloadDialog.cpp NewDownloadDialog.h NewDownloadDialog.ui
            FileInformationWidget.cpp FileInformationWidget.h FileInformationWidget.ui
            DownloadTaskController.cpp DownloadTaskController.h
            DownloadHistoryStore.cpp DownloadHistoryStore.h
            DownloadTaskRecord.h
            resources.qrc
    )

    add_library(flowd_widgets STATIC ${SRC_FILES})
    target_include_directories(flowd_widgets PUBLIC "${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(flowd_widgets
            PUBLIC
                flowd_core
                Qt6::Widgets
                Qt6::Sql
                Utils
            PRIVATE
                Qt6::Svg
                Threads::Threads
    )

    # English is the source language. Bundle Chinese app and standard Qt dialog text.
    qt_add_translations(flowd_widgets
            SOURCE_TARGETS flowd_widgets
            TS_FILES resources/i18N/FlowD_zh-CN.ts
            MERGE_QT_TRANSLATIONS
            QT_TRANSLATION_CATALOGS qtbase
            LUPDATE_OPTIONS -no-obsolete -locations none
            LRELEASE_OPTIONS -nounfinished
    )

    add_executable(FlowD MACOSX_BUNDLE main.cpp)
    target_link_libraries(FlowD PRIVATE flowd_widgets SingleApplication::SingleApplication)
    add_subdirectory(resources)

    install(TARGETS FlowD RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}" BUNDLE DESTINATION .)

    qt_generate_deploy_app_script(
            TARGET FlowD
            OUTPUT_SCRIPT flowd_gui_deploy_script
            NO_TRANSLATIONS
            NO_UNSUPPORTED_PLATFORM_ERROR
    )
    install(SCRIPT "${flowd_gui_deploy_script}")
endif ()

get_target_property(QMakeExecutable Qt${QT_VERSION_MAJOR}::qmake IMPORTED_LOCATION)
get_filename_component(QtBinDir "${QMakeExecutable}" DIRECTORY)
find_program(QT_DEPLOY_EXECUTABLE windeployqt macdeployqt HINTS "${QtBinDir}")

message(STATUS "Qt deployment tool: ${QT_DEPLOY_EXECUTABLE}")
get_target_property(QtCoreLibraryType Qt${QT_VERSION_MAJOR}::Core TYPE)
if (WIN32 AND NOT QtCoreLibraryType STREQUAL "STATIC_LIBRARY")
    add_custom_command(TARGET FlowD
            POST_BUILD
            # Deploy the Qt Application
            COMMAND ${QT_DEPLOY_EXECUTABLE}
            "$<TARGET_FILE:FlowD>"
    )
elseif (APPLE)
    add_custom_command(TARGET FlowD
            POST_BUILD
            COMMAND ${QT_DEPLOY_EXECUTABLE}
            "$<TARGET_BUNDLE_DIR:FlowD>"
            # -dmg
    )
endif ()
