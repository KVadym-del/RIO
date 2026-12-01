#include "Detail.hpp"

#include <array>
#include <atomic>
#include <charconv>
#include <cstdlib>
#include <mutex>

#if defined(RIO_USE_MIMALLOC)
#include <mimalloc.h>
#endif

#if defined(_WIN32)
#include <malloc.h>
#include <process.h>
#else
#include <unistd.h>
#endif

namespace RIO
{
	namespace
	{
		[[nodiscard]] bool env_flag(const char* name) noexcept
		{
#if defined(_WIN32)
			char* value{};
			usize length{};

			if (_dupenv_s(&value, &length, name) != 0 || !value)
			{
				return false;
			}

			const bool set{ value[0] != '\0' && value[0] != '0' };
			std::free(value);
			return set;
#else
			const char* value{ std::getenv(name) };
			return value && value[0] != '\0' && value[0] != '0';
#endif
		}

		class Category final : public std::error_category
		{
		public:
			[[nodiscard]] const char* name() const noexcept override
			{
				return "rio";
			}

			[[nodiscard]] std::string message(int value) const override
			{
				return std::string{ to_string(static_cast<ErrorCode>(value)) };
			}

			[[nodiscard]] std::error_condition default_error_condition(int value) const noexcept override
			{
				switch (static_cast<ErrorCode>(value))
				{
					case ErrorCode::FILE_NOT_FOUND:    return std::errc::no_such_file_or_directory;
					case ErrorCode::INVALID_ARGUMENT:  return std::errc::invalid_argument;
					case ErrorCode::OUT_OF_MEMORY:     return std::errc::not_enough_memory;
					case ErrorCode::FILE_IS_DIRECTORY: return std::errc::is_a_directory;
					case ErrorCode::FILE_TOO_LARGE:    return std::errc::file_too_large;
					case ErrorCode::FILE_READ_FAILED:
					case ErrorCode::FILE_WRITE_FAILED: return std::errc::io_error;
					default:                           return { value, *this };
				}
			}
		};

		struct LogSink
		{
			std::mutex  mutex{};
			LogCallback callback{};
			void*       user{};
		};

		[[nodiscard]] LogSink& log_sink() noexcept
		{
			static LogSink sink{};
			return sink;
		}

		std::atomic<bool> g_log_enabled{ false };
	}

	std::string_view to_string(ErrorCode code) noexcept
	{
		return format_as(code);
	}

	const std::error_category& error_category() noexcept
	{
		static const Category category{};
		return category;
	}

	std::string Error::to_string() const
	{
		std::string text{ m_message };

		if (!text.empty())
		{
			text += ' ';
		}

		text += '[';
		text += RIO::to_string(m_code);
		text += ']';

		if (m_cause)
		{
			text += " (cause: ";
			text += m_cause.category().name();
			text += ':';
			text += std::to_string(m_cause.value());
			text += ' ';
			text += m_cause.message();
			text += ')';
		}

		return text;
	}

	void set_log_callback(LogCallback callback, void* user) noexcept
	{
		LogSink&               sink{ log_sink() };
		const std::scoped_lock lock{ sink.mutex };
		sink.callback = callback;
		sink.user = user;
		g_log_enabled.store(callback != nullptr, std::memory_order_release);
	}

	std::string_view version() noexcept
	{
		return RIO_VERSION_STRING;
	}

	FileData::FileData(FileData&& other) noexcept
		: m_data{ std::exchange(other.m_data, nullptr) }
		, m_size{ std::exchange(other.m_size, 0) }
		, m_map_length{ std::exchange(other.m_map_length, 0) }
		, m_kind{ std::exchange(other.m_kind, Kind::Empty) }
		, m_strategy{ other.m_strategy }
		, m_direct{ other.m_direct }
	{}

	FileData& FileData::operator=(FileData&& other) noexcept
	{
		if (this != &other)
		{
			release();

			m_data = std::exchange(other.m_data, nullptr);
			m_size = std::exchange(other.m_size, 0);
			m_map_length = std::exchange(other.m_map_length, 0);
			m_kind = std::exchange(other.m_kind, Kind::Empty);
			m_strategy = other.m_strategy;
			m_direct = other.m_direct;
		}

		return *this;
	}

	FileData::~FileData()
	{
		release();
	}

	void FileData::release() noexcept
	{
		if (m_kind == Kind::Heap)
		{
			Detail::free_aligned(m_data);
		}
		else if (m_kind == Kind::Mapped)
		{
			Detail::unmap(m_data, m_map_length);
		}

		m_data = nullptr;
		m_size = 0;
		m_map_length = 0;
		m_kind = Kind::Empty;
	}

	namespace Detail
	{
		std::byte* alloc_aligned(usize bytes, usize alignment) noexcept
		{
			if (bytes == 0)
			{
				bytes = alignment;
			}

#if defined(RIO_USE_MIMALLOC)
			void* pointer{ mi_malloc_aligned(bytes, alignment) };
#elif defined(_WIN32)
			void* pointer{ _aligned_malloc(bytes, alignment) };
#else
			void* pointer{};

			if (::posix_memalign(&pointer, alignment, bytes) != 0)
			{
				pointer = nullptr;
			}
#endif

			return static_cast<std::byte*>(pointer);
		}

		void free_aligned(std::byte* pointer) noexcept
		{
#if defined(RIO_USE_MIMALLOC)
			mi_free(pointer);
#elif defined(_WIN32)
			_aligned_free(pointer);
#else
			std::free(pointer);
#endif
		}

		std::string path_string(const std::filesystem::path& path)
		{
#if defined(_WIN32)
			const auto utf8{ path.u8string() };
			return { reinterpret_cast<const char*>(utf8.data()), utf8.size() };
#else
			return path.native();
#endif
		}

		std::unexpected<Error> fail(ErrorCode code, std::error_code cause, std::string message)
		{
			return std::unexpected(Error{ code, cause, std::move(message) });
		}

		std::unexpected<Error> io_error(std::error_code cause, std::string_view operation, const std::filesystem::path& path, ErrorCode fallback)
		{
			const ErrorCode code{ [&]
			{
				if (cause == std::errc::no_such_file_or_directory)
				{
					return ErrorCode::FILE_NOT_FOUND;
				}

				if (cause == std::errc::is_a_directory)
				{
					return ErrorCode::FILE_IS_DIRECTORY;
				}

				if (cause == std::errc::file_too_large || cause == std::errc::value_too_large)
				{
					return ErrorCode::FILE_TOO_LARGE;
				}

				if (cause == std::errc::not_enough_memory)
				{
					return ErrorCode::OUT_OF_MEMORY;
				}

				return fallback;
			}() };

			std::string message{ "cannot " };
			message += operation;
			message += " '";
			message += path_string(path);
			message += '\'';

			return fail(code, cause, std::move(message));
		}

		void log(LogLevel level, std::string_view message) noexcept
		{
			if (!g_log_enabled.load(std::memory_order_acquire))
			{
				return;
			}

			LogSink&               sink{ log_sink() };
			const std::scoped_lock lock{ sink.mutex };

			if (sink.callback)
			{
				sink.callback(level, message, sink.user);
			}
		}
	}

	bool ring_available() noexcept
	{
		static const bool available{ [] { return !env_flag("RIO_DISABLE_IO_RING") && Detail::platform_ring_available(); }() };
		return available;
	}

	Strategy choose(u64 size, const ReadOptions& options) noexcept
	{
		if (options.strategy == Strategy::Batch)
		{
			return Strategy::Huge;
		}

		if (options.strategy != Strategy::Auto)
		{
			return options.strategy;
		}

		if (size <= options.small_max)
		{
			return Strategy::Small;
		}

		if (options.access != Access::Sequential)
		{
			return Strategy::Mapped;
		}

		if (size >= options.huge_min && ring_available())
		{
			return Strategy::Huge;
		}

		return Strategy::Medium;
	}

	std::string_view to_string(Strategy strategy) noexcept
	{
		return format_as(strategy);
	}

	Result<FileData> read(const std::filesystem::path& file)
	{
		return Detail::read_single(file, {});
	}

	Result<FileData> read(const std::filesystem::path& file, const ReadOptions& options)
	{
		return Detail::read_single(file, options);
	}

	Result<FileData> read(const std::filesystem::path& file, Access access)
	{
		return Detail::read_single(file, ReadOptions{ .access = access });
	}

	Result<FileData> read(const std::filesystem::path& file, Strategy strategy)
	{
		return Detail::read_single(file, ReadOptions{ .strategy = strategy });
	}

	std::vector<Result<FileData>> read(std::span<const std::filesystem::path> files, const ReadOptions& options)
	{
		const bool use_ring{
			ring_available() && options.access == Access::Sequential &&
			(options.strategy == Strategy::Batch || (options.strategy == Strategy::Auto && files.size() >= options.batch_min_files))
		};

		if (use_ring)
		{
			auto results{ Detail::read_ring(files, options, Strategy::Batch) };

			if (results)
			{
				return std::move(*results);
			}

			Detail::log(LogLevel::Warning, "RIO batch ring failed, falling back to sequential reads: " + results.error().to_string());
		}

		ReadOptions single{ options };

		if (single.strategy == Strategy::Batch)
		{
			single.strategy = Strategy::Auto;
		}

		std::vector<Result<FileData>> results{};
		results.reserve(files.size());

		for (const auto& file : files)
		{
			results.push_back(Detail::read_single(file, single));
		}

		return results;
	}

	std::vector<Result<FileData>> read(std::initializer_list<std::filesystem::path> files, const ReadOptions& options)
	{
		return read(std::span<const std::filesystem::path>{ files.begin(), files.size() }, options);
	}

	namespace
	{
		[[nodiscard]] Status prepare_parent(const std::filesystem::path& file, const WriteOptions& options)
		{
			if (!options.create_directories || !file.has_parent_path())
			{
				return success();
			}

			std::error_code error{};
			std::filesystem::create_directories(file.parent_path(), error);

			if (error)
			{
				return Detail::io_error(error, "create directory", file.parent_path(), ErrorCode::FILE_WRITE_FAILED);
			}

			return success();
		}

		void append_hex(std::filesystem::path& path, u32 value)
		{
			std::array<char, 8> digits{};
			const auto [end, error]{ std::to_chars(digits.data(), digits.data() + digits.size(), value, 16) };
			path += std::string_view{ digits.data(), static_cast<usize>(end - digits.data()) };
		}
	}

	std::filesystem::path Detail::temporary_path(const std::filesystem::path& file)
	{
		static std::atomic<u32> counter{};

#if defined(_WIN32)
		const auto process{ static_cast<u32>(_getpid()) };
#else
		const auto process{ static_cast<u32>(::getpid()) };
#endif

		std::filesystem::path temporary{ file };
		temporary += ".";
		append_hex(temporary, process);
		temporary += "-";
		append_hex(temporary, counter.fetch_add(1, std::memory_order_relaxed));
		temporary += ".tmp";
		return temporary;
	}

	Status write(const std::filesystem::path& file, std::span<const std::byte> bytes, const WriteOptions& options)
	{
		RIO_CHECK(prepare_parent(file, options));
		return Detail::write_file(file, bytes, options);
	}

	Status write_atomic(const std::filesystem::path& file, std::span<const std::byte> bytes, const WriteOptions& options)
	{
		RIO_CHECK(prepare_parent(file, options));
		return Detail::replace_file(file, bytes, options);
	}

	namespace
	{
		[[nodiscard]] std::unexpected<Error> closed_error(std::string_view operation, const std::filesystem::path& path)
		{
			return Detail::io_error(std::make_error_code(std::errc::bad_file_descriptor), operation, path);
		}
	}

	FileReader::FileReader(FileReader&& other) noexcept
		: m_path{ std::move(other.m_path) }
		, m_size{ std::exchange(other.m_size, 0) }
		, m_handle{ std::exchange(other.m_handle, INVALID_HANDLE) }
	{}

	FileReader& FileReader::operator=(FileReader&& other) noexcept
	{
		if (this != &other)
		{
			close();

			m_path = std::move(other.m_path);
			m_size = std::exchange(other.m_size, 0);
			m_handle = std::exchange(other.m_handle, INVALID_HANDLE);
		}

		return *this;
	}

	FileReader::~FileReader()
	{
		close();
	}

	Result<FileReader> FileReader::open(const std::filesystem::path& file, Access access)
	{
		u64 size{};
		RIO_TRY(const Detail::NativeFile handle, Detail::open_reader(file, access, size));

		FileReader reader{};
		reader.m_path = file;
		reader.m_size = size;
		reader.m_handle = handle;
		return reader;
	}

	Status FileReader::read_at(u64 offset, std::span<std::byte> out) const
	{
		if (!is_open())
		{
			return closed_error("read", m_path);
		}

		return Detail::native_read_at(m_handle, offset, out, m_path);
	}

	void FileReader::close() noexcept
	{
		if (is_open())
		{
			Detail::close_file(std::exchange(m_handle, INVALID_HANDLE));
		}
	}

	FileWriter::FileWriter(FileWriter&& other) noexcept
		: m_path{ std::move(other.m_path) }
		, m_temporary{ std::move(other.m_temporary) }
		, m_options{ other.m_options }
		, m_size{ std::exchange(other.m_size, 0) }
		, m_handle{ std::exchange(other.m_handle, INVALID_HANDLE) }
	{}

	FileWriter& FileWriter::operator=(FileWriter&& other) noexcept
	{
		if (this != &other)
		{
			discard();

			m_path = std::move(other.m_path);
			m_temporary = std::move(other.m_temporary);
			m_options = other.m_options;
			m_size = std::exchange(other.m_size, 0);
			m_handle = std::exchange(other.m_handle, INVALID_HANDLE);
		}

		return *this;
	}

	FileWriter::~FileWriter()
	{
		discard();
	}

	Result<FileWriter> FileWriter::create(const std::filesystem::path& file, const WriteOptions& options)
	{
		RIO_CHECK(prepare_parent(file, options));

		FileWriter writer{};
		writer.m_path = file;
		writer.m_temporary = Detail::temporary_path(file);
		writer.m_options = options;

		RIO_TRY(const Detail::NativeFile handle, Detail::create_temporary(writer.m_temporary));
		writer.m_handle = handle;
		return writer;
	}

	Status FileWriter::append(std::span<const std::byte> bytes)
	{
		if (!is_open())
		{
			return closed_error("write", m_path);
		}

		RIO_CHECK(Detail::native_write_at(m_handle, m_size, bytes, m_temporary));
		m_size += bytes.size();
		return success();
	}

	Status FileWriter::write_at(u64 offset, std::span<const std::byte> bytes)
	{
		if (!is_open())
		{
			return closed_error("write", m_path);
		}

		if (offset > m_size || m_size - offset < bytes.size())
		{
			return Detail::io_error(std::make_error_code(std::errc::invalid_argument), "write past the end of", m_temporary, ErrorCode::FILE_WRITE_FAILED);
		}

		return Detail::native_write_at(m_handle, offset, bytes, m_temporary);
	}

	Status FileWriter::commit()
	{
		if (!is_open())
		{
			return closed_error("commit", m_path);
		}

		return Detail::commit_temporary(std::exchange(m_handle, INVALID_HANDLE), m_temporary, m_path, m_options);
	}

	void FileWriter::discard() noexcept
	{
		if (is_open())
		{
			Detail::discard_temporary(std::exchange(m_handle, INVALID_HANDLE), m_temporary);
		}
	}
}
