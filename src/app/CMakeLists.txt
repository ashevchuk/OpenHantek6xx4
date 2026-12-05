qt_standard_project_setup()

qt_add_executable(openhantek6xx4
    main.cpp
)
target_link_libraries(openhantek6xx4 PRIVATE Qt6::Widgets)
