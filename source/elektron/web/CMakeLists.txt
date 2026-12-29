# The editors in a browser, on our own engine (doc/modern-ux/WEB.md). A project of its own, not part of the plug-ins' build:
#   node scripts/mdmm-web.mjs
cmake_minimum_required(VERSION 3.22)
project(mdmmWeb CXX)
if(NOT EMSCRIPTEN)
	message(FATAL_ERROR "Configure this with emcmake (scripts/mdmm-web.mjs does)")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG")
set(BUILD_TESTING OFF)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/../.. ${CMAKE_CURRENT_SOURCE_DIR}/../md)

# all the virtual machines use of mdLib: the machines' CC map (no emulator here)
add_library(mdAutomation STATIC ../md/mdLib/mdautomation.cpp)
add_library(mdLib INTERFACE)
target_link_libraries(mdLib INTERFACE mdAutomation)

foreach(dir deskCore deskWire deskHost elektronData mdDataLink mdDesk mmDesk)
	add_subdirectory(../md/${dir} ${dir})
endforeach()
add_subdirectory(../native native)

add_library(mdmmWebParts STATIC webMachine.cpp webMachine.h webDesk.cpp webDesk.h webWire.h)
target_link_libraries(mdmmWebParts PUBLIC mdNative fnaEngine mdDesk mmDesk deskHost elektronData deskWire mdLib)

# one module, two instances: the audio worklet's (the machine) and the page's (the desk)
add_executable(mdmm webApi.cpp)
target_link_libraries(mdmm PRIVATE mdmmWebParts)
target_link_options(mdmm PRIVATE -O3 -sMODULARIZE=1 -sEXPORT_NAME=createMdmm -sENVIRONMENT=web,worker,node -sFILESYSTEM=0
	-sINITIAL_MEMORY=134217728 -sSTACK_SIZE=4194304 -sALLOW_MEMORY_GROWTH=1 -sMAXIMUM_MEMORY=1073741824
	-sINCOMING_MODULE_JS_API=['wasmBinary','instantiateWasm','locateFile','print','printErr']
	-sEXPORTED_RUNTIME_METHODS=['HEAPU8','HEAPF32'] -sEXPORTED_FUNCTIONS=['_malloc','_free'])
