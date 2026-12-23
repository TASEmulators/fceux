# CTest registration for the Qt GUI test server suite.
# Included from src/CMakeLists.txt when FCEU_TEST_SERVER and BUILD_TESTING are enabled.

set(FCEUX_TEST_ROM_DIR "" CACHE PATH "Directory containing external FCEUX test ROMs")
option(FCEUX_PRESENTATION_TEST "Register the visible desktop presentation matrix (uses the user's most recent ROM)" OFF)

find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(_fceux_gui_test_dir ${CMAKE_SOURCE_DIR}/tests/gui)

set(_fceux_gui_test_environment "QT_QPA_PLATFORM=offscreen")
if (FCEUX_TEST_ROM_DIR)
	list(APPEND _fceux_gui_test_environment "FCEUX_TEST_ROM_DIR=${FCEUX_TEST_ROM_DIR}")
endif()

add_test(
	NAME presentation_analyzer
	COMMAND ${Python3_EXECUTABLE} -m unittest discover
		-s ${_fceux_gui_test_dir} -p test_presentation.py
)

if (FCEUX_PRESENTATION_TEST)
	if (NOT FCEU_PROFILER_ENABLE)
		message(FATAL_ERROR "FCEUX_PRESENTATION_TEST requires FCEU_PROFILER_ENABLE")
	endif()
	add_test(
		NAME gui_frame_presentation
		COMMAND ${Python3_EXECUTABLE}
			${_fceux_gui_test_dir}/run_presentation.py
			--fceux $<TARGET_FILE:${APP_NAME}>
			--build-config $<CONFIG>
	)
	set_tests_properties(gui_frame_presentation PROPERTIES
		TIMEOUT 3600 RUN_SERIAL TRUE LABELS "desktop;presentation"
	)
endif()

add_test(
	NAME gui_blargg_instr_test_v5
	COMMAND ${Python3_EXECUTABLE}
		${_fceux_gui_test_dir}/run_scenario.py
		--fceux $<TARGET_FILE:${APP_NAME}>
		--scenario ${_fceux_gui_test_dir}/scenarios/instr_test_v5.json
)
set_tests_properties(gui_blargg_instr_test_v5 PROPERTIES
	SKIP_RETURN_CODE 77
	TIMEOUT 300
	ENVIRONMENT "${_fceux_gui_test_environment}"
)

add_test(
	NAME gui_blargg_rom_suite
	COMMAND ${Python3_EXECUTABLE}
		${_fceux_gui_test_dir}/run_rom_suite.py
		--fceux $<TARGET_FILE:${APP_NAME}>
		--manifest ${_fceux_gui_test_dir}/rom_suite.json
)
set_tests_properties(gui_blargg_rom_suite PROPERTIES
	SKIP_RETURN_CODE 77
	TIMEOUT 1800
	ENVIRONMENT "${_fceux_gui_test_environment}"
)

add_test(
	NAME gui_lua_ui
	COMMAND ${Python3_EXECUTABLE}
		${_fceux_gui_test_dir}/test_lua_ui.py
		--fceux $<TARGET_FILE:${APP_NAME}>
)
set_tests_properties(gui_lua_ui PROPERTIES
	SKIP_RETURN_CODE 77
	TIMEOUT 300
	ENVIRONMENT "${_fceux_gui_test_environment}"
)
