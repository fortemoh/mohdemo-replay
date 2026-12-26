include_guard(GLOBAL)

# What happens in demos: compiled into the game too
set(DEMO_SOURCES
    ${SOURCE_DIR}/demo/demo_index.cpp
    ${SOURCE_DIR}/demo/demo_obituary.cpp
    ${SOURCE_DIR}/demo/demo_plan.cpp
    ${SOURCE_DIR}/demo/demo_roster.cpp
)

# The same with the message code it needs, for programs without the game
add_library(demo STATIC EXCLUDE_FROM_ALL
    ${DEMO_SOURCES}
    ${SOURCE_DIR}/demo/demo_standalone.cpp
    ${SOURCE_DIR}/qcommon/msg.cpp
    ${SOURCE_DIR}/qcommon/huffman.cpp
    ${SOURCE_DIR}/qcommon/bg_compat.cpp
    ${SOURCE_DIR}/qcommon/q_shared.c
    ${SOURCE_DIR}/qcommon/q_math.c
    ${SOURCE_DIR}/qcommon/common_light.c
)
