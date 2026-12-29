#
# The replay app, against a fake tool, game and FFmpeg (replay/tests)
#

find_program(PYTHON3_PROGRAM NAMES python3 python)
if(PYTHON3_PROGRAM)
    execute_process(COMMAND ${PYTHON3_PROGRAM} -c "import PySide6.QtWidgets"
        RESULT_VARIABLE NO_PYSIDE6 OUTPUT_QUIET ERROR_QUIET)
endif()

if(NOT PYTHON3_PROGRAM OR NO_PYSIDE6)
    message(STATUS "Not testing the replay app: python3 with PySide6 not found")
else()
    foreach(name runtime jobs tool game recorder videos window)
        add_test(NAME test_replay_${name}
            COMMAND ${PYTHON3_PROGRAM} -m unittest replay.tests.test_${name}
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
        set_tests_properties(test_replay_${name} PROPERTIES TIMEOUT 120)
    endforeach()
endif()
