cmake_minimum_required(VERSION 3.20)
project(slowport CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # one file, without the Visual C++ runtime
add_compile_options(/W4 /WX /utf-8 /permissive- /guard:cf)
add_compile_definitions(UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000006)

add_executable(slowport WIN32 src/main.cpp src/scan.cpp src/usb.cpp src/slowport.rc)
target_link_libraries(slowport PRIVATE d2d1 dwrite windowscodecs setupapi cfgmgr32 ole32 shell32 dwmapi)
target_link_options(slowport PRIVATE /MANIFEST:NO /guard:cf) # it is in slowport.rc

add_executable(tests tests/tests.cpp src/usb.cpp)
enable_testing()
add_test(NAME tests COMMAND tests)
