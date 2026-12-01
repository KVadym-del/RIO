#ifndef RIO_EXPORT_H
#define RIO_EXPORT_H

#if defined(RIO_STATIC_DEFINE)
#define RIO_API
#elif defined(_WIN32) || defined(__CYGWIN__)
#if defined(RIO_BUILDING_SHARED)
#define RIO_API __declspec(dllexport)
#else
#define RIO_API __declspec(dllimport)
#endif
#elif defined(__GNUC__) || defined(__clang__)
#define RIO_API __attribute__((visibility("default")))
#else
#define RIO_API
#endif

#endif /* RIO_EXPORT_H */
