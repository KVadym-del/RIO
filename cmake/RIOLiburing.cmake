if (TARGET RIO::liburing)
  set(RIO_LIBURING_FOUND TRUE)
  return()
endif()

find_path(RIO_LIBURING_INCLUDE_DIR liburing.h)

if (RIO_LIBURING_STATIC)
  find_library(RIO_LIBURING_LIBRARY NAMES liburing.a uring)
else()
  find_library(RIO_LIBURING_LIBRARY NAMES uring)
endif()

mark_as_advanced(RIO_LIBURING_INCLUDE_DIR RIO_LIBURING_LIBRARY)

if (RIO_LIBURING_INCLUDE_DIR AND RIO_LIBURING_LIBRARY)
  set(RIO_LIBURING_FOUND TRUE)

  if (RIO_LIBURING_GLOBAL)
    add_library(RIO::liburing UNKNOWN IMPORTED GLOBAL)
  else()
    add_library(RIO::liburing UNKNOWN IMPORTED)
  endif()

  set_target_properties(RIO::liburing PROPERTIES
    IMPORTED_LOCATION "${RIO_LIBURING_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${RIO_LIBURING_INCLUDE_DIR}"
  )
else()
  set(RIO_LIBURING_FOUND FALSE)
endif()
