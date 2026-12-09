add_library(processing STATIC
    analysis.cpp
    autoset.cpp
    averager.cpp
    cursors.cpp
    generator.cpp
    logic.cpp
    mathchannel.cpp
    scopesettings.cpp
    traces.cpp
)
target_include_directories(processing PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(processing PUBLIC h6xx4 PRIVATE PkgConfig::FFTW)
