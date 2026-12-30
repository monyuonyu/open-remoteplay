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

file(STRINGS ${ROOT}/VERSION RP_VERSION LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ROOT}/VERSION)

set(RESOURCES src/Assets.xcassets src/en.lproj src/ja.lproj src/zh-Hans.lproj src/zh-Hant.lproj src/ko.lproj src/de.lproj src/fr.lproj src/es.lproj src/pt-BR.lproj src/it.lproj
  ${ROOT}/tools/certs/comodo-rsa-dv.pem ${ROOT}/LICENSE)
if(EXISTS ${ROOT}/THIRD-PARTY.md)
  list(APPEND RESOURCES ${ROOT}/THIRD-PARTY.md)
endif()
set_source_files_properties(${RESOURCES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)

add_executable(OpenRemoteplay MACOSX_BUNDLE
  src/Account.swift src/App.swift src/Connection.swift src/Game.swift src/Home.swift src/Line.swift src/Look.swift
  src/Player.swift src/Psn.swift src/Saved.swift src/SetUp.swift src/Steps.swift src/Touch.swift src/Trial.swift
  src/Trust.swift src/Words.swift src/Bridge.mm src/Bridge.h ${RESOURCES})
set_target_properties(OpenRemoteplay PROPERTIES
  MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/Info.plist
  MACOSX_BUNDLE_SHORT_VERSION_STRING ${RP_VERSION}
  MACOSX_BUNDLE_BUNDLE_VERSION ${RP_VERSION}
  XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER org.helloidea.openremoteplay
  XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon
  XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2")

# Calls a console through a PSN of our own: tests/fake_psn.py runs it on the simulator.
add_executable(psn_test EXCLUDE_FROM_ALL tests/main.swift src/Account.swift src/Psn.swift src/Saved.swift
  src/Trial.swift src/Trust.swift src/Words.swift src/Bridge.mm src/Bridge.h)
set_target_properties(psn_test PROPERTIES MACOSX_BUNDLE OFF)

foreach(target OpenRemoteplay psn_test)
  target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc -Wall>)
  target_link_libraries(${target} PRIVATE rpcore opus "-framework AVFoundation" "-framework CoreMedia"
    "-framework GameController" "-framework Network" "-framework QuartzCore" "-framework Security" "-framework UIKit")
  set_target_properties(${target} PROPERTIES
    XCODE_ATTRIBUTE_SWIFT_OBJC_BRIDGING_HEADER ${CMAKE_CURRENT_SOURCE_DIR}/src/Bridge.h
    XCODE_ATTRIBUTE_SWIFT_VERSION 5.0)
endforeach()
