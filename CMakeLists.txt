cmake_minimum_required(VERSION 3.22)
project(onodrim LANGUAGES CXX)

# Unoptimized EVE code is ~300x slower: build Release unless asked otherwise
get_property(ONODRIM_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT CMAKE_BUILD_TYPE AND NOT ONODRIM_MULTI_CONFIG)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(ONONDRIM_BUILD_TEST          "Build tests using onodrim"                     OFF )
option(ONONDRIM_BUILD_DOCUMENTATION "Build documentation using Doxygen for Onodrim" OFF )
option(ONONDRIM_ENABLE_SANITIZERS   "Build tests with AddressSanitizer + UBSan"     OFF )
option(ONONDRIM_ENABLE_COVERAGE     "Build tests with coverage instrumentation"     OFF )

##======================================================================================================================
include(${PROJECT_SOURCE_DIR}/cmake/dependencies.cmake)

##======================================================================================================================
## Project setup via copacabana
##======================================================================================================================
set(CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} ${PROJECT_SOURCE_DIR}/cmake ${COPACABANA_SOURCE_DIR}/copacabana/cmake)
include(${COPACABANA_SOURCE_DIR}/copacabana/cmake/copacabana.cmake)
copa_project_version(MAJOR 1 MINOR 0 PATCH 0)

##======================================================================================================================
## Targets
##======================================================================================================================
include(compiler)

##======================================================================================================================
## Summary Display
##======================================================================================================================
if(NOT ONODRIM_QUIET)
  if(CMAKE_BUILD_TYPE)
    message(STATUS "[${PROJECT_NAME}] - Building in ${CMAKE_BUILD_TYPE} mode")
  endif()

  message(STATUS "[${PROJECT_NAME}] - Unit tests              : ${ONONDRIM_BUILD_TEST} (via ONONDRIM_BUILD_TEST)")
  message(STATUS "[${PROJECT_NAME}] - Doxygen                 : ${ONONDRIM_BUILD_DOCUMENTATION} (via ONONDRIM_BUILD_DOCUMENTATION)")
  message(STATUS "[${PROJECT_NAME}] - Sanitizers              : ${ONONDRIM_ENABLE_SANITIZERS} (via ONONDRIM_ENABLE_SANITIZERS)")
  message(STATUS "[${PROJECT_NAME}] - Coverage                : ${ONONDRIM_ENABLE_COVERAGE} (via ONONDRIM_ENABLE_COVERAGE)")
  set(QUIET_OPTION "")
else()
  set(QUIET_OPTION "QUIET")
endif()

##======================================================================================================================
## Pre-commit hooks setup targets
##======================================================================================================================
copa_setup_precommit_hooks(${QUIET_OPTION})

##======================================================================================================================
## Tests
##======================================================================================================================
if(ONONDRIM_BUILD_TEST)
  if(ONONDRIM_ENABLE_SANITIZERS)
    copa_setup_sanitizers(onodrim_test ENABLE_ASAN ENABLE_UBSAN)
  endif()

  enable_testing()
  add_subdirectory(test)

  if(ONONDRIM_ENABLE_COVERAGE)
    copa_setup_coverage(onodrim_test)
  endif()
endif()
