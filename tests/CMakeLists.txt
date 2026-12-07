CPMAddPackage(
        NAME googletest
        VERSION 1.16.0
        URL https://github.com/google/googletest/archive/refs/tags/v1.16.0.tar.gz
        OPTIONS
            "INSTALL_GTEST OFF"
            "gtest_force_shared_crt ON"
)

find_package(Python3 3.9 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME flowd-integration
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/download_cli_integration_test.py" "$<TARGET_FILE:flowd-cli>")
    set_tests_properties(flowd-integration PROPERTIES TIMEOUT 150)
    add_test(NAME flowd-http-server
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/http_server_test.py")
    set_tests_properties(flowd-http-server PROPERTIES TIMEOUT 30)
else()
    message(WARNING "Python 3.9+ was not found; skipping the Python CLI and HTTP server tests")
endif()

add_executable(flowd-cli-test FlowdCliTest.cpp)
target_link_libraries(flowd-cli-test PRIVATE GTest::gtest Qt6::Core Qt6::Network)
add_test(NAME flowd-cli-test COMMAND flowd-cli-test)
set_tests_properties(flowd-cli-test PROPERTIES
        TIMEOUT 60
        ENVIRONMENT "FLOWD_CLI_PATH=$<TARGET_FILE:flowd-cli>")

add_executable(flowd-core-test DownloadCoreTest.cpp)
target_link_libraries(flowd-core-test PRIVATE flowd_core)
add_test(NAME flowd-core-test COMMAND flowd-core-test)
set_tests_properties(flowd-core-test PROPERTIES TIMEOUT 10)

set(flowd_tests flowd-cli-test flowd-core-test)
if(Python3_Interpreter_FOUND)
    list(APPEND flowd_tests flowd-integration)
endif()
if(BUILD_GUI)
    add_executable(flowd-history-test DownloadHistoryTest.cpp)
    target_link_libraries(flowd-history-test PRIVATE flowd_widgets)
    add_test(NAME flowd-history-test COMMAND flowd-history-test)
    set_tests_properties(flowd-history-test PROPERTIES TIMEOUT 10)

    add_executable(flowd-gui-test DownloadGuiTest.cpp)
    target_link_libraries(flowd-gui-test PRIVATE flowd_widgets Qt6::Network)
    find_package(Qt6 REQUIRED COMPONENTS Gui)
    if(TARGET Qt6::QOffscreenIntegrationPlugin)
        qt_import_plugins(flowd-gui-test INCLUDE Qt6::QOffscreenIntegrationPlugin)
    endif()
    add_test(NAME flowd-gui-test COMMAND flowd-gui-test)
    set_tests_properties(flowd-gui-test PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    # The offscreen Windows plugin may not discover system fonts on its own.
    if(WIN32 AND IS_DIRECTORY "$ENV{WINDIR}/Fonts")
        set_property(TEST flowd-gui-test APPEND PROPERTY ENVIRONMENT "QT_QPA_FONTDIR=$ENV{WINDIR}/Fonts")
    endif()
    list(APPEND flowd_tests flowd-history-test flowd-gui-test)
endif()

# Build-tree tests use the same Qt kit as the linker, not the installed distribution.
get_target_property(flowd_qt_core_type Qt6::Core TYPE)
if(WIN32 AND flowd_qt_core_type STREQUAL "SHARED_LIBRARY")
    set_property(TEST ${flowd_tests} PROPERTY ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
endif()
