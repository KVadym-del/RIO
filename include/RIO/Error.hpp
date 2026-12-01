#pragma once

#include "Export.h"
#include "Types.hpp"

#include <expected>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4251) // std:: members of exported classes; see README "C++ API across a DLL"
#endif

namespace RIO
{
	enum class ErrorCode : u32
	{
		NONE              = 0,
		FILE_NOT_FOUND    = 1,
		FILE_IS_DIRECTORY = 2,
		FILE_TOO_LARGE    = 3,
		OUT_OF_MEMORY     = 4,
		FILE_READ_FAILED  = 5,
		FILE_WRITE_FAILED = 6,
		FILE_MAP_FAILED   = 7,
		IO_RING_FAILED    = 8,
		INVALID_ARGUMENT  = 9,
		UNKNOWN           = 10,
	};

	[[nodiscard]] RIO_API std::string_view to_string(ErrorCode code) noexcept;

	[[nodiscard]] constexpr std::string_view format_as(ErrorCode code) noexcept
	{
		switch (code)
		{
			case ErrorCode::NONE:              return "NONE";
			case ErrorCode::FILE_NOT_FOUND:    return "FILE_NOT_FOUND";
			case ErrorCode::FILE_IS_DIRECTORY: return "FILE_IS_DIRECTORY";
			case ErrorCode::FILE_TOO_LARGE:    return "FILE_TOO_LARGE";
			case ErrorCode::OUT_OF_MEMORY:     return "OUT_OF_MEMORY";
			case ErrorCode::FILE_READ_FAILED:  return "FILE_READ_FAILED";
			case ErrorCode::FILE_WRITE_FAILED: return "FILE_WRITE_FAILED";
			case ErrorCode::FILE_MAP_FAILED:   return "FILE_MAP_FAILED";
			case ErrorCode::IO_RING_FAILED:    return "IO_RING_FAILED";
			case ErrorCode::INVALID_ARGUMENT:  return "INVALID_ARGUMENT";
			case ErrorCode::UNKNOWN:           return "UNKNOWN";
		}

		return "UNRECOGNISED_ERROR_CODE";
	}

	[[nodiscard]] RIO_API const std::error_category& error_category() noexcept;

	[[nodiscard]] inline std::error_code make_error_code(ErrorCode code) noexcept
	{
		return { static_cast<int>(code), error_category() };
	}

	class RIO_API Error
	{
	public:
		Error() noexcept = default;

		explicit Error(ErrorCode code, std::error_code cause = {}, std::string message = {}) noexcept
			: m_code{ code }
			, m_cause{ cause }
			, m_message{ std::move(message) }
		{}

		[[nodiscard]] ErrorCode          code() const noexcept { return m_code; }
		[[nodiscard]] std::error_code    cause() const noexcept { return m_cause; }
		[[nodiscard]] const std::string& message() const noexcept { return m_message; }
		[[nodiscard]] u32                value() const noexcept { return static_cast<u32>(m_code); }

		[[nodiscard]] std::error_code error_code() const noexcept { return make_error_code(m_code); }

		[[nodiscard]] bool is(const std::error_condition& condition) const noexcept
		{
			return error_code() == condition || m_cause == condition;
		}

		[[nodiscard]] std::string to_string() const;

	private:
		ErrorCode       m_code{ ErrorCode::NONE };
		std::error_code m_cause{};
		std::string     m_message{};
	};

	using Status = std::expected<void, Error>;

	template <typename T = void>
	using Result = std::expected<T, Error>;

	[[nodiscard]] inline Status success() noexcept
	{
		return {};
	}
}

template <>
struct std::is_error_code_enum<RIO::ErrorCode> : std::true_type
{};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif
