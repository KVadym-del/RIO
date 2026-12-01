#ifndef RIO_RIO_H
#define RIO_RIO_H

#include <stddef.h>
#include <stdint.h>

#include "Export.h"
#include <RIO/Version.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int32_t rio_status;
enum
{
	RIO_OK                      = 0,
	RIO_ERROR_FILE_NOT_FOUND    = 1,
	RIO_ERROR_FILE_IS_DIRECTORY = 2,
	RIO_ERROR_FILE_TOO_LARGE    = 3,
	RIO_ERROR_OUT_OF_MEMORY     = 4,
	RIO_ERROR_READ_FAILED       = 5,
	RIO_ERROR_WRITE_FAILED      = 6,
	RIO_ERROR_MAP_FAILED        = 7,
	RIO_ERROR_IO_RING_FAILED    = 8,
	RIO_ERROR_INVALID_ARGUMENT  = 9,
	RIO_ERROR_UNKNOWN           = 10
};

typedef int32_t rio_strategy;
enum
{
	RIO_STRATEGY_AUTO   = 0, /* pick by size and access pattern                         */
	RIO_STRATEGY_SMALL  = 1, /* one read into a heap buffer                             */
	RIO_STRATEGY_MEDIUM = 2, /* chunked sequential reads into a heap buffer             */
	RIO_STRATEGY_MAPPED = 3, /* private copy-on-write memory mapping                    */
	RIO_STRATEGY_HUGE   = 4, /* IoRing / io_uring, many chunks in flight, maybe direct  */
	RIO_STRATEGY_BATCH  = 5  /* many files through one shared ring                      */
};

typedef int32_t rio_access;
enum
{
	RIO_ACCESS_SEQUENTIAL = 0,
	RIO_ACCESS_RANDOM     = 1,
	RIO_ACCESS_REUSE      = 2
};

typedef int32_t rio_direct_io;
enum
{
	RIO_DIRECT_IO_AUTO   = 0,
	RIO_DIRECT_IO_ALWAYS = 1,
	RIO_DIRECT_IO_NEVER  = 2
};

typedef int32_t rio_log_level;
enum
{
	RIO_LOG_DEBUG   = 0,
	RIO_LOG_INFO    = 1,
	RIO_LOG_WARNING = 2,
	RIO_LOG_ERROR   = 3
};


typedef struct rio_read_options
{
	uint32_t      struct_size; /* = sizeof(rio_read_options); set by rio_read_options_init */
	rio_strategy  strategy;
	rio_access    access;
	rio_direct_io direct_io;
	uint64_t      small_max;       /* <= this: RIO_STRATEGY_SMALL             (64 KiB)  */
	uint64_t      huge_min;        /* >= this: RIO_STRATEGY_HUGE if a ring    (256 MiB) */
	uint64_t      direct_min;      /* >= this: unbuffered I/O in ring reads   (4 MiB)   */
	uint64_t      batch_min_files; /* >= this many paths: one shared ring     (8)       */
	uint64_t      chunk_size;      /* bytes per read request                  (2 MiB)   */
	uint32_t      queue_depth;     /* ring requests in flight                 (64)      */
	uint32_t      reserved;
} rio_read_options;

typedef struct rio_write_options
{
	uint32_t struct_size;        /* = sizeof(rio_write_options); set by rio_write_options_init */
	int32_t  create_directories; /* create missing parent directories (default 1)              */
	int32_t  durable;            /* flush to stable storage before returning (default 0)       */
	int32_t  reserved;
} rio_write_options;

/* Fill with defaults. Passing NULL where options are accepted also means defaults. */
RIO_API void rio_read_options_init(rio_read_options* options);
RIO_API void rio_write_options_init(rio_write_options* options);


RIO_API uint32_t    rio_version(void);
RIO_API const char* rio_version_string(void);

RIO_API const char* rio_status_name(rio_status status);
RIO_API const char* rio_strategy_name(rio_strategy strategy);

RIO_API int32_t rio_ring_available(void);

RIO_API rio_strategy rio_choose(uint64_t size, const rio_read_options* options);


RIO_API rio_status  rio_last_error_code(void);
RIO_API const char* rio_last_error_message(void);
RIO_API int32_t     rio_last_error_os_code(void);
RIO_API void        rio_clear_error(void);


typedef void (*rio_log_callback)(rio_log_level level, const char* message, size_t length, void* user);

RIO_API void rio_set_log_callback(rio_log_callback callback, void* user);


typedef struct rio_file_data rio_file_data;

RIO_API rio_status rio_read(const char* path, const rio_read_options* options, rio_file_data** out);

RIO_API void*        rio_file_data_bytes(rio_file_data* data);
RIO_API size_t       rio_file_data_size(const rio_file_data* data);
RIO_API rio_strategy rio_file_data_strategy(const rio_file_data* data);
RIO_API int32_t      rio_file_data_is_mapped(const rio_file_data* data);
RIO_API int32_t      rio_file_data_used_direct_io(const rio_file_data* data);
RIO_API void         rio_file_data_free(rio_file_data* data);


typedef struct rio_batch rio_batch;

RIO_API rio_status rio_read_batch(const char* const* paths, size_t count, const rio_read_options* options, rio_batch** out);

RIO_API size_t      rio_batch_count(const rio_batch* batch);
RIO_API rio_status  rio_batch_status(const rio_batch* batch, size_t index);
RIO_API const char* rio_batch_error_message(const rio_batch* batch, size_t index);
RIO_API rio_file_data* rio_batch_take(rio_batch* batch, size_t index);
RIO_API void           rio_batch_free(rio_batch* batch);


RIO_API rio_status rio_write(const char* path, const void* bytes, size_t size, const rio_write_options* options);
RIO_API rio_status rio_write_atomic(const char* path, const void* bytes, size_t size, const rio_write_options* options);


typedef struct rio_file_reader rio_file_reader;

RIO_API rio_status rio_file_reader_open(const char* path, rio_access access, rio_file_reader** out);
RIO_API uint64_t   rio_file_reader_size(const rio_file_reader* reader);
RIO_API rio_status rio_file_reader_read_at(const rio_file_reader* reader, uint64_t offset, void* out, size_t size);
RIO_API void       rio_file_reader_close(rio_file_reader* reader);

typedef struct rio_file_writer rio_file_writer;

RIO_API rio_status rio_file_writer_create(const char* path, const rio_write_options* options, rio_file_writer** out);
RIO_API uint64_t   rio_file_writer_size(const rio_file_writer* writer);
RIO_API rio_status rio_file_writer_append(rio_file_writer* writer, const void* bytes, size_t size);
RIO_API rio_status rio_file_writer_write_at(rio_file_writer* writer, uint64_t offset, const void* bytes, size_t size);
RIO_API rio_status rio_file_writer_commit(rio_file_writer* writer);
RIO_API void       rio_file_writer_free(rio_file_writer* writer);

#ifdef __cplusplus
}
#endif

#endif /* RIO_RIO_H */
