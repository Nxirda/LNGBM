##======================================================================================================================
## Unit tests
##======================================================================================================================
copa_setup_test_targets()

copa_glob_unit( QUIET IMPLICIT
                PATTERN "unit/*.cpp" INTERFACE onodrim_test
                RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
              )
