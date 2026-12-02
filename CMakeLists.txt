###
# If not stated otherwise in this file or this component's LICENSE
# file the following copyright and licenses apply:
#
# Copyright 2024 RDK Management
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
###

 cmake_minimum_required(VERSION 3.15)

find_package(WPEFramework)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake/")

string(TOLOWER "${NAMESPACE}" STORAGE_DIRECTORY)

include(CmakeHelperFunctions)

option(BUILD_L1_TESTS "Build SystemMonitor L1 tests" ON)
option(BUILD_L2_TESTS "Build SystemMonitor in-process integration tests" OFF)
option(PLUGIN_SYSTEMMONITOR "Enable SystemMonitor plugin" ON)

if(PLUGIN_SYSTEMMONITOR OR BUILD_L1_TESTS OR BUILD_L2_TESTS)
    add_subdirectory(SystemMonitor)
endif()

if(BUILD_L1_TESTS)
    enable_testing()
    add_subdirectory(Tests/L1Tests)
endif()

if(BUILD_L2_TESTS)
    enable_testing()
    add_subdirectory(Tests/L2Tests)
endif()

 