# cmake -S ios -B build/ios -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphonesimulator
cmake_minimum_required(VERSION 3.24)
project(open-remoteplay LANGUAGES C CXX OBJCXX Swift)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
get_filename_component(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/.. REALPATH)
add_subdirectory(${ROOT}/core core EXCLUDE_FROM_ALL)
foreach(name OPUS_BUILD_TESTING OPUS_BUILD_PROGRAMS OPUS_BUILD_SHARED_LIBRARY OPUS_DRED OPUS_OSCE)
  set(${name} OFF CACHE BOOL "" FORCE)
endforeach()
add_subdirectory(${ROOT}/third_party/opus opus EXCLUDE_FROM_ALL)

add_executable(OpenRemoteplay MACOSX_BUNDLE
  src/Account.swift src/App.swift src/Game.swift src/Bridge.mm src/Bridge.h src/Assets.xcassets)
set_source_files_properties(src/Assets.xcassets PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
target_compile_options(OpenRemoteplay PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc -Wall>)
target_link_libraries(OpenRemoteplay PRIVATE rpcore opus "-framework AVFoundation" "-framework CoreMedia"
  "-framework GameController" "-framework QuartzCore" "-framework Security" "-framework UIKit")
set_target_properties(OpenRemoteplay PROPERTIES
  MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/Info.plist
  XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER org.helloidea.openremoteplay
  XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon
  XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER ${CMAKE_CURRENT_SOURCE_DIR}/src/Bridge.h
  XCODE_ATTRIBUTE_SWIFT_VERSION 5.0
  XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2")
