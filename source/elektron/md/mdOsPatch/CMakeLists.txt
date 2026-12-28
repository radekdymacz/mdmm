cmake_minimum_required(VERSION 3.15)

project(mdOsPatch CXX)

# Custom OSes that are published as a patch for the user's own official OS (osPatch.h) and the OS's packed sections
# (osPack.h). Pure, without JUCE and without firmware.
add_library(mdOsPatch STATIC osPack.cpp osPack.h osPatch.cpp osPatch.h)
target_link_libraries(mdOsPatch PUBLIC elektronJson mdmmUpdate)
target_include_directories(mdOsPatch PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_compile_features(mdOsPatch PUBLIC cxx_std_17)
set_target_properties(mdOsPatch PROPERTIES POSITION_INDEPENDENT_CODE ON FOLDER "Elektron")

if(BUILD_TESTING)
	add_executable(osPatchTest osPatchTest.cpp)
	target_link_libraries(osPatchTest PRIVATE mdOsPatch)
	add_test(NAME osPatchTest COMMAND osPatchTest)
	set_tests_properties(osPatchTest PROPERTIES LABELS "UnitTest")
	set_property(TARGET osPatchTest PROPERTY FOLDER "Elektron/test")
endif()
