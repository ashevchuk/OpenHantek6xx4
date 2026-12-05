add_library(processing STATIC
    scopesettings.cpp
    traces.cpp
)
target_include_directories(processing PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(processing PUBLIC h6xx4)
