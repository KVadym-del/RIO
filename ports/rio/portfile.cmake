vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO KVadym-del/RIO
    REF "v${VERSION}"
    SHA512 0
    HEAD_REF main
)

vcpkg_check_features(OUT_FEATURE_OPTIONS FEATURE_OPTIONS
    FEATURES
        liburing RIO_WITH_LIBURING
        mimalloc RIO_USE_MIMALLOC
)

if(VCPKG_LIBRARY_LINKAGE STREQUAL "static")
    set(RIO_STATIC ON)
    set(RIO_SHARED OFF)
else()
    set(RIO_STATIC OFF)
    set(RIO_SHARED ON)
endif()

if(VCPKG_CRT_LINKAGE STREQUAL "static")
    set(RIO_STATIC_RUNTIME ON)
else()
    set(RIO_STATIC_RUNTIME OFF)
endif()

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        ${FEATURE_OPTIONS}
        -DRIO_BUILD_STATIC=${RIO_STATIC}
        -DRIO_BUILD_SHARED=${RIO_SHARED}
        -DRIO_STATIC_RUNTIME=${RIO_STATIC_RUNTIME}
        -DRIO_INSTALL=ON
        -DRIO_USE_VCPKG=OFF
)

vcpkg_cmake_install()
vcpkg_cmake_config_fixup(PACKAGE_NAME rio CONFIG_PATH "lib/cmake/RIO")
vcpkg_fixup_pkgconfig()
vcpkg_copy_pdbs()

file(REMOVE_RECURSE
    "${CURRENT_PACKAGES_DIR}/debug/include"
    "${CURRENT_PACKAGES_DIR}/debug/share"
)

file(INSTALL "${CMAKE_CURRENT_LIST_DIR}/usage" DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}")

vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE.txt")
