cmake_minimum_required(VERSION 3.21)

option(RIO_WITH_LIBURING "Linux: needs liburing" ON)
option(RIO_USE_MIMALLOC  "Allocate I/O buffers with mimalloc" OFF)

if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  if (DEFINED ENV{VCPKG_ROOT} AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    set(RIO_USE_VCPKG_DEFAULT ON)
  else()
    set(RIO_USE_VCPKG_DEFAULT OFF)
  endif()
  option(RIO_USE_VCPKG "Install liburing / mimalloc with vcpkg (toolchain from $VCPKG_ROOT)" ${RIO_USE_VCPKG_DEFAULT})

  if (RIO_USE_VCPKG AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    if (NOT DEFINED ENV{VCPKG_ROOT})
      message(FATAL_ERROR "RIO_USE_VCPKG=ON needs VCPKG_ROOT in the environment (or pass CMAKE_TOOLCHAIN_FILE)")
    endif()
    file(TO_CMAKE_PATH "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake" RIO_VCPKG_TOOLCHAIN)
    set(CMAKE_TOOLCHAIN_FILE "${RIO_VCPKG_TOOLCHAIN}" CACHE FILEPATH "vcpkg toolchain")
  endif()

  set(RIO_VCPKG_TRIPLET "${VCPKG_TARGET_TRIPLET}")

  if (RIO_WITH_LIBURING)
    list(APPEND VCPKG_MANIFEST_FEATURES liburing)
  endif()
  if (RIO_USE_MIMALLOC)
    list(APPEND VCPKG_MANIFEST_FEATURES mimalloc)
  endif()
endif()

project(RIO
  VERSION 0.1.0
  DESCRIPTION "Rhapsody IO"
  LANGUAGES C CXX
)

option(RIO_BUILD_STATIC   "Build the static library (target RIO::Static)" ON)
option(RIO_BUILD_SHARED   "Build the shared library (target RIO::Shared)" ON)

option(RIO_STATIC_RUNTIME "Link the C/C++ runtime statically" OFF)

option(RIO_WITH_IORING      "Windows: batched / huge reads through IoRing (Windows 11 SDK)" ON)
option(RIO_LIBURING_STATIC  "Linux: link liburing.a instead of liburing.so" OFF)

option(RIO_INSTALL     "Generate install rules" ${PROJECT_IS_TOP_LEVEL})

if (NOT RIO_BUILD_STATIC AND NOT RIO_BUILD_SHARED)
  message(FATAL_ERROR "RIO: enable RIO_BUILD_STATIC, RIO_BUILD_SHARED or both")
endif()

include(GNUInstallDirs)

if (PROJECT_IS_TOP_LEVEL)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")
  set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/lib")
  set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/lib")
endif()

configure_file(cmake/Version.h.in "${PROJECT_BINARY_DIR}/include/RIO/Version.h" @ONLY)

set(RIO_PUBLIC_HEADERS
  include/RIO/Export.h
  include/RIO/Types.hpp
  include/RIO/Error.hpp
  include/RIO/RIO.hpp
  include/RIO/rio.h
)

set(RIO_SOURCES
  src/Detail.hpp
  src/Common.cpp
  src/Windows.cpp
  src/POSIX.cpp
  src/CAPI.cpp
)

set(RIO_HAVE_LIBURING OFF)

if (UNIX AND NOT APPLE AND RIO_WITH_LIBURING)
  set(RIO_LIBURING_GLOBAL ON)
  include(cmake/RIOLiburing.cmake)

  if (RIO_LIBURING_FOUND)
    set(RIO_HAVE_LIBURING ON)
    message(STATUS "RIO: io_uring enabled (${RIO_LIBURING_LIBRARY})")
  else()
    message(WARNING "RIO: liburing not found; batched and huge reads use buffered I/O. "
                    "Configure with vcpkg (VCPKG_ROOT), install liburing-devel,"
                    "or set RIO_WITH_LIBURING=OFF."
    )
  endif()
endif()

if (RIO_USE_MIMALLOC)
  find_package(mimalloc CONFIG REQUIRED)

  if (TARGET mimalloc-static)
    set(RIO_MIMALLOC_TARGET mimalloc-static)
  else()
    set(RIO_MIMALLOC_TARGET mimalloc)
  endif()
endif()

function(rio_apply_runtime target)
  if (NOT RIO_STATIC_RUNTIME)
    return()
  endif()

  if (MSVC)
    set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  elseif (MINGW)
    get_target_property(type ${target} TYPE)
    if (NOT type STREQUAL "STATIC_LIBRARY")
      target_link_options(${target} PRIVATE -static)
    endif()
  elseif (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    get_target_property(type ${target} TYPE)
    if (NOT type STREQUAL "STATIC_LIBRARY")
      target_link_options(${target} PRIVATE -static-libstdc++ -static-libgcc)
    endif()
  endif()
endfunction()

function(rio_apply_warnings target)
  if (MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endfunction()

function(rio_configure_library target)
  target_sources(${target} PRIVATE ${RIO_SOURCES} ${RIO_PUBLIC_HEADERS})

  target_compile_features(${target} PUBLIC cxx_std_23)

  set_target_properties(${target} PROPERTIES
    CXX_EXTENSIONS OFF
    CXX_VISIBILITY_PRESET hidden
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    POSITION_INDEPENDENT_CODE ON
  )

  target_include_directories(${target}
    PUBLIC
      $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
      $<BUILD_INTERFACE:${PROJECT_BINARY_DIR}/include>
      $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
      ${PROJECT_SOURCE_DIR}/src
  )

  rio_apply_warnings(${target})
  rio_apply_runtime(${target})

  if (WIN32 AND NOT RIO_WITH_IORING)
    target_compile_definitions(${target} PRIVATE RIO_DISABLE_IORING=1)
  endif()

  if (RIO_HAVE_LIBURING)
    target_link_libraries(${target} PRIVATE RIO::liburing)
    target_compile_definitions(${target} PRIVATE RIO_HAVE_LIBURING=1)
  endif()

  if (RIO_USE_MIMALLOC)
    target_link_libraries(${target} PRIVATE ${RIO_MIMALLOC_TARGET})
    target_compile_definitions(${target} PRIVATE RIO_USE_MIMALLOC=1)
  endif()
endfunction()

set(RIO_TARGETS)

if (RIO_BUILD_STATIC)
  add_library(rio_static STATIC)
  add_library(RIO::Static ALIAS rio_static)
  rio_configure_library(rio_static)

  target_compile_definitions(rio_static PUBLIC RIO_STATIC_DEFINE)

  if (MSVC)
    set(RIO_STATIC_OUTPUT_NAME rio_static)
  else()
    set(RIO_STATIC_OUTPUT_NAME rio)
  endif()

  set_target_properties(rio_static PROPERTIES
    OUTPUT_NAME ${RIO_STATIC_OUTPUT_NAME}
    EXPORT_NAME Static
  )

  list(APPEND RIO_TARGETS rio_static)
endif()

if (RIO_BUILD_SHARED)
  add_library(rio_shared SHARED)
  add_library(RIO::Shared ALIAS rio_shared)
  rio_configure_library(rio_shared)

  target_compile_definitions(rio_shared PRIVATE RIO_BUILDING_SHARED)

  set_target_properties(rio_shared PROPERTIES
    OUTPUT_NAME rio
    EXPORT_NAME Shared
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR}
  )

  if (UNIX AND NOT APPLE)
    target_link_options(rio_shared PRIVATE -Wl,--no-undefined)
  endif()

  list(APPEND RIO_TARGETS rio_shared)
endif()

add_library(rio INTERFACE)
add_library(RIO::RIO ALIAS rio)
set_target_properties(rio PROPERTIES EXPORT_NAME RIO)

if (RIO_BUILD_SHARED AND (BUILD_SHARED_LIBS OR NOT RIO_BUILD_STATIC))
  target_link_libraries(rio INTERFACE rio_shared)
else()
  target_link_libraries(rio INTERFACE rio_static)
endif()

list(APPEND RIO_TARGETS rio)

if (RIO_INSTALL)
  include(CMakePackageConfigHelpers)

  set(RIO_CMAKE_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/RIO")

  install(TARGETS ${RIO_TARGETS}
    EXPORT RIOTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
  )

  install(DIRECTORY include/RIO DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(FILES "${PROJECT_BINARY_DIR}/include/RIO/Version.h" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/RIO)

  if (MSVC AND RIO_BUILD_SHARED)
    install(FILES $<TARGET_PDB_FILE:rio_shared> DESTINATION ${CMAKE_INSTALL_BINDIR} OPTIONAL)
  endif()

  install(EXPORT RIOTargets NAMESPACE RIO:: DESTINATION ${RIO_CMAKE_DIR})
  install(FILES cmake/RIOLiburing.cmake DESTINATION ${RIO_CMAKE_DIR})

  configure_package_config_file(cmake/RIOConfig.cmake.in
    "${PROJECT_BINARY_DIR}/RIOConfig.cmake"
    INSTALL_DESTINATION ${RIO_CMAKE_DIR}
  )
  write_basic_package_version_file("${PROJECT_BINARY_DIR}/RIOConfigVersion.cmake"
    COMPATIBILITY SameMajorVersion
  )
  install(FILES
    "${PROJECT_BINARY_DIR}/RIOConfig.cmake"
    "${PROJECT_BINARY_DIR}/RIOConfigVersion.cmake"
    DESTINATION ${RIO_CMAKE_DIR}
  )

  set(RIO_PC_PRIVATE_LIBS "")
  set(RIO_PC_REQUIRES_PRIVATE "")
  if (RIO_HAVE_LIBURING)
    string(APPEND RIO_PC_REQUIRES_PRIVATE " liburing")
  endif()
  if (RIO_USE_MIMALLOC)
    string(APPEND RIO_PC_REQUIRES_PRIVATE " mimalloc")
  endif()
  if (NOT WIN32)
    string(APPEND RIO_PC_PRIVATE_LIBS " -lstdc++")
  endif()

  if (RIO_BUILD_SHARED)
    set(RIO_PC_NAME rio)
    set(RIO_PC_LIB rio)
    set(RIO_PC_CFLAGS "")
    configure_file(cmake/rio.pc.in "${PROJECT_BINARY_DIR}/rio.pc" @ONLY)
    install(FILES "${PROJECT_BINARY_DIR}/rio.pc" DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
  endif()

  if (RIO_BUILD_STATIC)
    set(RIO_PC_NAME rio-static)
    set(RIO_PC_LIB ${RIO_STATIC_OUTPUT_NAME})
    set(RIO_PC_CFLAGS "-DRIO_STATIC_DEFINE")
    configure_file(cmake/rio.pc.in "${PROJECT_BINARY_DIR}/rio-static.pc" @ONLY)
    install(FILES "${PROJECT_BINARY_DIR}/rio-static.pc" DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
  endif()
endif()

message(STATUS "RIO ${PROJECT_VERSION}: static=${RIO_BUILD_STATIC} shared=${RIO_BUILD_SHARED} "
               "static-runtime=${RIO_STATIC_RUNTIME} liburing=${RIO_HAVE_LIBURING} mimalloc=${RIO_USE_MIMALLOC}"
)
