cmake_minimum_required(VERSION 3.21)
project(mmsim VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(MMSIM_BUILD_TESTS "Build the C++ unit tests" OFF)
option(MMSIM_WITH_OPTLIB "Link optlib for pricing and Greeks" OFF)
option(MMSIM_BUILD_BENCHMARKS "Build the benchmarks (fetches Google Benchmark)" OFF)
option(MMSIM_BUILD_PYTHON "Build the Python module mmsim._core (fetches pybind11)" OFF)

include(FetchContent)

add_library(mmsim
    cpp/src/version.cpp
    cpp/src/sim/sim_venue.cpp
    cpp/src/book/order_book.cpp
    cpp/src/sim/order_flow.cpp
    cpp/src/strategy/delta_hedger.cpp
    cpp/src/strategy/simple_market_maker.cpp
    cpp/src/backtest/backtest.cpp
    cpp/src/backtest/recorder.cpp
    cpp/src/core/options.cpp
    cpp/src/sim/optlib_fair_value.cpp
)
add_library(mmsim::mmsim ALIAS mmsim)
target_include_directories(mmsim PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/cpp/include>
)

if(MSVC)
    target_compile_options(mmsim PRIVATE /W4 /permissive-)
else()
    target_compile_options(mmsim PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MMSIM_WITH_OPTLIB)
    # Pin optlib to a tagged release once it exports the optlib::optlib target.
    FetchContent_Declare(
        optlib
        GIT_REPOSITORY https://github.com/Salvonix/optlib-quant.git
        GIT_TAG        v0.1.1
    )
    FetchContent_MakeAvailable(optlib)
    target_link_libraries(mmsim PUBLIC optlib::optlib)
    target_compile_definitions(mmsim PUBLIC MMSIM_WITH_OPTLIB=1)
endif()

add_executable(mmsim_backtest cpp/apps/backtest_main.cpp)
target_link_libraries(mmsim_backtest PRIVATE mmsim::mmsim)

add_executable(mmsim_hedge_sweep cpp/apps/hedge_sweep_main.cpp)
target_link_libraries(mmsim_hedge_sweep PRIVATE mmsim::mmsim)

add_executable(mmsim_skew_sweep cpp/apps/skew_sweep_main.cpp)
target_link_libraries(mmsim_skew_sweep PRIVATE mmsim::mmsim)

add_executable(mmsim_informed_sweep cpp/apps/informed_sweep_main.cpp)
target_link_libraries(mmsim_informed_sweep PRIVATE mmsim::mmsim)

add_executable(mmsim_vol_sweep cpp/apps/vol_sweep_main.cpp)
target_link_libraries(mmsim_vol_sweep PRIVATE mmsim::mmsim)

if(MMSIM_BUILD_PYTHON)
    set(PYBIND11_FINDPYTHON ON)
    FetchContent_Declare(
        pybind11
        GIT_REPOSITORY https://github.com/pybind/pybind11.git
        GIT_TAG v2.13.6
    )
    FetchContent_MakeAvailable(pybind11)
    pybind11_add_module(_core bindings/module.cpp)
    target_link_libraries(_core PRIVATE mmsim::mmsim)
    # Straight into the Python package, without a Release/ or Debug/ subfolder, so
    # `import mmsim._core` works with the editable install (pip install -e .).
    set_target_properties(_core PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_SOURCE_DIR}/python/mmsim>"
        RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_SOURCE_DIR}/python/mmsim>")
endif()

if(MMSIM_BUILD_BENCHMARKS)
    set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
    set(BENCHMARK_ENABLE_GTEST_TESTS OFF CACHE BOOL "" FORCE)
    set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
    set(BENCHMARK_ENABLE_WERROR OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        benchmark
        GIT_REPOSITORY https://github.com/google/benchmark.git
        GIT_TAG v1.9.1
    )
    FetchContent_MakeAvailable(benchmark)
    add_executable(mmsim_bench cpp/bench/bench_order_book.cpp cpp/bench/bench_backtest.cpp)
    target_link_libraries(mmsim_bench PRIVATE mmsim::mmsim benchmark::benchmark_main)
endif()

if(MMSIM_BUILD_TESTS)
    enable_testing()
    FetchContent_Declare(
        doctest
        GIT_REPOSITORY https://github.com/doctest/doctest.git
        GIT_TAG        v2.4.12
    )
    FetchContent_MakeAvailable(doctest)

    add_executable(mmsim_tests
        cpp/tests/test_main.cpp
        cpp/tests/test_version.cpp
        cpp/tests/test_order_book.cpp
        cpp/tests/test_order_book_random.cpp
        cpp/tests/test_order_flow.cpp   
        cpp/tests/test_optlib_link.cpp
        cpp/tests/test_venue.cpp
        cpp/tests/test_sim_venue.cpp
        cpp/tests/test_market_maker.cpp
        cpp/tests/test_options.cpp
        cpp/tests/test_optlib_fair_value.cpp
        cpp/tests/test_delta_hedger.cpp
        cpp/tests/test_informed.cpp
        cpp/tests/test_vol_estimator.cpp
        cpp/tests/test_attribution.cpp
        cpp/tests/test_recorder.cpp
    )
    target_link_libraries(mmsim_tests PRIVATE mmsim::mmsim doctest::doctest)
    target_compile_definitions(mmsim_tests PRIVATE DOCTEST_CONFIG_USE_STD_HEADERS)
    add_test(NAME mmsim_tests COMMAND mmsim_tests)
endif()
