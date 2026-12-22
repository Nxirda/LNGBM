##======================================================================================================================
## Common compiler options
##======================================================================================================================
add_library(onodrim_opts INTERFACE)

target_compile_features ( onodrim_opts INTERFACE  cxx_std_20 )

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
      target_compile_options( onodrim_opts INTERFACE /W3 /WX /EHsc )
  else()
    target_compile_options( onodrim_opts INTERFACE -Wshadow -Werror -Wall -Wextra -Wunused-variable -Wdocumentation)
  endif()
elseif (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    target_compile_options( onodrim_opts INTERFACE /W3 /WX /EHsc /Zc:preprocessor)
else()
  target_compile_options( onodrim_opts INTERFACE -Wshadow -Werror -Wall -Wextra -Wunused-variable)
endif()

##======================================================================================================================
## Header-only library target
##======================================================================================================================
add_library(onodrim INTERFACE)
add_library(onodrim::onodrim ALIAS onodrim)

target_include_directories( onodrim INTERFACE
                            $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
                          )
target_link_libraries(onodrim INTERFACE kumi::kumi eve::eve meatballs::meatballs)

##======================================================================================================================
## Compiler options for Unit Tests
##======================================================================================================================
if(ONONDRIM_BUILD_TEST)
  add_library(onodrim_test INTERFACE)
  target_link_libraries(onodrim_test INTERFACE onodrim onodrim_opts tts::tts)
  target_include_directories(onodrim_test INTERFACE ${PROJECT_SOURCE_DIR}/test ${PROJECT_SOURCE_DIR}/app)
  target_compile_definitions(onodrim_test INTERFACE ONODRIM_DATA_DIR="${PROJECT_SOURCE_DIR}/data")
endif()

##======================================================================================================================
## Command-line program: build/onodrim (app/cli.hpp holds it, app/main.cpp calls it)
##======================================================================================================================
add_executable(onodrim_cli app/main.cpp)
set_target_properties(onodrim_cli PROPERTIES OUTPUT_NAME onodrim)
target_link_libraries(onodrim_cli PRIVATE onodrim onodrim_opts)
