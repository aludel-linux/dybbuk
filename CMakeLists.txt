cmake_minimum_required(VERSION 3.25)
project(dybbuk LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
option(SANITIZE "Build with the address and undefined behaviour sanitizers" OFF)

add_library(boot STATIC
    src/actions.cpp src/aes.cpp src/argon2.cpp src/choice.cpp src/commands.cpp src/console.cpp src/disks.cpp
    src/files.cpp src/guard.cpp src/handover.cpp src/hash.cpp src/init.cpp src/json.cpp src/jump.cpp src/kernels.cpp src/keys.cpp
    src/luks.cpp src/mapper.cpp src/memory.cpp src/menu.cpp src/probe.cpp src/rollback.cpp src/screen.cpp src/secret.cpp
    src/settings.cpp src/shell.cpp src/snapshots.cpp src/store.cpp src/subvolumes.cpp src/survey.cpp src/systems.cpp
    src/text.cpp src/vault.cpp)
target_include_directories(boot PUBLIC src)
target_compile_options(boot PUBLIC
    -Wall -Wextra -Wpedantic -Werror -Wconversion -Wsign-conversion -Wshadow -Wold-style-cast
    -Wnon-virtual-dtor -Woverloaded-virtual -Wcast-align -Wformat=2 -Wnull-dereference -Wunused
    -fstack-protector-strong)
if(SANITIZE)
    target_compile_options(boot PUBLIC -fsanitize=address,undefined -fno-sanitize-recover=all -g)
    target_link_options(boot PUBLIC -fsanitize=address,undefined)
    target_compile_definitions(boot PUBLIC _GLIBCXX_ASSERTIONS _GLIBCXX_DEBUG)
else()
    target_compile_definitions(boot PUBLIC _GLIBCXX_ASSERTIONS)
endif()

add_executable(dybbuk src/main.cpp)
target_link_libraries(dybbuk PRIVATE boot)
if(NOT SANITIZE)
    target_link_options(dybbuk PRIVATE -static -s)
endif()

enable_testing()
foreach(name unit rollback exhaustive damaged luks memory guard)
    add_executable(${name} tests/${name}.cpp)
    target_link_libraries(${name} PRIVATE boot)
    add_test(NAME ${name} COMMAND ${name} ${CMAKE_BINARY_DIR}/../luks-samples)
endforeach()
target_link_options(memory PRIVATE -Wl,--wrap=malloc -Wl,--wrap=free)
