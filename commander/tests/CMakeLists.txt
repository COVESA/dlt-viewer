# Tests for the dlt-commander export code path.
#
# The tests live in their own executable because they need the plugins
# (non verbose, segmentation) that dlt-commander loads at run time, and they
# have to run from the binary directory so that the plugin lookup finds
# bin/plugins. dlt-commander itself does not link them.

find_package(GTest)
if(NOT GTest_FOUND)
    return()
endif()

add_executable(test_dltfileexporter
    test_dltfileexporter.cpp
    ../dltfileexporter.cpp
    ../pluginlifecycle.cpp)

target_include_directories(test_dltfileexporter PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/..
    ${CMAKE_CURRENT_SOURCE_DIR}/../..)

target_compile_definitions(test_dltfileexporter PRIVATE
    TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../..")

target_link_libraries(test_dltfileexporter
    qdlt
    GTest::gtest
    ${QT_PREFIX}::Core
    ${QT_PREFIX}::Widgets)

set_target_properties(test_dltfileexporter PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

add_dependencies(test_dltfileexporter nonverboseplugin)

add_test(
    NAME test_dltfileexporter
    COMMAND $<TARGET_FILE:test_dltfileexporter>
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
