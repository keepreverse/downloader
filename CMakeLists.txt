cmake_minimum_required(VERSION 3.16)
project(downloader)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(POLICY CMP0167)
  cmake_policy(SET CMP0167 NEW)
endif()

find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)

find_package(Boost CONFIG QUIET)

add_executable(downloader
    src/main.cpp
    src/logger.cpp
    src/utils.cpp
    src/http_client.cpp
    src/downloader.cpp
)

target_link_libraries(downloader
    PRIVATE
        Threads::Threads
        OpenSSL::SSL
        OpenSSL::Crypto
)

if (Boost_FOUND)
    target_link_libraries(downloader PRIVATE Boost::boost)
    message(STATUS "Boost found via CONFIG (vcpkg or modern install).")
else()
    find_package(Boost REQUIRED)
    target_include_directories(downloader PRIVATE ${Boost_INCLUDE_DIRS})
    message(STATUS "Boost found via FindBoost (system). Includes: ${Boost_INCLUDE_DIRS}")
endif()

if (WIN32)
    target_link_libraries(downloader PRIVATE ws2_32 crypt32)
endif()

if (UNIX)
    target_link_libraries(downloader PRIVATE pthread)
endif()

message(STATUS "OpenSSL include dir: ${OPENSSL_INCLUDE_DIR}")
