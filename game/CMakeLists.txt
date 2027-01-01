# reLynch: Kane & Lynch 2: Dog Days (Xbox 360), recompiled with ReXGlue.
# SDK boilerplate lives in generated/rexglue.cmake (written by `rexglue codegen`).

cmake_minimum_required(VERSION 3.25)
project(kl2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(generated/rexglue.cmake)

set(KL2_SOURCES
    src/main.cpp
    src/kl2_scripts.cpp
    src/kl2_gpu.cpp
)

if(WIN32)
    add_executable(kl2 WIN32 ${KL2_SOURCES})
else()
    add_executable(kl2 ${KL2_SOURCES})
endif()

rexglue_setup_target(kl2)
