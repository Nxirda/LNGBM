##======================================================================================================================
##  KUMI - Compact C++20 Tuple Toolbox
##  Copyright : KUMI Project Contributors
##  SPDX-License-Identifier: BSL-1.0
##======================================================================================================================

##======================================================================================================================
## Download and setup CPM
##======================================================================================================================
set(CPM_DOWNLOAD_VERSION 0.43.1)

if(CPM_SOURCE_CACHE)
  set(CPM_DOWNLOAD_LOCATION "${CPM_SOURCE_CACHE}/cpm/CPM_${CPM_DOWNLOAD_VERSION}.cmake")
elseif(DEFINED ENV{CPM_SOURCE_CACHE})
  set(CPM_DOWNLOAD_LOCATION "$ENV{CPM_SOURCE_CACHE}/cpm/CPM_${CPM_DOWNLOAD_VERSION}.cmake")
else()
  set(CPM_DOWNLOAD_LOCATION "${CMAKE_BINARY_DIR}/cmake/CPM_${CPM_DOWNLOAD_VERSION}.cmake")
endif()

if(NOT (EXISTS ${CPM_DOWNLOAD_LOCATION}))
  message(STATUS "[${PROJECT_NAME}] Downloading CPM.cmake to ${CPM_DOWNLOAD_LOCATION}")
  file(DOWNLOAD
       https://github.com/TheLartians/CPM.cmake/releases/download/v${CPM_DOWNLOAD_VERSION}/CPM.cmake
       ${CPM_DOWNLOAD_LOCATION}
  )
endif()

include(${CPM_DOWNLOAD_LOCATION})

##======================================================================================================================
## Retrieve dependencies (for now we just steal this)
##======================================================================================================================
## The same commit as the reusable workflows in .github/workflows/ci.yml: update both together
CPMAddPackage(NAME COPACABANA GITHUB_REPOSITORY jfalcou/copacabana GIT_TAG ea884c74603548f398b4fd6b5a9d86f4947085bc)

CPMAddPackage(NAME KUMI   GITHUB_REPOSITORY jfalcou/kumi
              GIT_TAG main
              SYSTEM YES
              OPTIONS "KUMI_BUILD_TEST OFF"
                      "KUMI_BUILD_DOCUMENTATION OFF"
                      "KUMI_QUIET ON"
              )

CPMAddPackage(NAME EVE    GITHUB_REPOSITORY jfalcou/eve
              GIT_TAG main
              SYSTEM YES
              OPTIONS "EVE_BUILD_TEST OFF"
                      "EVE_BUILD_BENCHMARKS OFF"
                      "EVE_BUILD_DOCUMENTATION OFF"
                      "EVE_BUILD_RANDOM OFF"
                      "EVE_QUIET ON"
              )

if(ONONDRIM_BUILD_TEST)
  CPMAddPackage(NAME TTS  GITHUB_REPOSITORY jfalcou/tts
                GIT_TAG main
                SYSTEM YES
                OPTIONS "TTS_BUILD_TEST OFF"
                        "TTS_BUILD_DOCUMENTATION OFF"
                        "TTS_QUIET ON"
                )
endif()
