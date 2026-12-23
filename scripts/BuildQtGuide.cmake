cmake_minimum_required(VERSION 3.16)

if (FCEUX_PYTHON3_EXECUTABLE)
	set(Python3_EXECUTABLE "${FCEUX_PYTHON3_EXECUTABLE}")
endif()

set(Python3_FIND_STRATEGY LOCATION)
if (WIN32)
	set(Python3_FIND_REGISTRY LAST)
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)

execute_process(
	COMMAND "${Python3_EXECUTABLE}" "${FCEUX_QT_GUIDE_SOURCE_DIR}/scripts/build_qt_guide.py"
		--out "${FCEUX_QT_GUIDE_OUTPUT_DIR}" --stamp-version
	RESULT_VARIABLE _fceux_guide_result
)
if (NOT _fceux_guide_result STREQUAL "0")
	message(FATAL_ERROR "Qt guide generation failed: ${_fceux_guide_result}")
endif()
