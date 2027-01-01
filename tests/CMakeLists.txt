# Tests on the PC for the parts of open_agb_firm that don't need a console:
# cmake -S tests -B tests/build && cmake --build tests/build -j && ctest --test-dir tests/build --output-on-failure
cmake_minimum_required(VERSION 3.20)
project(open_agb_firm_tests LANGUAGES C)
enable_testing()

get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(LIBN3DS "${ROOT}/libraries/libn3ds")

# FatFs makes the disks for the tests of our reader.
add_library(fatfs STATIC "${LIBN3DS}/libraries/fatfs/source/ff.c" "${LIBN3DS}/libraries/fatfs/source/ffunicode.c"
	"${LIBN3DS}/source/arm9/fatfs/ffsystem.c")

foreach(name fat firmware networks)
	add_executable(${name}_test ${name}_test.c)
	target_link_libraries(${name}_test PRIVATE fatfs)
	add_test(NAME ${name} COMMAND ${name}_test)
	set_property(TEST ${name} PROPERTY TIMEOUT 60)
endforeach()

foreach(name fatfs fat_test firmware_test networks_test)
	set_target_properties(${name} PROPERTIES C_STANDARD 23)
	# tests/include has simple versions of some headers for the hardware.
	target_include_directories(${name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${ROOT}/include" "${ROOT}/source"
		"${LIBN3DS}/include" "${LIBN3DS}/libraries" "${LIBN3DS}/libraries/fatfs/source")
	target_compile_definitions(${name} PRIVATE __ARM9__)
	target_compile_options(${name} PRIVATE -g -O1 -UNDEBUG -Wno-deprecated-declarations -fsanitize=address,undefined -fno-sanitize-recover=all)
	target_link_options(${name} PRIVATE -fsanitize=address,undefined)
endforeach()
