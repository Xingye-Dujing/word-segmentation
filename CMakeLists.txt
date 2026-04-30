CMAKE_MINIMUM_REQUIRED(VERSION 3.14)
PROJECT(ROSTCM6)

if(NOT DEFINED CMAKE_CXX_STANDARD)
    set(CMAKE_CXX_STANDARD 11)
endif()
include(FetchContent)

# Setup cppjeba
FetchContent_Declare(cppjieba
    SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../cppjieba
)
FetchContent_MakeAvailable(cppjieba)

# Add these lines to set up include directories
include_directories(${cppjieba_SOURCE_DIR}/include ${cppjieba_SOURCE_DIR}/deps/limonp/include)

# Setup OpenGL
cmake_policy(SET CMP0072 NEW) # Pefer GLVND over legacy GL libraries
find_package(OpenGL REQUIRED)

# Setup GLFW
# sudo apt-get install libglfw3-dev libgl1-mesa-dev

# Setup ImGui
FetchContent_Declare(imgui
    SOURCE_DIR /home/l/projects/imgui-1.92.7
)
FetchContent_MakeAvailable(imgui)
set(IMGUI_SOURCE
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
	${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
	${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
)
add_library(imgui STATIC ${IMGUI_SOURCE})

target_include_directories(imgui PUBLIC "${imgui_SOURCE_DIR};${imgui_SOURCE_DIR}/backends/")
target_link_libraries(imgui PUBLIC glfw OpenGL::GL)

include_directories(FileDialog/)

ADD_DEFINITIONS(-O3 -std=c++17 -Wall -g)
ADD_EXECUTABLE(main main.cpp FileDialog/ImGuiFileDialog.cpp)
target_link_libraries(main PRIVATE imgui)
enable_testing()
ADD_TEST(NAME ./main COMMAND ./main)
