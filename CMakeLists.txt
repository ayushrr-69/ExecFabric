cmake_minimum_required(VERSION 3.20)
project(ExecFabric LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(EXECFABRIC_ENABLE_TSAN "Build with ThreadSanitizer (supported Clang/GCC only)" OFF)
option(EXECFABRIC_BUILD_TESTS "Build GoogleTest concurrency tests" ON)

find_package(Threads REQUIRED)
add_library(execfabric
    src/core/handler_registry.cpp
    src/core/task_queue.cpp
    src/core/thread_pool.cpp
    src/core/local_executor.cpp)
target_include_directories(execfabric PUBLIC include)
target_link_libraries(execfabric PUBLIC Threads::Threads)
if(MSVC)
    target_compile_options(execfabric PRIVATE /W4 /WX)
else()
    target_compile_options(execfabric PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

add_executable(local_execution_demo src/cli/local_execution_demo.cpp)
target_link_libraries(local_execution_demo PRIVATE execfabric)

if(EXECFABRIC_ENABLE_TSAN)
    if(MSVC)
        message(FATAL_ERROR "ThreadSanitizer is unavailable with MSVC. Use Clang or GCC on Linux.")
    endif()
    target_compile_options(execfabric PUBLIC -fsanitize=thread -fno-omit-frame-pointer -g)
    target_link_options(execfabric PUBLIC -fsanitize=thread)
endif()

if(EXECFABRIC_BUILD_TESTS)
    include(CTest)
    find_package(GTest CONFIG QUIET)
    if(NOT GTest_FOUND)
        include(FetchContent)
        FetchContent_Declare(googletest
            URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
        FetchContent_MakeAvailable(googletest)
    endif()
    add_executable(execfabric_tests tests/task_queue_test.cpp tests/local_executor_test.cpp)
    target_link_libraries(execfabric_tests PRIVATE execfabric GTest::gtest_main)
    if(NOT MSVC)
        target_compile_options(execfabric_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    include(GoogleTest)
    gtest_discover_tests(execfabric_tests PROPERTIES TIMEOUT 15)
endif()
