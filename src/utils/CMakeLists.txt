add_library(Utils OBJECT
        Noncopyable.hpp
        DiskSpaceHelper.hpp
        ThreadPool.hpp
        Logger.hpp
        AppPaths.cpp AppPaths.h
        AppConfig.cpp AppConfig.h
        LanguageCode.hpp
        SystemAppearance.cpp SystemAppearance.h
        WindowsVersion.cpp WindowsVersion.h
        Timer.hpp
        Defer.hpp
)

target_include_directories(Utils PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(Utils PUBLIC Qt6::Core spdlog::spdlog_header_only nlohmann_json::nlohmann_json)

if (APPLE)
    target_sources(Utils PRIVATE MacSystemTheme.mm MacSystemTheme.h)
    find_library(COCOA_FRAMEWORK Cocoa REQUIRED)
    target_link_libraries(Utils PRIVATE "${COCOA_FRAMEWORK}")
endif ()
