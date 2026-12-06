add_library(flowd_core STATIC
        DownloadService.cpp DownloadService.h
        HttpDownloadBackend.cpp HttpDownloadBackend.h
        HttpTransferClient.cpp HttpTransferClient.h
        PartialDownloadFile.cpp PartialDownloadFile.h
        HttpResumeCheckpoint.cpp HttpResumeCheckpoint.h
        DownloadBlock.h
        DownloadErrorHelpers.h
        HttpResourceInfo.h
)
target_include_directories(flowd_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")

target_link_libraries(flowd_core PUBLIC Qt6::Core)

target_link_libraries(flowd_core PRIVATE
        Qt6::Network
        Threads::Threads
        mio::mio
        nlohmann_json::nlohmann_json
        spdlog::spdlog_header_only
)
