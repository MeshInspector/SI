cmake_minimum_required(VERSION 3.16 FATAL_ERROR)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

project (SmileInspectorConsole CXX)

set(SOURCES
  SmileInspectorConsoleMain.cpp
  AlveolarStatsMode.cpp
  CaseConsoleOps.cpp
  ImportCasesMode.cpp
  MlExportMode.cpp
  RunScenarioMode.cpp
)
set(HEADERS AlveolarStatsMode.h CaseConsoleOps.h ConsoleArgs.h ImportCasesMode.h MlExportMode.h RunScenarioMode.h SmileInspectorConsoleVersion.h)

if(NOT MR_EMSCRIPTEN)
  add_executable(SmileInspectorConsole ${SOURCES} ${HEADERS})
  target_link_libraries(SmileInspectorConsole PRIVATE DataModelUtils DentalGeometry Geometry Settings Utils)
endif()
