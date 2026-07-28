cmake_minimum_required(VERSION 3.16)
project(disk_tidy_cpp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(disk_tidy_cpp
  src/main.cpp
  src/common.cpp
  src/rules.cpp
  src/scanner.cpp
  src/cleaner.cpp
  src/quarantine.cpp
  src/server.cpp
  src/logger.cpp
  src/opener.cpp
  src/report.cpp
)

target_include_directories(disk_tidy_cpp PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)

target_compile_definitions(disk_tidy_cpp PRIVATE
  UNICODE
  _UNICODE
  WIN32_LEAN_AND_MEAN
  NOMINMAX
  _WIN32_WINNT=0x0A00
)

if(MSVC)
  target_compile_options(disk_tidy_cpp PRIVATE /utf-8 /W3)
  set_target_properties(disk_tidy_cpp PROPERTIES WIN32_EXECUTABLE TRUE)
  target_link_options(disk_tidy_cpp PRIVATE /ENTRY:mainCRTStartup)
else()
  target_compile_options(disk_tidy_cpp PRIVATE -Wall -Wextra)
  set_target_properties(disk_tidy_cpp PROPERTIES WIN32_EXECUTABLE TRUE)
  target_link_options(disk_tidy_cpp PRIVATE -static -static-libgcc -static-libstdc++ -mwindows)
endif()

target_link_libraries(disk_tidy_cpp PRIVATE
  ws2_32
  shell32
  user32
  ole32
)

add_custom_command(TARGET disk_tidy_cpp POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          ${CMAKE_CURRENT_SOURCE_DIR}/web
          $<TARGET_FILE_DIR:disk_tidy_cpp>/web
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          ${CMAKE_CURRENT_SOURCE_DIR}/rules
          $<TARGET_FILE_DIR:disk_tidy_cpp>/rules
  COMMAND ${CMAKE_COMMAND} -E make_directory
          $<TARGET_FILE_DIR:disk_tidy_cpp>/reports
  COMMAND ${CMAKE_COMMAND} -E make_directory
          $<TARGET_FILE_DIR:disk_tidy_cpp>/quarantine
)
