 cmake_minimum_required(VERSION 3.15)

set(TEST_TARGET SystemMonitorL1Tests)

find_package(${NAMESPACE}Plugins REQUIRED)
find_package(${NAMESPACE}Definitions REQUIRED)
find_package(${NAMESPACE}Messaging REQUIRED)
find_package(Threads REQUIRED)
find_package(GTest REQUIRED)

add_executable(${TEST_TARGET}
    SystemMonitorImplementationTest.cpp
    SystemMonitorNotificationTest.cpp
    Tests/SystemMonitorTest.cpp
)

target_compile_features(${TEST_TARGET}
    PRIVATE
        cxx_std_14
)

target_compile_options(${TEST_TARGET}
    PRIVATE
        -Wall
        -Wextra
        -Wpedantic
)

target_include_directories(${TEST_TARGET}
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
        ${CMAKE_CURRENT_LIST_DIR}/../../SystemMonitor
        ${CMAKE_CURRENT_LIST_DIR}/../../Helpers
)

target_link_libraries(${TEST_TARGET}
    PRIVATE
        ${NAMESPACE}SystemMonitorImplementation
        ${NAMESPACE}Plugins::${NAMESPACE}Plugins
        ${NAMESPACE}Definitions::${NAMESPACE}Definitions
        ${NAMESPACE}Messaging::${NAMESPACE}Messaging
        GTest::gtest
        GTest::gmock
        GTest::gtest_main
        Threads::Threads
)

add_test(
    NAME ${TEST_TARGET}
    COMMAND ${TEST_TARGET}
)