# ============================================================================
# CMakeLists.txt - Matching Engine Build Configuration
# ============================================================================

cmake_minimum_required(VERSION 3.14)
project(MatchingEngine VERSION 2.0.0 LANGUAGES CXX)

execute_process(
    COMMAND git rev-parse --short=12 HEAD
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    OUTPUT_VARIABLE MATCHING_ENGINE_GIT_COMMIT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
if(NOT MATCHING_ENGINE_GIT_COMMIT)
    set(MATCHING_ENGINE_GIT_COMMIT "unknown")
endif()

find_package(Threads REQUIRED)

# ============================================================================
# Compiler Settings
# ============================================================================

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ENABLE_ASAN "Enable AddressSanitizer" OFF)
option(ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer (GCC/Clang)" OFF)
option(ENABLE_TSAN "Enable ThreadSanitizer (GCC/Clang)" OFF)
option(BENCHMARK_SMOKE "Use a small workload for CI benchmark smoke tests" OFF)
option(ENABLE_ZLIB_INPUT "Enable optional streaming gzip input using installed zlib" OFF)
option(ENABLE_ALLOCATION_PROBE "Build separate Release-only C++ new instrumentation" OFF)

if(ENABLE_ALLOCATION_PROBE)
    # Replacement new/delete is executable-local instrumentation, not a normal
    # sanitizer target or a change to the core/latency benchmark allocator.
    if(ENABLE_ASAN OR ENABLE_UBSAN OR ENABLE_TSAN OR CMAKE_CXX_FLAGS MATCHES "fsanitize")
        message(FATAL_ERROR "Allocation probe must use a separate non-sanitized Release build")
    endif()
    if(CMAKE_CONFIGURATION_TYPES OR NOT CMAKE_BUILD_TYPE STREQUAL "Release")
        message(FATAL_ERROR "Allocation probe requires a single-config -DCMAKE_BUILD_TYPE=Release build")
    endif()
endif()

# No dependency is downloaded by the project. The default build keeps the
# existing dependency footprint; explicit ON requires an available zlib package.
add_library(matching_engine_verified_input INTERFACE)
if(ENABLE_ZLIB_INPUT)
    find_package(ZLIB MODULE REQUIRED)
    target_compile_definitions(matching_engine_verified_input INTERFACE MATCHING_ENGINE_HAS_ZLIB=1)
    target_link_libraries(matching_engine_verified_input INTERFACE ZLIB::ZLIB)
else()
    target_compile_definitions(matching_engine_verified_input INTERFACE MATCHING_ENGINE_HAS_ZLIB=0)
endif()

# Compilation Options
if(MSVC)
    add_compile_options(/W4 /utf-8)
    # Prefer the dynamically linked MSVC runtime. The local toolchain does not
    # ship the static C++ runtime library (libcpmt.lib).
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    add_link_options(/NODEFAULTLIB:libcpmt.lib
        "$<IF:$<CONFIG:Debug>,/DEFAULTLIB:msvcprtd.lib,/DEFAULTLIB:msvcprt.lib>")
else()
    add_compile_options(-Wall -Wextra -Wpedantic -Werror -Wno-unused-parameter)
endif()

if(ENABLE_TSAN)
    if(MSVC)
        message(WARNING "TSan is not supported by MSVC; use Clang/GCC")
    else()
        add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
        add_link_options(-fsanitize=thread)
    endif()
endif()

if(ENABLE_ASAN)
    if(MSVC)
        add_compile_options(/fsanitize=address)
    else()
        add_compile_options(-fsanitize=address -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address)
    endif()
endif()

if(ENABLE_UBSAN)
    if(MSVC)
        message(WARNING "UBSan is not supported by this MSVC configuration; use Clang/GCC")
    else()
        add_compile_options(-fsanitize=undefined -fno-omit-frame-pointer)
        add_link_options(-fsanitize=undefined)
    endif()
endif()

# ============================================================================
# Include Directories
# ============================================================================

include_directories(${CMAKE_SOURCE_DIR}/src)

# ============================================================================
# Main Executable
# ============================================================================

add_executable(matching_engine_demo
    src/main.cpp
)

add_executable(matching_engine_v2_demo
    src/v2_main.cpp
)
target_link_libraries(matching_engine_v2_demo PRIVATE Threads::Threads)

add_executable(matching_engine_market_data_generator
    src/market_data_generator_main.cpp
)

add_executable(matching_engine_itch_inspect
    src/itch_inspect_main.cpp
)
target_link_libraries(matching_engine_itch_inspect PRIVATE matching_engine_verified_input)

# ============================================================================
# Unit Tests
# ============================================================================

add_executable(matching_engine_unit_tests
    tests/unit_tests.cpp
)

# ============================================================================
# Property Tests
# ============================================================================

add_executable(matching_engine_property_tests
    tests/property_tests.cpp
)

add_executable(matching_engine_differential_tests
    tests/differential_tests.cpp
)

# ============================================================================
# Snapshot Tests
# ============================================================================

add_executable(matching_engine_snapshot_tests
    tests/snapshot_tests.cpp
)

add_executable(matching_engine_market_snapshot_tests
    tests/market_snapshot_tests.cpp
)

add_executable(matching_engine_market_manager_tests
    tests/market_manager_tests.cpp
)

add_executable(matching_engine_event_system_tests
    tests/event_system_tests.cpp
)

add_executable(matching_engine_event_delivery_integration_tests
    tests/event_delivery_integration_tests.cpp
)

add_executable(matching_engine_journal_replay_tests
    tests/journal_replay_tests.cpp
)

add_executable(matching_engine_async_logger_tests
    tests/async_logger_tests.cpp
)
target_link_libraries(matching_engine_async_logger_tests PRIVATE Threads::Threads)

add_executable(matching_engine_monitor_tests
    tests/monitor_tests.cpp
)
target_link_libraries(matching_engine_monitor_tests PRIVATE Threads::Threads)

add_executable(matching_engine_market_data_tests
    tests/market_data_tests.cpp
)
target_link_libraries(matching_engine_market_data_tests PRIVATE Threads::Threads)

add_executable(matching_engine_strategy_tests
    tests/strategy_tests.cpp
)
target_link_libraries(matching_engine_strategy_tests PRIVATE Threads::Threads)

add_executable(matching_engine_async_journal_tests
    tests/async_journal_tests.cpp
)
target_link_libraries(matching_engine_async_journal_tests PRIVATE Threads::Threads)

add_executable(matching_engine_command_journal_tests
    tests/command_journal_tests.cpp
)
target_link_libraries(matching_engine_command_journal_tests PRIVATE Threads::Threads)

add_executable(matching_engine_allocation_failure_tests
    tests/allocation_failure_tests.cpp
)

add_executable(matching_engine_order_pool_tests
    tests/order_pool_tests.cpp
)

add_executable(matching_engine_market_data_generator_tests
    tests/market_data_generator_tests.cpp
)
target_link_libraries(matching_engine_market_data_generator_tests PRIVATE Threads::Threads)

add_executable(matching_engine_feed_gateway_tests
    tests/feed_gateway_tests.cpp
)

add_executable(matching_engine_feed_encoder_tests
    tests/feed_encoder_tests.cpp
)

add_executable(matching_engine_itch_binary_reader_tests
    tests/itch_binary_reader_tests.cpp
)

add_executable(matching_engine_itch50_decoder_tests
    tests/itch50_decoder_tests.cpp
)

add_executable(matching_engine_market_data_book_native_tests
    tests/market_data_book_native_tests.cpp
)

add_executable(matching_engine_itch_book_rebuilder_tests
    tests/itch_book_rebuilder_tests.cpp
)

add_executable(matching_engine_itch50_metadata_decoder_tests
    tests/itch50_metadata_decoder_tests.cpp
)

add_executable(matching_engine_itch_metadata_session_tests
    tests/itch_metadata_session_tests.cpp
)

add_executable(matching_engine_itch_trade_ledger_tests
    tests/itch_trade_ledger_tests.cpp
)

add_executable(matching_engine_itch_session_validation_tests
    tests/itch_session_validation_tests.cpp
)

add_executable(matching_engine_itch_report_session_tests
    tests/itch_report_session_tests.cpp
)

add_executable(matching_engine_itch_inspect_tests
    tests/itch_inspect_tests.cpp
)
target_link_libraries(matching_engine_itch_inspect_tests PRIVATE matching_engine_verified_input)

add_executable(matching_engine_sha256_tests tests/sha256_tests.cpp)
add_executable(matching_engine_streaming_gzip_tests tests/streaming_gzip_tests.cpp)
add_executable(matching_engine_itch_verified_input_tests tests/itch_verified_input_tests.cpp)
target_link_libraries(matching_engine_streaming_gzip_tests PRIVATE matching_engine_verified_input)
target_link_libraries(matching_engine_itch_verified_input_tests PRIVATE matching_engine_verified_input)

# Executable-local allocation fault injection; never linked into other targets.
add_executable(matching_engine_native_allocation_tests
    tests/market_data_book_native_allocation_tests.cpp
)

add_executable(matching_engine_public_feed_tests
    tests/public_feed_publisher_tests.cpp
)
target_link_libraries(matching_engine_public_feed_tests PRIVATE Threads::Threads)

add_executable(matching_engine_committed_handoff_tests
    tests/committed_handoff_tests.cpp
)

add_executable(matching_engine_public_feed_benchmark_tests
    tests/public_feed_benchmark_tests.cpp
)
target_include_directories(matching_engine_public_feed_benchmark_tests PRIVATE ${CMAKE_SOURCE_DIR}/benchmarks)
target_link_libraries(matching_engine_public_feed_benchmark_tests PRIVATE Threads::Threads)

add_executable(matching_engine_capacity_metrics_tests
    tests/capacity_metrics_tests.cpp
)

add_executable(matching_engine_risk_engine_tests
    tests/risk_engine_tests.cpp
)

add_executable(matching_engine_order_type_tests
    tests/order_type_tests.cpp
)

# ============================================================================
# Benchmarks
# ============================================================================

add_executable(matching_engine_benchmarks
    benchmarks/perf.cpp
)

add_executable(matching_engine_v2_benchmarks
    benchmarks/v2_perf.cpp
)
target_link_libraries(matching_engine_v2_benchmarks PRIVATE Threads::Threads)
string(TOUPPER "${CMAKE_BUILD_TYPE}" MATCHING_ENGINE_BUILD_TYPE_UPPER)
set(MATCHING_ENGINE_ACTIVE_FLAGS
    "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_${MATCHING_ENGINE_BUILD_TYPE_UPPER}}")
string(STRIP "${MATCHING_ENGINE_ACTIVE_FLAGS}" MATCHING_ENGINE_ACTIVE_FLAGS)
target_compile_definitions(matching_engine_v2_benchmarks PRIVATE
    MATCHING_ENGINE_GIT_COMMIT="${MATCHING_ENGINE_GIT_COMMIT}"
    MATCHING_ENGINE_BUILD_TYPE="${CMAKE_BUILD_TYPE}"
    MATCHING_ENGINE_COMPILER="${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}"
    MATCHING_ENGINE_OS="${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_VERSION}"
    MATCHING_ENGINE_COMPILER_FLAGS="${MATCHING_ENGINE_ACTIVE_FLAGS}"
)
if(BENCHMARK_SMOKE)
    target_compile_definitions(matching_engine_v2_benchmarks PRIVATE
        MATCHING_ENGINE_V2_BENCHMARK_PAIRS=100
    )
endif()

if(ENABLE_ALLOCATION_PROBE)
    add_executable(matching_engine_allocation_meter_tests
        tests/allocation_meter_tests.cpp benchmarks/allocation_meter.cpp)
    target_include_directories(matching_engine_allocation_meter_tests PRIVATE ${CMAKE_SOURCE_DIR}/benchmarks)
    target_compile_definitions(matching_engine_allocation_meter_tests PRIVATE ALLOCATION_METER_TEST_FAILURE_INJECTION=1)
    target_link_libraries(matching_engine_allocation_meter_tests PRIVATE Threads::Threads)

    add_executable(matching_engine_public_feed_allocations
        benchmarks/public_feed_allocations.cpp benchmarks/allocation_meter.cpp)
    target_link_libraries(matching_engine_public_feed_allocations PRIVATE Threads::Threads)
    target_compile_definitions(matching_engine_public_feed_allocations PRIVATE
        MATCHING_ENGINE_GIT_COMMIT="${MATCHING_ENGINE_GIT_COMMIT}"
        MATCHING_ENGINE_BUILD_TYPE="${CMAKE_BUILD_TYPE}"
        MATCHING_ENGINE_COMPILER="${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}"
        MATCHING_ENGINE_OS="${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_VERSION}")
    if(BENCHMARK_SMOKE)
        target_compile_definitions(matching_engine_public_feed_allocations PRIVATE
            MATCHING_ENGINE_ALLOCATION_CYCLES_PER_SYMBOL=25)
    endif()
    install(TARGETS matching_engine_allocation_meter_tests matching_engine_public_feed_allocations DESTINATION bin)
endif()

# ============================================================================
# CTest Integration
# ============================================================================

include(CTest)
if(BUILD_TESTING)
    if(ENABLE_ALLOCATION_PROBE)
        add_test(NAME matching_engine_allocation_meter COMMAND matching_engine_allocation_meter_tests)
        add_test(NAME matching_engine_public_feed_allocations COMMAND matching_engine_public_feed_allocations)
    endif()
    add_test(NAME matching_engine_unit COMMAND matching_engine_unit_tests)
    add_test(NAME matching_engine_properties COMMAND matching_engine_property_tests)
    add_test(NAME matching_engine_differential COMMAND matching_engine_differential_tests)
    add_test(NAME matching_engine_snapshot COMMAND matching_engine_snapshot_tests)
    add_test(NAME matching_engine_market_snapshot COMMAND matching_engine_market_snapshot_tests)
    add_test(NAME matching_engine_market_manager COMMAND matching_engine_market_manager_tests)
    add_test(NAME matching_engine_event_system COMMAND matching_engine_event_system_tests)
    add_test(NAME matching_engine_event_delivery COMMAND matching_engine_event_delivery_integration_tests)
    add_test(NAME matching_engine_journal_replay COMMAND matching_engine_journal_replay_tests)
    add_test(NAME matching_engine_async_logger COMMAND matching_engine_async_logger_tests)
    add_test(NAME matching_engine_monitor COMMAND matching_engine_monitor_tests)
    add_test(NAME matching_engine_market_data COMMAND matching_engine_market_data_tests)
    add_test(NAME matching_engine_strategy COMMAND matching_engine_strategy_tests)
    add_test(NAME matching_engine_async_journal COMMAND matching_engine_async_journal_tests)
    add_test(NAME matching_engine_command_journal COMMAND matching_engine_command_journal_tests)
    add_test(NAME matching_engine_allocation_failure COMMAND matching_engine_allocation_failure_tests)
    add_test(NAME matching_engine_price_ladder_oom
        COMMAND matching_engine_allocation_failure_tests --price-ladder-validation-only)
    add_test(NAME matching_engine_order_pool COMMAND matching_engine_order_pool_tests)
    add_test(NAME matching_engine_market_data_generator COMMAND matching_engine_market_data_generator_tests)
    add_test(NAME matching_engine_feed_gateway COMMAND matching_engine_feed_gateway_tests)
    add_test(NAME matching_engine_feed_encoder COMMAND matching_engine_feed_encoder_tests)
    add_test(NAME matching_engine_itch_binary_reader COMMAND matching_engine_itch_binary_reader_tests)
    add_test(NAME matching_engine_itch50_decoder COMMAND matching_engine_itch50_decoder_tests)
    add_test(NAME matching_engine_market_data_book_native COMMAND matching_engine_market_data_book_native_tests)
    add_test(NAME matching_engine_itch_book_rebuilder COMMAND matching_engine_itch_book_rebuilder_tests)
    add_test(NAME matching_engine_itch50_metadata_decoder COMMAND matching_engine_itch50_metadata_decoder_tests)
    add_test(NAME matching_engine_itch_metadata_session COMMAND matching_engine_itch_metadata_session_tests)
    add_test(NAME matching_engine_itch_trade_ledger COMMAND matching_engine_itch_trade_ledger_tests)
    add_test(NAME matching_engine_itch_session_validation COMMAND matching_engine_itch_session_validation_tests)
    add_test(NAME matching_engine_itch_report_session COMMAND matching_engine_itch_report_session_tests)
    add_test(NAME matching_engine_itch_inspect COMMAND matching_engine_itch_inspect_tests)
    add_test(NAME matching_engine_itch_inspect_help COMMAND matching_engine_itch_inspect --help)
    add_test(NAME matching_engine_sha256 COMMAND matching_engine_sha256_tests)
    add_test(NAME matching_engine_streaming_gzip COMMAND matching_engine_streaming_gzip_tests)
    add_test(NAME matching_engine_itch_verified_input COMMAND matching_engine_itch_verified_input_tests)
    add_test(NAME matching_engine_native_allocation COMMAND matching_engine_native_allocation_tests)
    add_test(NAME matching_engine_public_feed COMMAND matching_engine_public_feed_tests)
    add_test(NAME matching_engine_committed_handoff COMMAND matching_engine_committed_handoff_tests)
    add_test(NAME matching_engine_public_feed_benchmark COMMAND matching_engine_public_feed_benchmark_tests)
    add_test(NAME matching_engine_capacity_metrics COMMAND matching_engine_capacity_metrics_tests)
    add_test(NAME matching_engine_risk_engine COMMAND matching_engine_risk_engine_tests)
    add_test(NAME matching_engine_order_types COMMAND matching_engine_order_type_tests)
    add_test(NAME matching_engine_demo_integration COMMAND matching_engine_demo)
    add_test(NAME matching_engine_v2_demo_integration COMMAND matching_engine_v2_demo)
endif()

# ============================================================================
# Build Types
# ============================================================================

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

if(MSVC)
    set(CMAKE_CXX_FLAGS_DEBUG "/Od /DDEBUG /MDd")
    set(CMAKE_CXX_FLAGS_RELEASE "/O2 /DNDEBUG /MD")
    set(CMAKE_CXX_FLAGS_RELWITHDEBINFO "/O2 /Zi /MD")
else()
    set(CMAKE_CXX_FLAGS_DEBUG "-g -O0 -DDEBUG")
    set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG -march=native")
    set(CMAKE_CXX_FLAGS_RELWITHDEBINFO "-O2 -g")
endif()

# ============================================================================
# Installation
# ============================================================================

if(ENABLE_ALLOCATION_PROBE)
    # Resolve this after the project's build-type overrides above. Do not label
    # CMake's earlier default Release flags as the probe's actual options.
    get_directory_property(MATCHING_ENGINE_ALLOCATION_OPTIONS COMPILE_OPTIONS)
    string(JOIN " " MATCHING_ENGINE_ALLOCATION_OPTIONS_TEXT ${MATCHING_ENGINE_ALLOCATION_OPTIONS})
    set(MATCHING_ENGINE_ALLOCATION_FLAGS
        "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_RELEASE} ${MATCHING_ENGINE_ALLOCATION_OPTIONS_TEXT}")
    string(STRIP "${MATCHING_ENGINE_ALLOCATION_FLAGS}" MATCHING_ENGINE_ALLOCATION_FLAGS)
    target_compile_definitions(matching_engine_public_feed_allocations PRIVATE
        MATCHING_ENGINE_COMPILER_FLAGS="${MATCHING_ENGINE_ALLOCATION_FLAGS}")
endif()

install(TARGETS 
    matching_engine_demo
    matching_engine_v2_demo
    matching_engine_market_data_generator
    matching_engine_itch_inspect
    matching_engine_unit_tests
    matching_engine_property_tests
    matching_engine_snapshot_tests
    matching_engine_market_manager_tests
    matching_engine_event_system_tests
    matching_engine_event_delivery_integration_tests
    matching_engine_journal_replay_tests
    matching_engine_async_logger_tests
    matching_engine_monitor_tests
    matching_engine_market_data_tests
    matching_engine_strategy_tests
    matching_engine_async_journal_tests
    matching_engine_command_journal_tests
    matching_engine_allocation_failure_tests
    matching_engine_order_pool_tests
    matching_engine_feed_encoder_tests
    matching_engine_itch_binary_reader_tests
    matching_engine_itch50_decoder_tests
    matching_engine_market_data_book_native_tests
    matching_engine_itch_book_rebuilder_tests
    matching_engine_itch50_metadata_decoder_tests
    matching_engine_itch_metadata_session_tests
    matching_engine_itch_trade_ledger_tests
    matching_engine_itch_session_validation_tests
    matching_engine_itch_report_session_tests
    matching_engine_itch_inspect_tests
    matching_engine_sha256_tests
    matching_engine_streaming_gzip_tests
    matching_engine_itch_verified_input_tests
    matching_engine_native_allocation_tests
    matching_engine_public_feed_tests
    matching_engine_committed_handoff_tests
    matching_engine_public_feed_benchmark_tests
    matching_engine_market_data_generator_tests
    matching_engine_benchmarks
    matching_engine_v2_benchmarks
    DESTINATION bin
)

# ============================================================================
# Summary
# ============================================================================

message(STATUS "")
message(STATUS "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━")
message(STATUS "  Matching Engine Build Configuration")
message(STATUS "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━")
message(STATUS "  Build type: ${CMAKE_BUILD_TYPE}")
message(STATUS "  C++ Standard: C++${CMAKE_CXX_STANDARD}")
message(STATUS "  Compiler: ${CMAKE_CXX_COMPILER_ID}")
message(STATUS "")
message(STATUS "  Targets:")
message(STATUS "    - matching_engine_demo           (Main demo)")
message(STATUS "    - matching_engine_v2_demo        (V2 infrastructure demo)")
message(STATUS "    - matching_engine_market_data_generator (synthetic CSV generator)")
message(STATUS "    - matching_engine_unit_tests     (Unit tests)")
message(STATUS "    - matching_engine_property_tests (Property tests)")
message(STATUS "    - matching_engine_snapshot_tests (Snapshot tests)")
message(STATUS "    - matching_engine_benchmarks     (Performance)")
message(STATUS "    - matching_engine_v2_benchmarks  (V2 routed event path)")
message(STATUS "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━")
message(STATUS "")
