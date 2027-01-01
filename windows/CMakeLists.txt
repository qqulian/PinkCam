cmake_minimum_required(VERSION 3.20)
project(PinkCamWindows LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "PinkCam Windows-часть собирается только под Windows (MSVC)")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# --- DirectShow BaseClasses (strmbase) ---------------------------------
# Исходники тянутся автоматически из официального репозитория Microsoft
# при первой конфигурации — не внешний рантайм, а код, который компилируется
# в сам PinkCamFilter.dll, пользователю ничего ставить отдельно не нужно.
include(FetchContent)
FetchContent_Declare(
    ms_baseclasses
    # Архив конкретного коммита: ветка main меняется, а git-обновление рабочей
    # копии на CI падало с "local changes would be overwritten by merge".
    URL https://github.com/microsoft/Windows-classic-samples/archive/434f6002bdf9cf9829406c3ff2b33387982d6168.tar.gz
    SOURCE_SUBDIR Samples/Win7Samples/multimedia/directshow/baseclasses
)
FetchContent_GetProperties(ms_baseclasses)
if(NOT ms_baseclasses_POPULATED)
    FetchContent_Populate(ms_baseclasses)
endif()
set(BASECLASSES_DIR "${ms_baseclasses_SOURCE_DIR}/Samples/Win7Samples/multimedia/directshow/baseclasses")

file(GLOB BASECLASSES_SOURCES "${BASECLASSES_DIR}/*.cpp")
add_library(strmbase STATIC ${BASECLASSES_SOURCES})
target_include_directories(strmbase PUBLIC "${BASECLASSES_DIR}")
target_compile_definitions(strmbase PUBLIC UNICODE _UNICODE)
target_link_libraries(strmbase PUBLIC winmm) # timeSetEvent/timeGetTime

# --- Общее ядро (сеть / декодирование / композитинг), используется и exe,
#     и dll (dll — только для чтения SharedState, без сетевого кода) -------
add_library(pinkcam_core STATIC
    core/ControlState.cpp
    core/NetworkReceiver.cpp
    core/Decoder.cpp
    core/Compositor.cpp
)
target_include_directories(pinkcam_core PUBLIC core)
target_link_libraries(pinkcam_core PUBLIC ws2_32 mfplat mf mfuuid ole32)

# Исходники в UTF-8 без BOM: без /utf-8 MSVC читает кириллицу в системной
# кодировке. WIN32_LEAN_AND_MEAN не даёт windows.h подтянуть старый winsock.h,
# конфликтующий с winsock2.h; NOMINMAX убирает макросы min/max.
target_compile_options(pinkcam_core PRIVATE /utf-8)
target_compile_definitions(pinkcam_core PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)

# --- PinkCamFilter.dll (DirectShow source filter) --------------------------
add_library(PinkCamFilter SHARED
    filter/PinkCamFilter.cpp
    filter/dllmain.cpp
    filter/PinkCamFilter.def
)
target_link_libraries(PinkCamFilter PRIVATE strmbase strmiids pinkcam_core)
target_compile_options(PinkCamFilter PRIVATE /utf-8)
set_target_properties(PinkCamFilter PROPERTIES PREFIX "")

# --- PinkCam.exe (GUI + приём + композитинг) -------------------------------
add_executable(PinkCam WIN32
    gui/App.cpp
    gui/LocalAddress.cpp
    gui/app.manifest
)
target_link_libraries(PinkCam PRIVATE pinkcam_core comctl32 iphlpapi)
target_compile_options(PinkCam PRIVATE /utf-8)
target_compile_definitions(PinkCam PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
# Уровень прав задаёт gui/app.manifest, поэтому стандартный UAC-блок линкера отключён.
target_link_options(PinkCam PRIVATE /MANIFESTUAC:NO)

# --- Portable-установка: exe + dll рядом в одной папке, без инсталлятора ---
install(TARGETS PinkCam PinkCamFilter RUNTIME DESTINATION PinkCam LIBRARY DESTINATION PinkCam)
