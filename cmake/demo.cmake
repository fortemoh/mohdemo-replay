include_guard(GLOBAL)

include(utils/set_output_dirs)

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

# Lists the frags in demos for the replay app. It runs each demo in a process of
# its own with fork.
if(UNIX AND BUILD_CLIENT)
    find_package(Threads REQUIRED)
    add_executable(mohdemo
        ${SOURCE_DIR}/demo/demo_tool.cpp
        ${SOURCE_DIR}/demo/demo_cache.cpp
        ${SOURCE_DIR}/demo/demo_query.cpp
    )
    target_link_libraries(mohdemo PRIVATE demo Threads::Threads)
    set_output_dirs(mohdemo)
    install(TARGETS mohdemo DESTINATION ${INSTALL_BINDIR_FULL})
endif()
