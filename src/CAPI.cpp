#include <RIO/rio.h>

#include "Detail.hpp"

#include <cstddef>
#include <exception>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <vector>

struct rio_file_data
{
	RIO::FileData data;
};

struct rio_batch
{
	std::vector<RIO::Result<RIO::FileData>> results;
	std::vector<bool>                       taken;
};

struct rio_file_reader
{
	RIO::FileReader reader;
};

struct rio_file_writer
{
	RIO::FileWriter writer;
};

namespace
{
	using namespace RIO;

	static_assert(static_cast<rio_status>(ErrorCode::NONE) == RIO_OK);
	static_assert(static_cast<rio_status>(ErrorCode::FILE_NOT_FOUND) == RIO_ERROR_FILE_NOT_FOUND);
	static_assert(static_cast<rio_status>(ErrorCode::FILE_IS_DIRECTORY) == RIO_ERROR_FILE_IS_DIRECTORY);
	static_assert(static_cast<rio_status>(ErrorCode::FILE_TOO_LARGE) == RIO_ERROR_FILE_TOO_LARGE);
	static_assert(static_cast<rio_status>(ErrorCode::OUT_OF_MEMORY) == RIO_ERROR_OUT_OF_MEMORY);
	static_assert(static_cast<rio_status>(ErrorCode::FILE_READ_FAILED) == RIO_ERROR_READ_FAILED);
	static_assert(static_cast<rio_status>(ErrorCode::FILE_WRITE_FAILED) == RIO_ERROR_WRITE_FAILED);
	static_assert(static_cast<rio_status>(ErrorCode::FILE_MAP_FAILED) == RIO_ERROR_MAP_FAILED);
	static_assert(static_cast<rio_status>(ErrorCode::IO_RING_FAILED) == RIO_ERROR_IO_RING_FAILED);
	static_assert(static_cast<rio_status>(ErrorCode::INVALID_ARGUMENT) == RIO_ERROR_INVALID_ARGUMENT);
	static_assert(static_cast<rio_status>(ErrorCode::UNKNOWN) == RIO_ERROR_UNKNOWN);

	static_assert(static_cast<rio_strategy>(Strategy::Batch) == RIO_STRATEGY_BATCH);
	static_assert(static_cast<rio_access>(Access::Reuse) == RIO_ACCESS_REUSE);
	static_assert(static_cast<rio_direct_io>(DirectIO::Never) == RIO_DIRECT_IO_NEVER);
	static_assert(static_cast<rio_log_level>(LogLevel::Error) == RIO_LOG_ERROR);

	struct LastError
	{
		rio_status  code{ RIO_OK };
		std::int32_t os_code{};
		std::string message{};
	};

	[[nodiscard]] LastError& last_error() noexcept
	{
		thread_local LastError error{};
		return error;
	}

	rio_status set_error(rio_status code, std::int32_t os_code, const char* message) noexcept
	{
		LastError& error{ last_error() };
		error.code = code;
		error.os_code = os_code;

		try
		{
			error.message = message;
		}
		catch (...)
		{
			error.message.clear();
		}

		return code;
	}

	rio_status set_error(const Error& error) noexcept
	{
		LastError& last{ last_error() };
		last.code = static_cast<rio_status>(error.code());
		last.os_code = error.cause().value();

		try
		{
			last.message = error.to_string();
		}
		catch (...)
		{
			last.message.clear();
		}

		return last.code;
	}

	rio_status invalid_argument(const char* message) noexcept
	{
		return set_error(RIO_ERROR_INVALID_ARGUMENT, 0, message);
	}

	template <typename Body>
	rio_status guarded(Body&& body) noexcept
	{
		try
		{
			return body();
		}
		catch (const std::bad_alloc&)
		{
			return set_error(RIO_ERROR_OUT_OF_MEMORY, 0, "out of memory");
		}
		catch (const std::exception& exception)
		{
			return set_error(RIO_ERROR_UNKNOWN, 0, exception.what());
		}
		catch (...)
		{
			return set_error(RIO_ERROR_UNKNOWN, 0, "unknown exception");
		}
	}

	template <typename T>
	[[nodiscard]] rio_status report(const Result<T>& result) noexcept
	{
		return result ? RIO_OK : set_error(result.error());
	}

	[[nodiscard]] std::filesystem::path to_path(const char* utf8)
	{
		return std::filesystem::path{ std::u8string_view{ reinterpret_cast<const char8_t*>(utf8) } };
	}

#define RIO_HAS(options, Struct, field) ((options)->struct_size >= offsetof(Struct, field) + sizeof((options)->field))

	[[nodiscard]] bool to_options(const rio_read_options* in, ReadOptions& out) noexcept
	{
		out = {};

		if (!in)
		{
			return true;
		}

		if (in->struct_size < offsetof(rio_read_options, strategy) + sizeof(rio_strategy))
		{
			return false;
		}

		if (RIO_HAS(in, rio_read_options, strategy))
		{
			if (in->strategy < RIO_STRATEGY_AUTO || in->strategy > RIO_STRATEGY_BATCH)
			{
				return false;
			}

			out.strategy = static_cast<Strategy>(in->strategy);
		}

		if (RIO_HAS(in, rio_read_options, access))
		{
			if (in->access < RIO_ACCESS_SEQUENTIAL || in->access > RIO_ACCESS_REUSE)
			{
				return false;
			}

			out.access = static_cast<Access>(in->access);
		}

		if (RIO_HAS(in, rio_read_options, direct_io))
		{
			if (in->direct_io < RIO_DIRECT_IO_AUTO || in->direct_io > RIO_DIRECT_IO_NEVER)
			{
				return false;
			}

			out.direct = static_cast<DirectIO>(in->direct_io);
		}

		if (RIO_HAS(in, rio_read_options, small_max))
		{
			out.small_max = in->small_max;
		}

		if (RIO_HAS(in, rio_read_options, huge_min))
		{
			out.huge_min = in->huge_min;
		}

		if (RIO_HAS(in, rio_read_options, direct_min))
		{
			out.direct_min = in->direct_min;
		}

		if (RIO_HAS(in, rio_read_options, batch_min_files))
		{
			out.batch_min_files = static_cast<usize>(in->batch_min_files);
		}

		if (RIO_HAS(in, rio_read_options, chunk_size))
		{
			out.chunk_size = static_cast<usize>(in->chunk_size);
		}

		if (RIO_HAS(in, rio_read_options, queue_depth))
		{
			out.queue_depth = in->queue_depth;
		}

		return true;
	}

	[[nodiscard]] bool to_options(const rio_write_options* in, WriteOptions& out) noexcept
	{
		out = {};

		if (!in)
		{
			return true;
		}

		if (in->struct_size < offsetof(rio_write_options, create_directories) + sizeof(std::int32_t))
		{
			return false;
		}

		if (RIO_HAS(in, rio_write_options, create_directories))
		{
			out.create_directories = in->create_directories != 0;
		}

		if (RIO_HAS(in, rio_write_options, durable))
		{
			out.durable = in->durable != 0;
		}

		return true;
	}

	[[nodiscard]] std::span<const std::byte> to_bytes(const void* bytes, std::size_t size) noexcept
	{
		return { static_cast<const std::byte*>(bytes), size };
	}

	struct CLog
	{
		rio_log_callback callback{};
		void*            user{};
	};

	CLog       g_c_log{};
	std::mutex g_c_log_mutex{};

	void forward_log(LogLevel level, std::string_view message, void* user)
	{
		const auto* sink{ static_cast<const CLog*>(user) };
		sink->callback(static_cast<rio_log_level>(level), message.data(), message.size(), sink->user);
	}
}

extern "C"
{
	void rio_read_options_init(rio_read_options* options)
	{
		if (!options)
		{
			return;
		}

		const ReadOptions defaults{};

		*options = {};
		options->struct_size = sizeof(rio_read_options);
		options->strategy = static_cast<rio_strategy>(defaults.strategy);
		options->access = static_cast<rio_access>(defaults.access);
		options->direct_io = static_cast<rio_direct_io>(defaults.direct);
		options->small_max = defaults.small_max;
		options->huge_min = defaults.huge_min;
		options->direct_min = defaults.direct_min;
		options->batch_min_files = defaults.batch_min_files;
		options->chunk_size = defaults.chunk_size;
		options->queue_depth = defaults.queue_depth;
	}

	void rio_write_options_init(rio_write_options* options)
	{
		if (!options)
		{
			return;
		}

		const WriteOptions defaults{};

		*options = {};
		options->struct_size = sizeof(rio_write_options);
		options->create_directories = defaults.create_directories ? 1 : 0;
		options->durable = defaults.durable ? 1 : 0;
	}

	uint32_t rio_version(void)
	{
		return RIO_VERSION;
	}

	const char* rio_version_string(void)
	{
		return RIO_VERSION_STRING;
	}

	const char* rio_status_name(rio_status status)
	{
		if (status == RIO_OK)
		{
			return "OK";
		}

		return format_as(static_cast<ErrorCode>(status)).data();
	}

	const char* rio_strategy_name(rio_strategy strategy)
	{
		return format_as(static_cast<Strategy>(strategy)).data();
	}

	int32_t rio_ring_available(void)
	{
		return ring_available() ? 1 : 0;
	}

	rio_strategy rio_choose(uint64_t size, const rio_read_options* options)
	{
		ReadOptions converted{};

		if (!to_options(options, converted))
		{
			converted = {};
		}

		return static_cast<rio_strategy>(choose(size, converted));
	}

	rio_status rio_last_error_code(void)
	{
		return last_error().code;
	}

	const char* rio_last_error_message(void)
	{
		return last_error().message.c_str();
	}

	int32_t rio_last_error_os_code(void)
	{
		return last_error().os_code;
	}

	void rio_clear_error(void)
	{
		LastError& error{ last_error() };
		error.code = RIO_OK;
		error.os_code = 0;
		error.message.clear();
	}

	void rio_set_log_callback(rio_log_callback callback, void* user)
	{
		const std::scoped_lock lock{ g_c_log_mutex };

		set_log_callback(nullptr);
		g_c_log = { callback, user };

		if (callback)
		{
			set_log_callback(&forward_log, &g_c_log);
		}
	}

	rio_status rio_read(const char* path, const rio_read_options* options, rio_file_data** out)
	{
		return guarded([&]() -> rio_status
		{
			if (!path || !out)
			{
				return invalid_argument("rio_read: path and out must not be NULL");
			}

			*out = nullptr;

			ReadOptions converted{};

			if (!to_options(options, converted))
			{
				return invalid_argument("rio_read: options not initialised with rio_read_options_init, or out of range");
			}

			auto result{ read(to_path(path), converted) };

			if (!result)
			{
				return set_error(result.error());
			}

			*out = new rio_file_data{ std::move(*result) };
			return RIO_OK;
		});
	}

	void* rio_file_data_bytes(rio_file_data* data)
	{
		return data ? data->data.data() : nullptr;
	}

	size_t rio_file_data_size(const rio_file_data* data)
	{
		return data ? data->data.size() : 0;
	}

	rio_strategy rio_file_data_strategy(const rio_file_data* data)
	{
		return data ? static_cast<rio_strategy>(data->data.strategy()) : RIO_STRATEGY_AUTO;
	}

	int32_t rio_file_data_is_mapped(const rio_file_data* data)
	{
		return data && data->data.is_mapped() ? 1 : 0;
	}

	int32_t rio_file_data_used_direct_io(const rio_file_data* data)
	{
		return data && data->data.used_direct_io() ? 1 : 0;
	}

	void rio_file_data_free(rio_file_data* data)
	{
		delete data;
	}

	rio_status rio_read_batch(const char* const* paths, size_t count, const rio_read_options* options, rio_batch** out)
	{
		return guarded([&]() -> rio_status
		{
			if (!out || (count > 0 && !paths))
			{
				return invalid_argument("rio_read_batch: paths and out must not be NULL");
			}

			*out = nullptr;

			ReadOptions converted{};

			if (!to_options(options, converted))
			{
				return invalid_argument("rio_read_batch: options not initialised with rio_read_options_init, or out of range");
			}

			std::vector<std::filesystem::path> files{};
			files.reserve(count);

			for (size_t index{}; index < count; ++index)
			{
				if (!paths[index])
				{
					return invalid_argument("rio_read_batch: a path is NULL");
				}

				files.push_back(to_path(paths[index]));
			}

			auto batch{ std::make_unique<rio_batch>() };
			batch->results = read(std::span<const std::filesystem::path>{ files }, converted);
			batch->taken.assign(batch->results.size(), false);

			*out = batch.release();
			return RIO_OK;
		});
	}

	size_t rio_batch_count(const rio_batch* batch)
	{
		return batch ? batch->results.size() : 0;
	}

	rio_status rio_batch_status(const rio_batch* batch, size_t index)
	{
		if (!batch || index >= batch->results.size())
		{
			return RIO_ERROR_INVALID_ARGUMENT;
		}

		const auto& result{ batch->results[index] };
		return result ? RIO_OK : static_cast<rio_status>(result.error().code());
	}

	const char* rio_batch_error_message(const rio_batch* batch, size_t index)
	{
		if (!batch || index >= batch->results.size())
		{
			return "invalid batch index";
		}

		const auto& result{ batch->results[index] };
		return result ? "" : result.error().message().c_str();
	}

	rio_file_data* rio_batch_take(rio_batch* batch, size_t index)
	{
		if (!batch || index >= batch->results.size() || batch->taken[index] || !batch->results[index])
		{
			return nullptr;
		}

		auto* data{ new (std::nothrow) rio_file_data{} };

		if (!data)
		{
			set_error(RIO_ERROR_OUT_OF_MEMORY, 0, "out of memory");
			return nullptr;
		}

		data->data = std::move(*batch->results[index]);
		batch->taken[index] = true;
		return data;
	}

	void rio_batch_free(rio_batch* batch)
	{
		delete batch;
	}

	rio_status rio_write(const char* path, const void* bytes, size_t size, const rio_write_options* options)
	{
		return guarded([&]() -> rio_status
		{
			if (!path || (size > 0 && !bytes))
			{
				return invalid_argument("rio_write: path and bytes must not be NULL");
			}

			WriteOptions converted{};

			if (!to_options(options, converted))
			{
				return invalid_argument("rio_write: options not initialised with rio_write_options_init");
			}

			return report(write(to_path(path), to_bytes(bytes, size), converted));
		});
	}

	rio_status rio_write_atomic(const char* path, const void* bytes, size_t size, const rio_write_options* options)
	{
		return guarded([&]() -> rio_status
		{
			if (!path || (size > 0 && !bytes))
			{
				return invalid_argument("rio_write_atomic: path and bytes must not be NULL");
			}

			WriteOptions converted{};

			if (!to_options(options, converted))
			{
				return invalid_argument("rio_write_atomic: options not initialised with rio_write_options_init");
			}

			return report(write_atomic(to_path(path), to_bytes(bytes, size), converted));
		});
	}

	rio_status rio_file_reader_open(const char* path, rio_access access, rio_file_reader** out)
	{
		return guarded([&]() -> rio_status
		{
			if (!path || !out)
			{
				return invalid_argument("rio_file_reader_open: path and out must not be NULL");
			}

			*out = nullptr;

			if (access < RIO_ACCESS_SEQUENTIAL || access > RIO_ACCESS_REUSE)
			{
				return invalid_argument("rio_file_reader_open: access out of range");
			}

			auto reader{ FileReader::open(to_path(path), static_cast<Access>(access)) };

			if (!reader)
			{
				return set_error(reader.error());
			}

			*out = new rio_file_reader{ std::move(*reader) };
			return RIO_OK;
		});
	}

	uint64_t rio_file_reader_size(const rio_file_reader* reader)
	{
		return reader ? reader->reader.size() : 0;
	}

	rio_status rio_file_reader_read_at(const rio_file_reader* reader, uint64_t offset, void* out, size_t size)
	{
		return guarded([&]() -> rio_status
		{
			if (!reader || (size > 0 && !out))
			{
				return invalid_argument("rio_file_reader_read_at: reader and out must not be NULL");
			}

			return report(reader->reader.read_at(offset, { static_cast<std::byte*>(out), size }));
		});
	}

	void rio_file_reader_close(rio_file_reader* reader)
	{
		delete reader;
	}

	rio_status rio_file_writer_create(const char* path, const rio_write_options* options, rio_file_writer** out)
	{
		return guarded([&]() -> rio_status
		{
			if (!path || !out)
			{
				return invalid_argument("rio_file_writer_create: path and out must not be NULL");
			}

			*out = nullptr;

			WriteOptions converted{};

			if (!to_options(options, converted))
			{
				return invalid_argument("rio_file_writer_create: options not initialised with rio_write_options_init");
			}

			auto writer{ FileWriter::create(to_path(path), converted) };

			if (!writer)
			{
				return set_error(writer.error());
			}

			*out = new rio_file_writer{ std::move(*writer) };
			return RIO_OK;
		});
	}

	uint64_t rio_file_writer_size(const rio_file_writer* writer)
	{
		return writer ? writer->writer.size() : 0;
	}

	rio_status rio_file_writer_append(rio_file_writer* writer, const void* bytes, size_t size)
	{
		return guarded([&]() -> rio_status
		{
			if (!writer || (size > 0 && !bytes))
			{
				return invalid_argument("rio_file_writer_append: writer and bytes must not be NULL");
			}

			return report(writer->writer.append(to_bytes(bytes, size)));
		});
	}

	rio_status rio_file_writer_write_at(rio_file_writer* writer, uint64_t offset, const void* bytes, size_t size)
	{
		return guarded([&]() -> rio_status
		{
			if (!writer || (size > 0 && !bytes))
			{
				return invalid_argument("rio_file_writer_write_at: writer and bytes must not be NULL");
			}

			return report(writer->writer.write_at(offset, to_bytes(bytes, size)));
		});
	}

	rio_status rio_file_writer_commit(rio_file_writer* writer)
	{
		return guarded([&]() -> rio_status
		{
			if (!writer)
			{
				return invalid_argument("rio_file_writer_commit: writer must not be NULL");
			}

			return report(writer->writer.commit());
		});
	}

	void rio_file_writer_free(rio_file_writer* writer)
	{
		delete writer;
	}
}
