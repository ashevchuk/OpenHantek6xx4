add_library(h6xx4 STATIC
    calibration.cpp
    dds.cpp
    device.cpp
    protocol.cpp
    transport.cpp
)
target_include_directories(h6xx4 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(h6xx4 PRIVATE PkgConfig::LIBUSB)
