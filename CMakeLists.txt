cmake_minimum_required(VERSION 3.21)
project(OpenHantek6xx4 VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_compile_options(-Wall -Wextra)
option(OH6XX4_WERROR "Treat compiler warnings as errors" ON)
if(OH6XX4_WERROR)
    add_compile_options(-Werror)
endif()

find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets OpenGL OpenGLWidgets Svg)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBUSB REQUIRED IMPORTED_TARGET libusb-1.0)
pkg_check_modules(FFTW REQUIRED IMPORTED_TARGET fftw3)

enable_testing()

add_subdirectory(lib/h6xx4)
add_subdirectory(src/processing)
add_subdirectory(src/storage)
add_subdirectory(src/app)
add_subdirectory(tools/h6xx4-cli)
add_subdirectory(tests)
