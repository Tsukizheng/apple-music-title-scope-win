cmake_minimum_required(VERSION 3.24)
project(TitleScopeWin VERSION 1.0.0 LANGUAGES C CXX)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "TitleScopeWin supports Windows x64 only")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(FetchContent)
FetchContent_Declare(
  minhook
  GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
  GIT_TAG v1.3.4
  GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(minhook)

# Locate WinUI 3 metadata directory (either passed via -DWINUI_METADATA_DIR or auto-detected from Apple Music package)
set(WINUI_METADATA_DIR "" CACHE PATH "Directory containing Microsoft.UI.Xaml.winmd and its closure")
if(NOT WINUI_METADATA_DIR)
  file(GLOB _am_dirs
    "$ENV{ProgramW6432}/WindowsApps/AppleInc.AppleMusicWin_1.*_x64__nzyj5cx40ttqa"
    "$ENV{ProgramFiles}/WindowsApps/AppleInc.AppleMusicWin_1.*_x64__nzyj5cx40ttqa")
  if(_am_dirs)
    list(SORT _am_dirs COMPARE NATURAL ORDER DESCENDING)
    list(GET _am_dirs 0 WINUI_METADATA_DIR)
    message(STATUS "Auto-detected Apple Music package for WinUI metadata: ${WINUI_METADATA_DIR}")
  endif()
endif()
if(NOT WINUI_METADATA_DIR)
  message(FATAL_ERROR "WinUI metadata directory not found. Run scripts/Get-WinUIMetadata.ps1 and pass -DWINUI_METADATA_DIR=<path>")
endif()

find_program(CPPWINRT_EXECUTABLE cppwinrt.exe)
if(NOT CPPWINRT_EXECUTABLE)
  file(GLOB _cppwinrt_candidates "C:/Program Files (x86)/Windows Kits/10/bin/*/x64/cppwinrt.exe")
  if(_cppwinrt_candidates)
    list(SORT _cppwinrt_candidates COMPARE NATURAL ORDER DESCENDING)
    list(GET _cppwinrt_candidates 0 CPPWINRT_EXECUTABLE)
  endif()
endif()
if(NOT CPPWINRT_EXECUTABLE)
  message(FATAL_ERROR "cppwinrt.exe not found in Windows SDK")
endif()
message(STATUS "Using cppwinrt: ${CPPWINRT_EXECUTABLE}")

set(WINRT_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
add_custom_command(
  OUTPUT "${WINRT_GENERATED_DIR}/winrt/Microsoft.UI.Xaml.h"
  COMMAND "${CPPWINRT_EXECUTABLE}"
          -input "${WINUI_METADATA_DIR}"
          -reference sdk
          -output "${WINRT_GENERATED_DIR}"
          -overwrite -base
  DEPENDS "${WINUI_METADATA_DIR}/Microsoft.UI.Xaml.winmd"
  VERBATIM
)
add_custom_target(generate_winui_projection
  DEPENDS "${WINRT_GENERATED_DIR}/winrt/Microsoft.UI.Xaml.h"
)

# Main plugin DLL injected into AppleMusic.exe
add_library(title_scope SHARED
  src/DllMain.cpp
  src/TitleScopeEngine.cpp
  src/SettingsUiAdapter.cpp
)
add_dependencies(title_scope generate_winui_projection)
target_include_directories(title_scope PRIVATE
  src
  "${WINRT_GENERATED_DIR}"
)
target_compile_definitions(title_scope PRIVATE
  UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
)
if(MSVC)
  target_compile_options(title_scope PRIVATE /utf-8 /bigobj /EHsc /await:strict)
endif()
target_link_libraries(title_scope PRIVATE
  minhook
  winhttp
  ole32
  oleaut32
  runtimeobject
  user32
  advapi32
)
set_target_properties(title_scope PROPERTIES OUTPUT_NAME "title-scope")

# Lightweight companion injector (no console window)
add_executable(title_scope_loader WIN32
  src/Loader.cpp
)
target_compile_definitions(title_scope_loader PRIVATE
  UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
)
if(MSVC)
  target_compile_options(title_scope_loader PRIVATE /utf-8 /EHsc)
endif()
target_link_libraries(title_scope_loader PRIVATE
  kernel32
  user32
  advapi32
)
set_target_properties(title_scope_loader PROPERTIES OUTPUT_NAME "title-scope-loader")
