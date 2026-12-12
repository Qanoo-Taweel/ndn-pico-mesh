cmake_minimum_required(VERSION 3.10)
project(ndn_pico_mesh CXX)
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra -Wno-unused-parameter)

# The SAME forwarder sources that the Pico firmware compiles.
set(CORE_DIR ${CMAKE_SOURCE_DIR}/firmware/ndn_node/src/ndncore)
add_library(ndncore STATIC
  ${CORE_DIR}/sha256.cpp ${CORE_DIR}/tlv.cpp ${CORE_DIR}/packet.cpp
  ${CORE_DIR}/tables.cpp ${CORE_DIR}/forwarder.cpp ${CORE_DIR}/apps.cpp)
target_include_directories(ndncore PUBLIC ${CORE_DIR})

add_executable(ndn_sim host/sim_main.cpp)
target_link_libraries(ndn_sim ndncore)

add_executable(ndn_udp_node host/udp_node.cpp)
target_link_libraries(ndn_udp_node ndncore)

add_executable(test_core tests/test_core.cpp)
target_link_libraries(test_core ndncore)

enable_testing()
add_test(NAME core COMMAND test_core)
