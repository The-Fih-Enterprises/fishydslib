cmake_minimum_required(VERSION 3.16)
project(fishydslib_package_consumer LANGUAGES C)

find_package(fishydslib CONFIG REQUIRED)

add_executable(fishydslib_package_smoke main.c)
target_link_libraries(fishydslib_package_smoke PRIVATE fishydslib::discordc)
