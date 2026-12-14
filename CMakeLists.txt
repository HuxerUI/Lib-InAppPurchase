cmake_minimum_required(VERSION 3.20)

# CMake initializes Apple deployment defaults during the first project() call.
# Explicit settings and toolchains retain ownership of their target platform.
if (CMAKE_HOST_APPLE AND (NOT CMAKE_SYSTEM_NAME OR CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        AND NOT CMAKE_TOOLCHAIN_FILE AND "$ENV{CMAKE_TOOLCHAIN_FILE}" STREQUAL ""
        AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET AND "$ENV{MACOSX_DEPLOYMENT_TARGET}" STREQUAL "")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS deployment target")
endif ()

project(in_app_purchase VERSION 0.1.0 LANGUAGES NONE)

include("${CMAKE_CURRENT_SOURCE_DIR}/HuxerUIProject.cmake")
if (HUXERUI_PROJECT_PLAN_ONLY)
    return()
endif ()

file(GLOB_RECURSE LIBRARY_SOURCE_FILES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cc"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cxx"
)
if (ANDROID)
    file(GLOB_RECURSE LIBRARY_ANDROID_SOURCE_FILES CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/android/src/main/cpp/*.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/android/src/main/cpp/*.cc"
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/android/src/main/cpp/*.cxx"
    )
    list(APPEND LIBRARY_SOURCE_FILES ${LIBRARY_ANDROID_SOURCE_FILES})
endif ()
if (WIN32)
    file(GLOB_RECURSE LIBRARY_WINDOWS_SOURCE_FILES CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/windows/src/*.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/windows/src/*.cc"
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/windows/src/*.cxx"
    )
    list(APPEND LIBRARY_SOURCE_FILES ${LIBRARY_WINDOWS_SOURCE_FILES})
endif ()
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    file(GLOB_RECURSE LIBRARY_LINUX_SOURCE_FILES CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/linux/src/*.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/linux/src/*.cc"
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/linux/src/*.cxx"
    )
    list(APPEND LIBRARY_SOURCE_FILES ${LIBRARY_LINUX_SOURCE_FILES})
endif ()
if (IOS)
    file(GLOB_RECURSE LIBRARY_IOS_SOURCE_FILES CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/ios/src/*.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/ios/src/*.cc"
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/ios/src/*.cxx"
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/ios/src/*.mm"
    )
    list(APPEND LIBRARY_SOURCE_FILES ${LIBRARY_IOS_SOURCE_FILES})
elseif (APPLE)
    file(GLOB_RECURSE LIBRARY_MACOS_SOURCE_FILES CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/macos/src/*.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/macos/src/*.cc"
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/macos/src/*.cxx"
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/macos/src/*.mm"
    )
    list(APPEND LIBRARY_SOURCE_FILES ${LIBRARY_MACOS_SOURCE_FILES})
endif ()
if (EMSCRIPTEN)
    file(GLOB_RECURSE LIBRARY_WEB_SOURCE_FILES CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/web/src/*.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/web/src/*.cc"
            "${CMAKE_CURRENT_SOURCE_DIR}/platform/web/src/*.cxx"
    )
    list(APPEND LIBRARY_SOURCE_FILES ${LIBRARY_WEB_SOURCE_FILES})
endif ()

huxerui_add_library(huxerui_inapppurchase
        SOURCES
            ${LIBRARY_SOURCE_FILES}
        RESOURCES
            resources
        RESOURCE_NAMESPACE
            huxerui_inapppurchase
)

add_library(HuxerUI::InAppPurchase ALIAS huxerui_inapppurchase)

if (HUXERUI_LIBRARY_GRAPH_ONLY)
    return()
endif ()

target_include_directories(huxerui_inapppurchase PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
        "$<INSTALL_INTERFACE:include>"
)

target_compile_features(huxerui_inapppurchase PUBLIC cxx_std_20)

if (IOS)
    target_compile_options(huxerui_inapppurchase PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
    target_link_libraries(huxerui_inapppurchase PRIVATE
            "-framework StoreKit" "-framework Foundation" "-framework UIKit"
    )
elseif (APPLE)
    target_compile_options(huxerui_inapppurchase PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
    target_link_libraries(huxerui_inapppurchase PRIVATE
            "-framework StoreKit" "-framework Foundation" "-framework AppKit"
    )

    find_program(HUXERUI_IAP_SWIFTC NAMES swiftc)
    if (HUXERUI_IAP_SWIFTC)
        set(_iap_swift_source
                "${CMAKE_CURRENT_SOURCE_DIR}/platform/macos/src/inapppurchase_macos_storekit2.swift")
        set(_iap_swift_deploy "${CMAKE_OSX_DEPLOYMENT_TARGET}")
        if (NOT _iap_swift_deploy)
            set(_iap_swift_deploy "12.0")
        endif ()
        set(_iap_swift_arch "${CMAKE_OSX_ARCHITECTURES}")
        if (NOT _iap_swift_arch)
            set(_iap_swift_arch "${CMAKE_HOST_SYSTEM_PROCESSOR}")
        endif ()
        if (_iap_swift_arch STREQUAL "aarch64")
            set(_iap_swift_arch "arm64")
        endif ()
        set(_iap_swift_obj "${CMAKE_CURRENT_BINARY_DIR}/inapppurchase_storekit2.o")
        set(_iap_swift_args
                -c "${_iap_swift_source}"
                -o "${_iap_swift_obj}"
                -module-name HuxerUIInAppPurchaseStoreKit2
                -parse-as-library
                -target "${_iap_swift_arch}-apple-macos${_iap_swift_deploy}"
        )
        if (CMAKE_OSX_SYSROOT)
            list(APPEND _iap_swift_args -sdk "${CMAKE_OSX_SYSROOT}")
        endif ()
        add_custom_command(
                OUTPUT "${_iap_swift_obj}"
                COMMAND "${HUXERUI_IAP_SWIFTC}" ${_iap_swift_args}
                DEPENDS "${_iap_swift_source}"
                COMMENT "Compiling StoreKit 2 Swift bridge for macOS"
                VERBATIM
        )
        add_custom_target(huxerui_inapppurchase_macos_swift DEPENDS "${_iap_swift_obj}")
        add_dependencies(huxerui_inapppurchase huxerui_inapppurchase_macos_swift)
        target_link_libraries(huxerui_inapppurchase PRIVATE "${_iap_swift_obj}")
    endif ()
endif ()

option(HUXERUI_INAPPPURCHASE_BUILD_TESTS "Build the in-app purchase contract and platform tests" OFF)
if (HUXERUI_INAPPPURCHASE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif ()
