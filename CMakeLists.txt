cmake_minimum_required(VERSION 3.16)

project(faceidentification VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

if (CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64")
    add_compile_options(-O3 -mcpu=cortex-a76 -Wall -Wextra)
elseif (WIN32)
    # Windows（MinGW GCC 13.1）：不做 ARM 优化
    add_compile_options(-O2 -Wall -Wextra)
else()
    add_compile_options(-O3 -Wall -Wextra)
endif()

if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()

find_package(Qt5 5.15 REQUIRED COMPONENTS Core Gui Widgets Sql)

if (WIN32)
    # Windows：使用开发机上的固定 OpenCV 路径（可用 -DOpenCV_DIR=... 覆盖）
    find_package(OpenCV REQUIRED
        COMPONENTS core imgproc imgcodecs videoio objdetect dnn
        PATHS D:/soft/opencv/install)
else()
    find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs videoio objdetect dnn)
endif()

if (OpenCV_VERSION VERSION_LESS 4.5.4)
    message(FATAL_ERROR "需要 OpenCV >= 4.5.4（FaceDetectorYN / FaceRecognizerSF），当前 ${OpenCV_VERSION}")
endif()

add_executable(${PROJECT_NAME})

file(GLOB_RECURSE project_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB_RECURSE project_headers CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")
file(GLOB_RECURSE project_forms CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.ui")
file(GLOB_RECURSE project_resources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/*.qrc")

if (WIN32)
    # Windows 没有 GStreamer / rpicam-vid，改用 DirectShow 采集
    list(FILTER project_sources EXCLUDE REGEX "src/camera/GstCameraSource.cpp")
    list(FILTER project_sources EXCLUDE REGEX "src/camera/RpicamPipeSource.cpp")
    list(FILTER project_headers EXCLUDE REGEX "src/camera/GstCameraSource.h")
    list(FILTER project_headers EXCLUDE REGEX "src/camera/RpicamPipeSource.h")
else()
    # Linux 不使用 DirectShow 采集
    list(FILTER project_sources EXCLUDE REGEX "src/camera/WindowsCameraSource.cpp")
    list(FILTER project_headers EXCLUDE REGEX "src/camera/WindowsCameraSource.h")
endif()

target_sources(${PROJECT_NAME} PRIVATE
    ${project_sources}
    ${project_headers}
    ${project_forms}
    ${project_resources})

target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${OpenCV_INCLUDE_DIRS})

target_link_libraries(${PROJECT_NAME} PRIVATE
    Qt5::Core
    Qt5::Gui
    Qt5::Widgets
    Qt5::Sql
    ${OpenCV_LIBS})

target_compile_definitions(${PROJECT_NAME} PRIVATE
    QT_DEPRECATED_WARNINGS
    APP_VERSION="${PROJECT_VERSION}")

# 构建后把配置目录复制到可执行文件旁边，保证 ./build/faceidentification 能直接运行
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/config
        $<TARGET_FILE_DIR:${PROJECT_NAME}>/config
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/models
        $<TARGET_FILE_DIR:${PROJECT_NAME}>/models
    COMMENT "复制 config / models 到输出目录")

install(TARGETS ${PROJECT_NAME} RUNTIME DESTINATION bin)
install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/config DESTINATION .)
install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/models DESTINATION .)