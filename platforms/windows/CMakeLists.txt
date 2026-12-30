cmake_minimum_required(VERSION 3.20)
project(CangJieTSF VERSION 0.2.0 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Statically link CRT (/MT) so CangJieTSF.dll works in any process without VC++ Redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_library(CangJieTSF SHARED
    src/Globals.h
    src/Globals.cpp
    src/DllMain.cpp
    src/Register.h
    src/Register.cpp
    src/DaemonClient.h
    src/DaemonClient.cpp
    src/CandidateWindow.h
    src/CandidateWindow.cpp
    src/DisplayAttribute.h
    src/DisplayAttribute.cpp
    src/LangBar.h
    src/LangBar.cpp
    src/TextService.h
    src/TextService.cpp
    src/CangJieTSF.def
    resources/resource.h
    resources/CangJieTSF.rc
)

target_compile_definitions(CangJieTSF PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0A00
)

if(MSVC)
    target_compile_options(CangJieTSF PRIVATE
        /utf-8
        /W4
        /EHsc
        $<$<CONFIG:Release>:/O2>
    )
    target_link_options(CangJieTSF PRIVATE
        /DYNAMICBASE
        /NXCOMPAT
    )
endif()

target_link_libraries(CangJieTSF PRIVATE
    advapi32
    gdi32
    ole32
    oleaut32
    shell32
    shlwapi
    user32
    uuid
)

set_target_properties(CangJieTSF PROPERTIES
    OUTPUT_NAME "CangJieTSF"
    PREFIX ""
)
