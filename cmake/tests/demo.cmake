#
# The demo library and tool (code/demo)
#

foreach(TEST demo_obituary demo_plan demo_index)
    add_executable(test_${TEST} ${SOURCE_DIR}/demo/tests/test_${TEST}.cpp)
    target_link_libraries(test_${TEST} PRIVATE demo)
    add_test(NAME test_${TEST} COMMAND test_${TEST})
    set_tests_properties(test_${TEST} PROPERTIES TIMEOUT 60)
endforeach()

if(TARGET mohdemo)
    add_executable(test_demo_query
        ${SOURCE_DIR}/demo/tests/test_demo_query.cpp
        ${SOURCE_DIR}/demo/demo_cache.cpp
        ${SOURCE_DIR}/demo/demo_query.cpp
    )
    target_link_libraries(test_demo_query PRIVATE demo Threads::Threads)
    add_dependencies(test_demo_query mohdemo)
    add_test(NAME test_demo_query COMMAND test_demo_query $<TARGET_FILE:mohdemo>)
    set_tests_properties(test_demo_query PROPERTIES TIMEOUT 60)
endif()
