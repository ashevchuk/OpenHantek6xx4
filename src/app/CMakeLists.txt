qt_standard_project_setup()

qt_add_executable(openhantek6xx4
    acquisition.cpp
    main.cpp
    mainwindow.cpp
    scopeview.cpp
    settingsstore.cpp
)
target_link_libraries(openhantek6xx4 PRIVATE processing Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets)
