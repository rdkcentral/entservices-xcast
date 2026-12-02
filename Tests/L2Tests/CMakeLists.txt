cmake_minimum_required(VERSION 3.15)

set(TEST_TARGET SystemMonitorL2Tests)

set(ENTSERVICES_TESTFRAMEWORK_ROOT
    "${CMAKE_CURRENT_LIST_DIR}/../../../entservices-testframework"
    CACHE PATH "Path to entservices-testframework providing Tests/mocks/thunder"
)

find_path(SYSTEMMONITOR_L2_MOCK_INCLUDE_DIR
    NAMES ServiceMock.h
    HINTS "${ENTSERVICES_TESTFRAMEWORK_ROOT}/Tests/mocks/thunder"
)

if(NOT SYSTEMMONITOR_L2_MOCK_INCLUDE_DIR
        OR NOT EXISTS "${SYSTEMMONITOR_L2_MOCK_INCLUDE_DIR}/COMLinkMock.h")
    message(FATAL_ERROR
        "SystemMonitor L2 tests require entservices-testframework Thunder mocks. "
        "Set ENTSERVICES_TESTFRAMEWORK_ROOT to the framework checkout."
    )
endif()

find_package(${NAMESPACE}Plugins REQUIRED)
find_package(${NAMESPACE}Definitions REQUIRED)
find_package(${NAMESPACE}Messaging REQUIRED)
find_package(CompileSettingsDebug CONFIG REQUIRED)
find_package(Threads REQUIRED)
find_package(GTest REQUIRED)

add_executable(${TEST_TARGET}
    Tests/SystemMonitorL2Test.cpp
)

target_compile_features(${TEST_TARGET} PRIVATE cxx_std_14)

if(USE_THUNDER_R4)
    target_compile_definitions(${TEST_TARGET} PRIVATE USE_THUNDER_R4)
endif()

target_include_directories(${TEST_TARGET}
    PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/../../SystemMonitor"
        "${CMAKE_CURRENT_LIST_DIR}/../../Helpers"
        "${SYSTEMMONITOR_L2_MOCK_INCLUDE_DIR}"
)

target_link_libraries(${TEST_TARGET}
    PRIVATE
        ${NAMESPACE}SystemMonitor
        ${NAMESPACE}SystemMonitorImplementation
        CompileSettingsDebug::CompileSettingsDebug
        ${NAMESPACE}Plugins::${NAMESPACE}Plugins
        ${NAMESPACE}Definitions::${NAMESPACE}Definitions
        ${NAMESPACE}Messaging::${NAMESPACE}Messaging
        GTest::gmock
        GTest::gtest_main
        Threads::Threads
)

add_test(NAME ${TEST_TARGET} COMMAND ${TEST_TARGET})
set_tests_properties(${TEST_TARGET} PROPERTIES LABELS "L2")