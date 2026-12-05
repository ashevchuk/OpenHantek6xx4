add_library(storage STATIC
    framefile.cpp
    recording.cpp
    settingsstore.cpp
)
target_include_directories(storage PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(storage PUBLIC processing Qt6::Core)
