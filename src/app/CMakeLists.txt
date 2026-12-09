qt_standard_project_setup()

qt_add_executable(openhantek6xx4
    acquisition.cpp
    calibrationwizard.cpp
    decodedocks.cpp
    decodeworker.cpp
    docks.cpp
    format.cpp
    generator.cpp
    generatordock.cpp
    main.cpp
    mainwindow.cpp
    recorderdock.cpp
    scopeview.cpp
    scopewidget.cpp
    settingsmodel.cpp
    theme.cpp
    udevrule.cpp
    widgets/colorbox.cpp
    widgets/decodeview.cpp
    widgets/levelslider.cpp
    widgets/overviewbar.cpp
)
qt_add_resources(openhantek6xx4 "icon"
    PREFIX "/"
    BASE ${CMAKE_SOURCE_DIR}/packaging
    FILES ${CMAKE_SOURCE_DIR}/packaging/openhantek6xx4.png
)
qt_add_resources(openhantek6xx4 "udev"
    PREFIX "/"
    BASE ${CMAKE_SOURCE_DIR}
    FILES ${CMAKE_SOURCE_DIR}/70-hantek6254.rules
)
target_link_libraries(openhantek6xx4 PRIVATE processing storage decode Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets Qt6::Svg)
