cmake_minimum_required(VERSION 3.20)
project(ExecFabric LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(EXECFABRIC_ENABLE_TSAN "Build with ThreadSanitizer (supported Clang/GCC only)" OFF)
option(EXECFABRIC_BUILD_TESTS "Build GoogleTest concurrency tests" ON)

find_package(Threads REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(Protobuf REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GRPC REQUIRED IMPORTED_TARGET grpc++)
find_program(GRPC_CPP_PLUGIN_EXECUTABLE grpc_cpp_plugin REQUIRED)

set(PROTO_FILE ${CMAKE_CURRENT_SOURCE_DIR}/proto/execfabric.proto)
set(PROTO_GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)
file(MAKE_DIRECTORY ${PROTO_GEN_DIR})
add_custom_command(
    OUTPUT ${PROTO_GEN_DIR}/execfabric.pb.cc ${PROTO_GEN_DIR}/execfabric.pb.h
           ${PROTO_GEN_DIR}/execfabric.grpc.pb.cc ${PROTO_GEN_DIR}/execfabric.grpc.pb.h
    COMMAND protobuf::protoc
    ARGS --proto_path=${CMAKE_CURRENT_SOURCE_DIR}/proto
         --cpp_out=${PROTO_GEN_DIR}
         --grpc_out=${PROTO_GEN_DIR}
         --plugin=protoc-gen-grpc=${GRPC_CPP_PLUGIN_EXECUTABLE}
         ${PROTO_FILE}
    DEPENDS ${PROTO_FILE} protobuf::protoc
    VERBATIM)
add_library(execfabric_proto ${PROTO_GEN_DIR}/execfabric.pb.cc ${PROTO_GEN_DIR}/execfabric.grpc.pb.cc)
target_include_directories(execfabric_proto PUBLIC ${PROTO_GEN_DIR})
target_link_libraries(execfabric_proto PUBLIC protobuf::libprotobuf PkgConfig::GRPC)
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

add_library(execfabric_coordinator src/coordinator/coordinator_service.cpp)
target_include_directories(execfabric_coordinator PUBLIC include)
target_link_libraries(execfabric_coordinator PUBLIC execfabric_proto Threads::Threads SQLite::SQLite3)
add_executable(execfabric_coordinator_server src/coordinator/main.cpp)
target_link_libraries(execfabric_coordinator_server PRIVATE execfabric_coordinator)
add_executable(execfabric_worker src/worker/main.cpp)
target_link_libraries(execfabric_worker PRIVATE execfabric execfabric_proto)
add_executable(execfabric_cli src/cli/main.cpp)
target_link_libraries(execfabric_cli PRIVATE execfabric_proto)
add_executable(execfabric_grpc_benchmark benchmarks/grpc_benchmark.cpp)
target_link_libraries(execfabric_grpc_benchmark PRIVATE execfabric_proto)

if(EXECFABRIC_ENABLE_TSAN)
    if(MSVC)
        message(FATAL_ERROR "ThreadSanitizer is unavailable with MSVC. Use Clang or GCC on Linux.")
    endif()
    target_compile_options(execfabric PUBLIC -fsanitize=thread -fno-omit-frame-pointer -g)
    target_link_options(execfabric PUBLIC -fsanitize=thread)
    foreach(target execfabric_coordinator execfabric_coordinator_server execfabric_worker execfabric_cli execfabric_grpc_benchmark)
        target_compile_options(${target} PRIVATE -fsanitize=thread -fno-omit-frame-pointer -g)
        target_link_options(${target} PRIVATE -fsanitize=thread)
    endforeach()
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
    add_executable(execfabric_tests tests/task_queue_test.cpp tests/local_executor_test.cpp tests/coordinator_service_test.cpp tests/completion_report_test.cpp)
    target_link_libraries(execfabric_tests PRIVATE execfabric execfabric_coordinator GTest::gtest_main)
    if(NOT MSVC)
        target_compile_options(execfabric_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    include(GoogleTest)
    gtest_discover_tests(execfabric_tests PROPERTIES TIMEOUT 15)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(NAME distributed_process_integration
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/distributed_integration.py
                $<TARGET_FILE:execfabric_coordinator_server>
                $<TARGET_FILE:execfabric_worker>
                $<TARGET_FILE:execfabric_cli>)
    set_tests_properties(distributed_process_integration PROPERTIES TIMEOUT 100)
    if(EXECFABRIC_ENABLE_TSAN)
        # Ubuntu's packaged gRPC/Protobuf shared libraries are not TSan-instrumented.
        # Keep all ExecFabric targets instrumented while excluding reports originating
        # solely inside those prebuilt dependency modules.
        get_property(all_tests DIRECTORY PROPERTY TESTS)
        set_tests_properties(${all_tests} PROPERTIES
            ENVIRONMENT "TSAN_OPTIONS=ignore_noninstrumented_modules=1")
    endif()
endif()

