# If not stated otherwise in this file or this component's license file the
# following copyright and licenses apply:
#
# Copyright 2020 RDK Management
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

set(PLUGIN_NAME XCast)
set(MODULE_NAME ${NAMESPACE}${PLUGIN_NAME})
set(PLUGIN_IMPLEMENTATION ${MODULE_NAME}Implementation)

set(PLUGIN_XCAST_AUTOSTART "false" CACHE STRING "Automatically start XCast plugin")
set(PLUGIN_XCAST_STARTUPORDER "" CACHE STRING "To configure startup order of XCast plugin")
set(PLUGIN_XCAST_MODE "Local" CACHE STRING "Controls if the plugin should run in its own process, in process or remote")
set(CXX_STD "11" CACHE STRING "C++ standard selected for XCast by the Thunder build")
set(XCAST_DEVICE_PROPERTIES_FILE "/etc/device.properties" CACHE FILEPATH "Device properties file used by XCast")
set(XCAST_GPID_FILE "/tmp/gpid.txt" CACHE FILEPATH "GPID file used by XCast")
set(XCAST_AUTH_DEVICE_ID_FILE "/opt/www/authService/deviceid.dat" CACHE FILEPATH "Authentication device ID file")
set(XCAST_WHITEBOX_DEVICE_ID_FILE "/opt/www/whitebox/wbdevice.dat" CACHE FILEPATH "Whitebox device ID file")
set(XCAST_WIFI_INTERFACE_FILE "/opt/wifi_interface" CACHE FILEPATH "Wi-Fi interface marker file")
set(XCAST_WIFI_ON_FILE "/tmp/wifi-on" CACHE FILEPATH "Wi-Fi active marker file")
set(XCAST_POWER_RETRY_INTERVAL_MS "200" CACHE STRING "PowerManager retry interval in milliseconds")
set(XCAST_POWER_RETRY_COUNT "25" CACHE STRING "PowerManager retry count")
set(XCAST_SYSTEM_CALLSIGN "org.rdk.System" CACHE STRING "SystemServices plugin callsign")
set(XCAST_NETWORK_MANAGER_CALLSIGN "org.rdk.NetworkManager" CACHE STRING "NetworkManager plugin callsign")
set(XCAST_APP_MANAGER_CALLSIGN "org.rdk.AppManager" CACHE STRING "AppManager plugin callsign")
set(XCAST_APP_ACTIONS_CALLSIGN "org.rdk.AppActions" CACHE STRING "AppActions plugin callsign")
set(XCAST_POWER_MANAGER_CALLSIGN "org.rdk.PowerManager" CACHE STRING "PowerManager plugin callsign")
set(XCAST_DEVICE_INFO_CALLSIGN "DeviceInfo" CACHE STRING "DeviceInfo plugin callsign")

find_package(${NAMESPACE}Plugins REQUIRED)
find_package(${NAMESPACE}Helpers CONFIG REQUIRED)
find_package(RFC)
find_package(GLIB REQUIRED)
find_package(WPEFrameworkSecurityUtil)
find_package(${NAMESPACE}Definitions REQUIRED)
if(NOT WPEFRAMEWORK_SECURITYUTIL_FOUND)
    add_definitions(-DSECURITY_TOKEN_ENABLED=0)
endif()

find_library(GLIB_LIBRARY NAMES glib-2.0)

find_library(XDIAL_LIBRARIES NAMES gdial-server)

if (USE_THUNDER_R4)
    find_package(${NAMESPACE}COM REQUIRED)
else ()
    find_package(${NAMESPACE}Protocols REQUIRED)
endif (USE_THUNDER_R4)

add_library(${MODULE_NAME} SHARED
        XCast.cpp
        Module.cpp)

set_target_properties(${MODULE_NAME} PROPERTIES
        CXX_STANDARD ${CXX_STD}
        CXX_STANDARD_REQUIRED YES)

target_compile_definitions(${MODULE_NAME} PRIVATE MODULE_NAME=Plugin_${PLUGIN_NAME})


target_link_libraries(${MODULE_NAME} PRIVATE ${NAMESPACE}Plugins::${NAMESPACE}Plugins ${NAMESPACE}Definitions::${NAMESPACE}Definitions ${NAMESPACE}::${NAMESPACE}Helpers)

install(TARGETS ${MODULE_NAME}
        DESTINATION lib/${STORAGE_DIRECTORY}/plugins)

add_library(${PLUGIN_IMPLEMENTATION} SHARED
        XCastImplementation.cpp
        Module.cpp
        XCastManager.cpp)
        
target_link_libraries(${PLUGIN_IMPLEMENTATION}
        PRIVATE
        ${NAMESPACE}Plugins::${NAMESPACE}Plugins
        ${NAMESPACE}::${NAMESPACE}Helpers)
target_compile_definitions(${PLUGIN_IMPLEMENTATION} PRIVATE
        XCAST_DEVICE_PROPERTIES_FILE="${XCAST_DEVICE_PROPERTIES_FILE}"
        XCAST_GPID_FILE="${XCAST_GPID_FILE}"
        XCAST_AUTH_DEVICE_ID_FILE="${XCAST_AUTH_DEVICE_ID_FILE}"
        XCAST_WHITEBOX_DEVICE_ID_FILE="${XCAST_WHITEBOX_DEVICE_ID_FILE}"
        XCAST_WIFI_INTERFACE_FILE="${XCAST_WIFI_INTERFACE_FILE}"
        XCAST_WIFI_ON_FILE="${XCAST_WIFI_ON_FILE}"
        XCAST_POWER_RETRY_INTERVAL_MS=${XCAST_POWER_RETRY_INTERVAL_MS}
        XCAST_POWER_RETRY_COUNT=${XCAST_POWER_RETRY_COUNT}
        XCAST_SYSTEM_CALLSIGN="${XCAST_SYSTEM_CALLSIGN}"
        XCAST_NETWORK_MANAGER_CALLSIGN="${XCAST_NETWORK_MANAGER_CALLSIGN}"
        XCAST_APP_MANAGER_CALLSIGN="${XCAST_APP_MANAGER_CALLSIGN}"
        XCAST_APP_ACTIONS_CALLSIGN="${XCAST_APP_ACTIONS_CALLSIGN}"
        XCAST_POWER_MANAGER_CALLSIGN="${XCAST_POWER_MANAGER_CALLSIGN}"
        XCAST_DEVICE_INFO_CALLSIGN="${XCAST_DEVICE_INFO_CALLSIGN}")
set_target_properties(${PLUGIN_IMPLEMENTATION} PROPERTIES
        CXX_STANDARD ${CXX_STD}
        CXX_STANDARD_REQUIRED YES)	
		

if (USE_THUNDER_R4)
target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE ${NAMESPACE}COM::${NAMESPACE}COM)
else ()
target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE ${NAMESPACE}Protocols::${NAMESPACE}Protocols)
endif (USE_THUNDER_R4)


find_package(IARMBus)
find_package(CEC)
find_library(NMPROXY_LIB NAMES ${NAMESPACE}NetworkManagerProxy PATHS ${CMAKE_SYSROOT}/usr/lib/wpeframework/proxystubs)

if (RDK_SERVICE_L2_TEST)
    message ("L2 test Enabled")
    find_library(TESTMOCKLIB_LIBRARIES NAMES TestMocklib)
    if (TESTMOCKLIB_LIBRARIES)
        message ("linking mock libraries ${TESTMOCKLIB_LIBRARIES} library")
        target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE ${TESTMOCKLIB_LIBRARIES})
    else (TESTMOCKLIB_LIBRARIES)
        message ("Require ${TESTMOCKLIB_LIBRARIES} library")
    endif (TESTMOCKLIB_LIBRARIES)
endif()

target_include_directories(${PLUGIN_IMPLEMENTATION} PRIVATE ${IARMBUS_INCLUDE_DIRS})
target_include_directories(${PLUGIN_IMPLEMENTATION} PRIVATE ../helpers)
target_include_directories(${PLUGIN_IMPLEMENTATION} PRIVATE ${GLIB_INCLUDE_DIRS})
target_include_directories(${PLUGIN_IMPLEMENTATION} PRIVATE ${RFC_INCLUDE_DIRS} ../helpers)

if(NOT RDK_SERVICES_L1_TEST)
    if(NMPROXY_LIB)
        message(STATUS "Found NMPROXY_LIB: ${NMPROXY_LIB}")
    else()
        message(FATAL_ERROR "NMPROXY_LIB not found! Please check the path and library name.")
    endif()
    target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE ${NAMESPACE}Plugins::${NAMESPACE}Plugins ${RFC_LIBRARIES} ${IARMBUS_LIBRARIES} ${XDIAL_LIBRARIES} ${NMPROXY_LIB} ${NAMESPACE}Definitions::${NAMESPACE}Definitions)
else(RDK_SERVICES_L1_TEST)
      target_link_libraries(${PLUGIN_IMPLEMENTATION} PRIVATE ${NAMESPACE}Plugins::${NAMESPACE}Plugins ${RFC_LIBRARIES} ${IARMBUS_LIBRARIES} ${NAMESPACE}Definitions::${NAMESPACE}Definitions)
endif()


set_source_files_properties(XCast.cpp PROPERTIES COMPILE_FLAGS "-fexceptions")

target_link_libraries(${PLUGIN_IMPLEMENTATION} PUBLIC ${NAMESPACE}Plugins::${NAMESPACE}Plugins ${IARMBUS_LIBRARIES} ${GLIB_LIBRARIES} ${RFC_LIBRARIES})

install(TARGETS ${PLUGIN_IMPLEMENTATION}
        DESTINATION lib/${STORAGE_DIRECTORY}/plugins)

write_config(${PLUGIN_NAME})
