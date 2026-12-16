cmake_minimum_required(VERSION 3.13)
project(ConcurrentMemoryPool LANGUAGES CXX)

# 默认生成 compile_commands.json，供 clangd / VSCode 使用
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# 未显式指定构建类型时，默认使用 Release（保证性能测试开启优化）
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type (Debug/Release/RelWithDebInfo)" FORCE)
endif()

option(ENABLE_ASAN "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(ENABLE_TSAN "Enable ThreadSanitizer" OFF)

if(ENABLE_ASAN AND ENABLE_TSAN)
    message(FATAL_ERROR "ENABLE_ASAN and ENABLE_TSAN cannot be enabled simultaneously.")
endif()

find_package(Threads REQUIRED)

# 核心内存池静态库：UnitTest 和 Benchmark 共享，避免重复编译
add_library(ConcurrentMemoryPool STATIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/ThreadCache.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/CentralCache.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../src/PageCache.cpp
)

target_compile_features(ConcurrentMemoryPool PUBLIC cxx_std_11)

target_include_directories(ConcurrentMemoryPool PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../head
)

target_link_libraries(ConcurrentMemoryPool PUBLIC Threads::Threads)

# 开启常用编译器告警（便于排查有符号/无符号比较、未使用变量等）
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(ConcurrentMemoryPool PUBLIC -Wall -Wextra)
endif()

# 可选 Sanitizer（便于排查内存越界、释放后使用、多线程数据竞争）
if(ENABLE_ASAN)
    target_compile_options(ConcurrentMemoryPool PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer -g)
    target_link_options(ConcurrentMemoryPool PUBLIC -fsanitize=address,undefined)
elseif(ENABLE_TSAN)
    target_compile_options(ConcurrentMemoryPool PUBLIC -fsanitize=thread -fno-omit-frame-pointer -g)
    target_link_options(ConcurrentMemoryPool PUBLIC -fsanitize=thread)
endif()

# 单元测试
add_executable(UnitTest UnitTest.cpp)
target_link_libraries(UnitTest PRIVATE ConcurrentMemoryPool)

# 性能对比测试（malloc/free vs ConcurrentAlloc/ConcurrentFree）
add_executable(Benchmark Benchmark.cpp)
target_link_libraries(Benchmark PRIVATE ConcurrentMemoryPool)

add_executable(Benchmark2 Benchmark2.cpp)
target_link_libraries(Benchmark2 PRIVATE ConcurrentMemoryPool)

# 支持 ctest 运行单元测试
enable_testing()
add_test(NAME UnitTest COMMAND UnitTest)

message(STATUS "Build type: ${CMAKE_BUILD_TYPE} | ASan: ${ENABLE_ASAN} | TSan: ${ENABLE_TSAN}")
