add_executable(test_cases protocol/test_cases.cpp)
target_link_libraries(test_cases PRIVATE h6xx4)
add_test(NAME protocol_cases
    COMMAND test_cases ${CMAKE_CURRENT_SOURCE_DIR}/data/cases.txt)

# The libsigrok driver's I/O-free protocol code, built against stub headers.
add_library(h6xx4_reference STATIC reference/protocol.c)
target_include_directories(h6xx4_reference
    PUBLIC reference
    PRIVATE reference/stubs)
target_include_directories(h6xx4_reference SYSTEM INTERFACE reference/stubs)
target_link_libraries(h6xx4_reference PRIVATE m)

add_executable(test_differential protocol/test_differential.cpp)
target_link_libraries(test_differential PRIVATE h6xx4 h6xx4_reference)
add_test(NAME protocol_differential COMMAND test_differential)
