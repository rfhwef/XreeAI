cmake_minimum_required(VERSION 3.20)
project(XreeAI VERSION 1.4.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

add_executable(XreeAI
  src/main.cpp
  src/util.cpp
  src/net.cpp
  src/httpd.cpp
  src/providers.cpp
  src/app.cpp
)

target_compile_definitions(XreeAI PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)

find_package(Threads REQUIRED)
target_link_libraries(XreeAI PRIVATE Threads::Threads)

if(MSVC)
  target_compile_options(XreeAI PRIVATE /W4 /utf-8)
  target_link_libraries(XreeAI PRIVATE winhttp ws2_32 shell32 crypt32 advapi32)
else()
  target_compile_options(XreeAI PRIVATE -Wall -Wextra -Wno-unused-parameter -O2)
  target_link_libraries(XreeAI PRIVATE winhttp ws2_32 shell32 crypt32 advapi32)
  target_link_options(XreeAI PRIVATE -static-libgcc -static-libstdc++)
endif()
