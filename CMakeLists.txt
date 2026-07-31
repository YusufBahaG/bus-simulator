cmake_minimum_required(VERSION 3.14)
project(BusAnalyzerProject VERSION 1.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED True)

# SFML gereksiz modüllerini kapat ve statik derlemeye zorla
set(SFML_BUILD_AUDIO FALSE CACHE BOOL "" FORCE)
set(SFML_BUILD_NETWORK FALSE CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build static libraries" FORCE)

include(FetchContent)

FetchContent_Declare(
    json 
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(json)

FetchContent_Declare(
    sfml
    GIT_REPOSITORY https://github.com/SFML/SFML.git
    GIT_TAG 2.6.x
)
FetchContent_MakeAvailable(sfml)

include_directories(include)
include_directories(src)

set(PHYSICAL_LAYER src/UdpBus.cpp)

# --- MIL-STD-1553 Nodeları ---
add_executable(bc_app src/bc_main.cpp ${PHYSICAL_LAYER})
target_link_libraries(bc_app PRIVATE nlohmann_json::nlohmann_json)

add_executable(rt_app src/rt_main.cpp ${PHYSICAL_LAYER})
target_link_libraries(rt_app PRIVATE nlohmann_json::nlohmann_json)

# --- ARINC 429 Nodeları ---
add_executable(a429_tx_app src/a429_tx_app.cpp ${PHYSICAL_LAYER})
target_link_libraries(a429_tx_app PRIVATE nlohmann_json::nlohmann_json)

# --- Monitor Uygulaması ---
add_executable(monitor_app src/monitor_main.cpp ${PHYSICAL_LAYER})
target_link_libraries(monitor_app PRIVATE nlohmann_json::nlohmann_json sfml-graphics sfml-window sfml-system)


target_compile_definitions(monitor_app PRIVATE SFML_STATIC)

if(WIN32)
    target_link_libraries(bc_app PRIVATE ws2_32)
    target_link_libraries(rt_app PRIVATE ws2_32)
    target_link_libraries(a429_tx_app PRIVATE ws2_32)
    target_link_libraries(monitor_app PRIVATE ws2_32)
    target_link_libraries(monitor_app PRIVATE opengl32 winmm gdi32)
endif()