CMAKE_MINIMUM_REQUIRED(VERSION 3.14)
PROJECT(word-segmentation)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON) # For clangd

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Choose the type of build." FORCE)
endif()

# Path setting
set(imgui_SOURCE_DIR /home/l/projects/imgui-1.92.7)
set(IMPLOT_SOURCE_DIR /home/l/projects/implot-v1.0)
set(cppjieba_SOURCE_DIR /home/l/projects/cppjieba)

# Setup cppjieba
include_directories(${cppjieba_SOURCE_DIR}/include ${cppjieba_SOURCE_DIR}/deps/limonp/include)

# Setup OpenGL
cmake_policy(SET CMP0072 NEW) # Pefer GLVND over legacy GL libraries
find_package(OpenGL REQUIRED)

# Setup GLFW
# sudo apt-get install libglfw3-dev libgl1-mesa-dev

# Setup ImGui
set(IMGUI_SOURCE
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
)
add_library(imgui STATIC ${IMGUI_SOURCE})
include_directories(${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC glfw OpenGL::GL)

# Setup ImPlot
set(IMPLOT_SOURCE
    ${IMPLOT_SOURCE_DIR}/implot.cpp
    ${IMPLOT_SOURCE_DIR}/implot_demo.cpp
    ${IMPLOT_SOURCE_DIR}/implot_items.cpp
)
add_library(implot STATIC ${IMPLOT_SOURCE})
include_directories(${IMPLOT_SOURCE_DIR})
target_link_libraries(implot PUBLIC imgui)

# Setup FileDialog
include_directories(FileDialog/)

set(CMAKE_CXX_FLAGS_RELEASE "-O3 -Os -s -ffunction-sections -fdata-sections -DNDEBUG" CACHE STRING "" FORCE)
set(CMAKE_EXE_LINKER_FLAGS_RELEASE "-s -Wl,--gc-sections" CACHE STRING "" FORCE)
set(CMAKE_CXX_FLAGS_DEBUG "-g -O0 -Wall" CACHE STRING "" FORCE)

ADD_EXECUTABLE(word_seg word_seg.cpp FileDialog/ImGuiFileDialog.cpp)
target_link_libraries(word_seg PRIVATE imgui)

ADD_EXECUTABLE(word_csv word_csv.cpp FileDialog/ImGuiFileDialog.cpp)
target_link_libraries(word_csv PRIVATE imgui)

ADD_EXECUTABLE(word_chart word_chart.cpp FileDialog/ImGuiFileDialog.cpp)
target_link_libraries(word_chart PRIVATE implot)

ADD_EXECUTABLE(whole whole.cpp FileDialog/ImGuiFileDialog.cpp)
target_link_libraries(whole PRIVATE implot)

enable_testing()
# ADD_TEST(NAME ./word_seg COMMAND ./word_seg)
# ADD_TEST(NAME ./word_csv COMMAND ./word_csv)
# ADD_TEST(NAME ./word_chart COMMAND ./word_chart)
ADD_TEST(NAME ./whole COMMAND ./whole)
