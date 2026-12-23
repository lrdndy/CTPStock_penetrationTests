cmake_minimum_required(VERSION 3.24)
project(CTPStockConnectivity VERSION 0.5.0 LANGUAGES CXX)

if(NOT WIN32)
  message(FATAL_ERROR "This project builds on Windows x64 MSVC only.")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "64-bit build required.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
# SDK 头文件为 UTF-8(含中文注释),所有翻译单元都必须 /utf-8 读取。
add_compile_options(/utf-8)

foreach(dll soptthosttraderapi_se soptthostmduserapi_se)
  if(NOT EXISTS "${CMAKE_SOURCE_DIR}/sdk/win64/${dll}.dll")
    message(FATAL_ERROR "Missing sdk/win64/${dll}.dll; copy from the vendor SDK package.")
  endif()
endforeach()

add_library(sopt_trader_sdk SHARED IMPORTED)
set_target_properties(sopt_trader_sdk PROPERTIES
  IMPORTED_LOCATION "${CMAKE_SOURCE_DIR}/sdk/win64/soptthosttraderapi_se.dll"
  IMPORTED_IMPLIB "${CMAKE_SOURCE_DIR}/sdk/win64/soptthosttraderapi_se.lib")

add_library(sopt_md_sdk SHARED IMPORTED)
set_target_properties(sopt_md_sdk PROPERTIES
  IMPORTED_LOCATION "${CMAKE_SOURCE_DIR}/sdk/win64/soptthostmduserapi_se.dll"
  IMPORTED_IMPLIB "${CMAKE_SOURCE_DIR}/sdk/win64/soptthostmduserapi_se.lib")

# ---- 分层静态库 ----
add_library(ctp_safety STATIC
  src/core/Config.cpp
  src/core/Field.cpp
  src/core/Logger.cpp
  src/core/OrderLifecycle.cpp
  src/core/Password.cpp
  src/core/Risk.cpp
  src/core/RiskDialog.cpp
  src/core/Safety.cpp
  src/core/Sdk.cpp
  src/core/Secrets.cpp
  src/core/Stage.cpp
  src/core/Text.cpp)
target_include_directories(ctp_safety PUBLIC include sdk/include)
target_link_libraries(ctp_safety PUBLIC sopt_trader_sdk sopt_md_sdk advapi32 user32)
target_compile_definitions(ctp_safety PUBLIC WIN32 ISLIB NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(ctp_safety PRIVATE /W4 /utf-8 /permissive-)

add_library(ctp_session STATIC src/core/CtpSession.cpp)
target_include_directories(ctp_session PUBLIC include sdk/include)
target_link_libraries(ctp_session PUBLIC ctp_safety)
target_compile_definitions(ctp_session PUBLIC WIN32 ISLIB NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(ctp_session PRIVATE /W4 /utf-8 /permissive-)

add_library(ctp_runner STATIC
  src/core/TestRunner.cpp
  src/runner/TradingRun.cpp
  src/runner/LongVol.cpp)
target_include_directories(ctp_runner PUBLIC include sdk/include)
target_link_libraries(ctp_runner PUBLIC ctp_session)
target_compile_options(ctp_runner PRIVATE /W4 /utf-8 /permissive-)

# ---- 两个统一入口可执行文件(同一份 apps/main.cpp) ----
foreach(name ctp_stock_connect ctp_long_vol)
  add_executable(${name} apps/main.cpp)
  target_link_libraries(${name} PRIVATE ctp_runner)
  foreach(config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set_target_properties(${name} PROPERTIES
      RUNTIME_OUTPUT_DIRECTORY_${config} "${CMAKE_BINARY_DIR}/bin")
  endforeach()
  add_custom_command(TARGET ${name} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CMAKE_SOURCE_DIR}/sdk/win64/soptthosttraderapi_se.dll" "$<TARGET_FILE_DIR:${name}>")
  add_custom_command(TARGET ${name} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CMAKE_SOURCE_DIR}/sdk/win64/soptthostmduserapi_se.dll" "$<TARGET_FILE_DIR:${name}>")
endforeach()

# ---- CTest 离线测试(不连接柜台、不使用真实凭据) ----
enable_testing()
add_executable(config_tests tests/ConfigTests.cpp)
target_link_libraries(config_tests PRIVATE ctp_safety)
foreach(config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
  set_target_properties(config_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY_${config} "${CMAKE_BINARY_DIR}/bin")
endforeach()

add_executable(risk_tests tests/RiskTests.cpp)
target_link_libraries(risk_tests PRIVATE ctp_safety)
foreach(config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
  set_target_properties(risk_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY_${config} "${CMAKE_BINARY_DIR}/bin")
endforeach()

add_executable(longvol_tests tests/LongVolTests.cpp)
target_link_libraries(longvol_tests PRIVATE ctp_runner)
foreach(config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
  set_target_properties(longvol_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY_${config} "${CMAKE_BINARY_DIR}/bin")
endforeach()

add_test(NAME config_tests COMMAND config_tests)
add_test(NAME risk_tests COMMAND risk_tests)
add_test(NAME longvol_tests COMMAND longvol_tests)
add_test(NAME runner_offline COMMAND ctp_stock_connect --test offline --output "${CMAKE_BINARY_DIR}/test_output")
