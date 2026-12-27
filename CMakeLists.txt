cmake_minimum_required(VERSION 3.16)
project(ADAS_Miles
    VERSION     2.0.0
    DESCRIPTION "Autonomous driving simulator — AUTOSAR-inspired SWC architecture"
    LANGUAGES   CXX
)

option(ADAS_BUILD_APP    "Build the OpenGL application (needs OpenGL, GLEW, GLFW, GLM)" ON)
option(ADAS_BUILD_LEGACY "Build the original monolithic version (needs ADAS_BUILD_APP)"  ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ─── Core: ports, bus, lifecycle, E2E (header-only) ─────────────────────────
add_library(adas_core INTERFACE)
target_include_directories(adas_core INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(adas_core INTERFACE -Wall -Wextra -Wpedantic -Wno-unused-parameter)

# ─── Simulation: everything that decides what happens. No OpenGL. ───────────
add_library(adas_env STATIC
    src/world/RoadModel.cpp
    src/swc/ScenarioSWC.cpp
    src/swc/EnvironmentModelSWC.cpp
)
target_link_libraries(adas_env PUBLIC adas_core)

add_library(adas_driving STATIC
    src/swc/PlannerSWC.cpp
    src/swc/EgoVehicleSWC.cpp
    src/swc/HudSWC.cpp
)
target_link_libraries(adas_driving PUBLIC adas_core)

add_library(adas_sim STATIC src/app/Simulation.cpp)
target_link_libraries(adas_sim PUBLIC adas_env adas_driving)

# ─── Application: window, rendering, main loop ──────────────────────────────
if(ADAS_BUILD_APP)
    set(OpenGL_GL_PREFERENCE GLVND)
    find_package(OpenGL REQUIRED)
    find_package(GLEW   REQUIRED)
    find_package(glfw3  REQUIRED)
    find_package(glm    QUIET)      # header-only; system include path is fine too

    add_library(adas_gl INTERFACE)
    target_link_libraries(adas_gl INTERFACE OpenGL::GL GLEW::GLEW glfw)
    if(TARGET glm::glm)
        target_link_libraries(adas_gl INTERFACE glm::glm)
    endif()

    add_library(adas_viz STATIC
        src/render/stb_impl.cpp
        src/render/GlUtil.cpp
        src/render/WorldRenderer.cpp
        src/render/HudRenderer.cpp
        src/swc/RenderingSWC.cpp
    )
    target_link_libraries(adas_viz PUBLIC adas_core adas_gl)
    target_compile_definitions(adas_viz PRIVATE
        ADAS_SOURCE_ASSETS="${CMAKE_CURRENT_SOURCE_DIR}/assets")

    add_executable(adas_miles src/main_swc.cpp src/app/Application.cpp)
    target_link_libraries(adas_miles PRIVATE adas_sim adas_viz)

    if(ADAS_BUILD_LEGACY)
        add_executable(adas_miles_legacy src/main.cpp)
        target_include_directories(adas_miles_legacy PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
        target_link_libraries(adas_miles_legacy PRIVATE adas_gl)
    endif()
endif()

# ─── Tests ──────────────────────────────────────────────────────────────────
enable_testing()

function(adas_test name)
    add_executable(${name} tests/${name}.cpp)
    target_link_libraries(${name} PRIVATE ${ARGN})
    add_test(NAME ${name} COMMAND ${name})
endfunction()

adas_test(test_signal_bus  adas_core)
adas_test(test_e2e         adas_core)
adas_test(test_road        adas_env)
adas_test(test_environment adas_env)
adas_test(test_planner     adas_driving)
adas_test(test_closed_loop adas_sim)
