#
# Whose view a spectator's snapshots are (code/cgame/cg_followeyes.c)
#

add_executable(test_follow_eyes
    ${SOURCE_DIR}/cgame/tests/test_follow_eyes.c
    ${SOURCE_DIR}/cgame/cg_followeyes.c
    ${SOURCE_DIR}/qcommon/q_math.c
    ${SOURCE_DIR}/qcommon/q_shared.c
    ${SOURCE_DIR}/qcommon/common_light.c
)

target_compile_definitions(test_follow_eyes PRIVATE CGAME_DLL)
target_include_directories(test_follow_eyes PRIVATE
    ${SOURCE_DIR}
    ${SOURCE_DIR}/cgame
    ${SOURCE_DIR}/fgame
    ${SOURCE_DIR}/qcommon
)

if (UNIX)
    target_link_libraries(test_follow_eyes PRIVATE m)
endif()

add_test(NAME test_follow_eyes COMMAND test_follow_eyes)
set_tests_properties(test_follow_eyes PROPERTIES TIMEOUT 15)
