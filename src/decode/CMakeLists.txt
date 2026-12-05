add_library(decode STATIC decoder.cpp)
target_include_directories(decode PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(decode PRIVATE PkgConfig::SRD)
