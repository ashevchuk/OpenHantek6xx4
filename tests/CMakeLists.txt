add_executable(test_cases protocol/test_cases.cpp)
target_link_libraries(test_cases PRIVATE h6xx4)
add_test(NAME protocol_cases
    COMMAND test_cases ${CMAKE_CURRENT_SOURCE_DIR}/data/cases.txt)

add_executable(test_dds protocol/test_dds.cpp)
target_link_libraries(test_dds PRIVATE h6xx4)
add_test(NAME protocol_dds
    COMMAND test_dds ${CMAKE_CURRENT_SOURCE_DIR}/data/dds_cases.txt)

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

# Recorded SDK traffic, kept compressed in the repository.
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/replay.txt
    COMMAND ${CMAKE_COMMAND} -E tar xJf ${CMAKE_CURRENT_SOURCE_DIR}/data/replay.tar.xz
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/data/replay.tar.xz
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_custom_target(replay_data ALL DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/replay.txt)

add_executable(test_replay device/test_replay.cpp)
target_link_libraries(test_replay PRIVATE h6xx4)
add_dependencies(test_replay replay_data)
add_test(NAME device_replay COMMAND test_replay ${CMAKE_CURRENT_BINARY_DIR}/replay.txt)

add_executable(test_layout device/test_layout.cpp)
target_link_libraries(test_layout PRIVATE h6xx4)
add_test(NAME device_layout COMMAND test_layout)

add_executable(test_calibration device/test_calibration.cpp)
target_link_libraries(test_calibration PRIVATE h6xx4)
add_test(NAME calibration COMMAND test_calibration)

add_executable(test_traces processing/test_traces.cpp)
target_link_libraries(test_traces PRIVATE processing)
add_test(NAME processing_traces COMMAND test_traces)

add_executable(test_scopesettings processing/test_scopesettings.cpp)
target_link_libraries(test_scopesettings PRIVATE processing)
add_test(NAME processing_scopesettings COMMAND test_scopesettings)

add_executable(test_analysis processing/test_analysis.cpp)
target_link_libraries(test_analysis PRIVATE processing)
add_test(NAME processing_analysis COMMAND test_analysis)

add_executable(test_cursors processing/test_cursors.cpp)
target_link_libraries(test_cursors PRIVATE processing)
add_test(NAME processing_cursors COMMAND test_cursors)

add_executable(test_autoset processing/test_autoset.cpp)
target_link_libraries(test_autoset PRIVATE processing)
add_test(NAME processing_autoset COMMAND test_autoset)

add_executable(test_generator processing/test_generator.cpp)
target_link_libraries(test_generator PRIVATE processing)
add_test(NAME processing_generator COMMAND test_generator)

add_executable(test_ascii decode/test_ascii.cpp)
target_link_libraries(test_ascii PRIVATE decode)
add_test(NAME decode_ascii COMMAND test_ascii)

add_executable(test_framefile storage/test_framefile.cpp)
target_link_libraries(test_framefile PRIVATE storage)
add_test(NAME storage_framefile COMMAND test_framefile)

add_executable(test_pulse protocol/test_pulse.cpp)
target_link_libraries(test_pulse PRIVATE h6xx4)
add_test(NAME protocol_pulse COMMAND test_pulse)

add_executable(test_averager processing/test_averager.cpp)
target_link_libraries(test_averager PRIVATE processing)
add_test(NAME processing_averager COMMAND test_averager)

add_executable(test_math processing/test_math.cpp)
target_link_libraries(test_math PRIVATE processing)
add_test(NAME processing_math COMMAND test_math)

add_executable(test_generatorstore storage/test_generatorstore.cpp)
target_link_libraries(test_generatorstore PRIVATE storage)
add_test(NAME storage_generator COMMAND test_generatorstore)

add_executable(test_recording storage/test_recording.cpp)
target_link_libraries(test_recording PRIVATE storage)
add_test(NAME storage_recording COMMAND test_recording)

add_executable(test_logic processing/test_logic.cpp)
target_link_libraries(test_logic PRIVATE processing)
add_test(NAME processing_logic COMMAND test_logic)

if(SRD_FOUND)
    add_executable(test_decode decode/test_decode.cpp)
    target_link_libraries(test_decode PRIVATE decode)
    add_test(NAME decode_protocols COMMAND test_decode)
endif()
