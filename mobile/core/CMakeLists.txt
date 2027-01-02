cmake_minimum_required(VERSION 3.16)
project(MilesCore VERSION 1.0.0 LANGUAGES CXX)

# Driving assistant core. The same sources run on the phone and, for tests with
# recorded drives, on the desktop.
#
#   cmake -S mobile/core -B build -DMILES_LITERT_DIR=<folder with lib/libLiteRt.so>

option(MILES_TESTS "Build tests and desktop tools" ON)
option(MILES_VIEW  "Build the 3D view (OpenGL ES 3.0)" ON)
option(MILES_JNI   "Build libmiles.so for tests of the app on the desktop" OFF)
set(MILES_LITERT_DIR "" CACHE PATH "LiteRT 2.5.0 for the desktop: lib/libLiteRt.so")

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(REPO ${CMAKE_CURRENT_SOURCE_DIR}/../..)
find_package(Threads REQUIRED)

# LiteRT runs the networks. Headers of version 2.5.0 are in third_party.
add_library(litert INTERFACE)
target_include_directories(litert SYSTEM INTERFACE third_party/litert)
if(ANDROID AND MILES_LITERT_PACKAGE)             # unpacked .aar, set by Gradle
    target_link_libraries(litert INTERFACE ${MILES_LITERT_PACKAGE}/jni/${ANDROID_ABI}/libLiteRt.so)
elseif(MILES_LITERT_DIR)
    target_link_libraries(litert INTERFACE ${MILES_LITERT_DIR}/lib/libLiteRt.so)
else()
    message(FATAL_ERROR "Set MILES_LITERT_DIR, see mobile/README.md")
endif()

# Every part collects its own sources, so parts can grow independently.
function(miles_part name)
    file(GLOB sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/${name}/*.cpp)
    add_library(miles_${name} STATIC ${sources})
    target_include_directories(miles_${name} PUBLIC include PRIVATE src)
    target_compile_options(miles_${name} PRIVATE -Wall -Wextra -Wno-unused-parameter)
    target_link_libraries(miles_${name} PUBLIC ${ARGN} Threads::Threads)
endfunction()

miles_part(base    litert)                    # log, packet, picture conversion, networks
miles_part(vision  miles_base)                # detector, tracker
miles_part(road    miles_base)                # motion, lanes, calibration, sight
miles_part(signs   miles_base)                # speed limit signs
miles_part(world   miles_base)                # map of the surroundings
miles_part(slam    miles_base)                # own movement in three dimensions
miles_part(offroad miles_slam)                # tilt, way back, ground without roads
miles_part(drive   miles_base miles_vision miles_road miles_signs miles_world miles_offroad)   # engine, warnings, trips

# Demo drive: traffic of the simulator in this repository.
add_library(miles_sim STATIC
    ${REPO}/src/world/RoadModel.cpp
    ${REPO}/src/swc/ScenarioSWC.cpp
    ${REPO}/src/swc/EnvironmentModelSWC.cpp
    ${REPO}/src/swc/PlannerSWC.cpp
    ${REPO}/src/swc/EgoVehicleSWC.cpp
    ${REPO}/src/swc/HudSWC.cpp
    ${REPO}/src/app/Simulation.cpp)
target_include_directories(miles_sim PUBLIC ${REPO}/include)
miles_part(demo    miles_base miles_sim)

if(MILES_VIEW)
    miles_part(view miles_base)
    find_library(GLES_LIB NAMES GLESv3 GLESv2 REQUIRED)
    target_link_libraries(miles_view PUBLIC ${GLES_LIB})
endif()

if(ANDROID OR MILES_JNI)
    file(GLOB jni CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/jni/*.cpp)
    add_library(miles SHARED ${jni})
    target_compile_options(miles PRIVATE -Wall -Wextra)
    target_link_libraries(miles PRIVATE miles_drive miles_demo miles_view)
    if(ANDROID)
        target_link_libraries(miles PRIVATE android log)
    else()
        find_package(JNI REQUIRED COMPONENTS JVM)
        target_include_directories(miles SYSTEM PRIVATE ${JNI_INCLUDE_DIRS})
    endif()
elseif(MILES_TESTS)
    enable_testing()
    # tests/<part>/test_*.cpp -> one program each, linked with that part.
    foreach(part base vision road signs world slam offroad drive demo view)
        if(TARGET miles_${part})
            file(GLOB tests CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/${part}/test_*.cpp)
            foreach(t ${tests})
                get_filename_component(n ${t} NAME_WE)
                add_executable(${n} ${t})
                target_include_directories(${n} PRIVATE tests src)
                target_link_libraries(${n} PRIVATE miles_${part})
                if(part STREQUAL view)
                    target_link_libraries(${n} PRIVATE EGL)
                endif()
                add_test(NAME ${n} COMMAND ${n})
            endforeach()
            # tools/<part>/<tool>.cpp -> desktop programs
            file(GLOB tools CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/${part}/*.cpp)
            foreach(t ${tools})
                get_filename_component(n ${t} NAME_WE)
                add_executable(${n} ${t})
                target_link_libraries(${n} PRIVATE miles_${part})
                if(part STREQUAL view)
                    target_link_libraries(${n} PRIVATE miles_drive miles_demo EGL)
                endif()
            endforeach()
        endif()
    endforeach()
endif()
