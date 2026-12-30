cmake_minimum_required(VERSION 3.22)
project(RemotePlay VERSION 0.1.0 LANGUAGES C CXX)
set(CMAKE_MODULE_PATH ${CMAKE_BINARY_DIR} ${CMAKE_MODULE_PATH})
set(CMAKE_PREFIX_PATH ${CMAKE_BINARY_DIR} ${CMAKE_PREFIX_PATH})
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
get_filename_component(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/.. REALPATH)
add_compile_options(-ffile-prefix-map=${ROOT}/=)

add_subdirectory(${ROOT}/core ${CMAKE_BINARY_DIR}/core EXCLUDE_FROM_ALL)
foreach(name OPUS_BUILD_TESTING OPUS_BUILD_PROGRAMS OPUS_BUILD_SHARED_LIBRARY
        OPUS_INSTALL_PKG_CONFIG_MODULE OPUS_INSTALL_CMAKE_CONFIG_MODULE OPUS_DRED OPUS_OSCE)
  set(${name} OFF CACHE BOOL "" FORCE)
endforeach()
add_subdirectory(${ROOT}/third_party/opus ${CMAKE_BINARY_DIR}/opus EXCLUDE_FROM_ALL)

find_package(Apmf REQUIRED)
find_package(Kepler REQUIRED)
find_package(turbomoduleAPI CONFIG REQUIRED)
kepler_add_idl_import_library(VegaInterfaces PACKAGES
  com.amazon.kepler.audio
  com.amazon.kepler.buffer
  com.amazon.kepler.buffer_queue
  com.amazon.kepler.graphics
  com.amazon.kepler.media_descriptor
  com.amazon.kepler.media_transform
  com.amazon.kepler.runtime)

kepler_add_turbo_module_library(RemotePlay SHARED
  vega/audio_output.cpp vega/module.cpp vega/player.cpp vega/store.cpp vega/video_output.cpp)
target_link_libraries(RemotePlay PRIVATE VegaInterfaces rpcore opus)
install(TARGETS RemotePlay)
