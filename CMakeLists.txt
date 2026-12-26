cmake_minimum_required(VERSION 3.16)

project(ZW1619T VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_AUTOMOC ON)

# 源码为 UTF-8（含中文字符串），MSVC 需显式指定 /utf-8，避免中文乱码
if(MSVC)
    add_compile_options(/utf-8)
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets SerialPort)

# ---------------- 主程序 ----------------
qt_add_executable(ZW1619T
    src/main.cpp
    src/mainwindow.h
    src/mainwindow.cpp
    src/serialpoller.h
    src/serialpoller.cpp
    src/modbusrtu.h
    src/modbusrtu.cpp
    src/alarmmonitor.h
    src/alarmmonitor.cpp
)

target_link_libraries(ZW1619T PRIVATE
    Qt6::Widgets
    Qt6::SerialPort
)

# Windows 下默认按 GUI 程序编译（不弹出控制台窗口）。
# 调试期间如需查看 qDebug 输出，可把下面一行改为 FALSE。
set_target_properties(ZW1619T PROPERTIES WIN32_EXECUTABLE TRUE)

# ---------------- 纯 C++ 逻辑自测（不依赖 Qt，可单独编译） ----------------
enable_testing()

add_executable(logic_test
    tests/logic_test.cpp
    src/modbusrtu.cpp
    src/alarmmonitor.cpp
)
target_include_directories(logic_test PRIVATE src)
add_test(NAME logic_test COMMAND logic_test)

# 串口轮询集成自测（用 pty 模拟仪表，仅类 Unix 平台构建）
if(UNIX)
    add_executable(poller_test
        tests/poller_test.cpp
        src/serialpoller.h
        src/serialpoller.cpp
        src/modbusrtu.cpp
        src/alarmmonitor.cpp
    )
    target_include_directories(poller_test PRIVATE src)
    target_link_libraries(poller_test PRIVATE Qt6::Core Qt6::SerialPort)
    add_test(NAME poller_test COMMAND poller_test)
endif()
