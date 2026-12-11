#include "io.hpp"

#include <bit>
#include <charconv>
#include <iostream>
#include <limits>
#include <utility>

namespace {

constexpr IoError END_OF_INPUT{ErrorCode::RunIoEof, "end of input"};
constexpr IoError INPUT_FAILURE{ErrorCode::RunIoFormat, "input stream failure"};
constexpr IoError INT_FORMAT{ErrorCode::RunIoFormat, "expected a signed decimal int64"};
constexpr IoError INT_RANGE{ErrorCode::RunIoFormat, "decimal integer is outside int64 range"};
constexpr IoError OUTPUT_FAILURE{ErrorCode::RunIoWrite, "output stream write failed"};
constexpr IoError FLUSH_FAILURE{ErrorCode::RunIoWrite, "output stream flush failed"};

bool kIsAsciiSpace(const char value) noexcept
{
    return value == ' ' || value == '\t' || value == '\n' || value == '\r' || value == '\f' || value == '\v';
}

} // namespace

IoContext::IoContext() noexcept : IoContext(std::cin, std::cout)
{
}

IoContext::IoContext(std::istream& input, std::ostream& output) noexcept : input(&input), output(&output)
{
}

std::expected<char, IoError> IoContext::kReadByte(const bool peek)
{
    using Traits = std::istream::traits_type;
    try {
        const auto value = peek ? this->input->peek() : this->input->get();
        if (!Traits::eq_int_type(value, Traits::eof())) {
            return Traits::to_char_type(value);
        }
    } catch (...) {
        // A stream with exceptions enabled may throw on EOF or on streambuf failure.
    }
    return std::unexpected(this->input->eof() && !this->input->bad() ? END_OF_INPUT : INPUT_FAILURE);
}

std::expected<std::int64_t, IoError> IoContext::readInt()
{
    auto current = this->kReadByte(true);
    while (current && kIsAsciiSpace(*current)) {
        if (const auto consumed = this->kReadByte(false); !consumed) {
            return std::unexpected(consumed.error());
        }
        current = this->kReadByte(true);
    }
    if (!current) {
        return std::unexpected(current.error());
    }

    const bool negative = *current == '-';
    if (negative || *current == '+') {
        if (const auto consumed = this->kReadByte(false); !consumed) {
            return std::unexpected(consumed.error());
        }
        current = this->kReadByte(true);
    }

    const auto limit = std::uint64_t{std::numeric_limits<std::int64_t>::max()} + negative;
    std::uint64_t magnitude{};
    bool has_digits = false;
    bool out_of_range = false;
    bool invalid = false;
    // Consume malformed tokens too, but leave the first delimiter in the stream.
    while (current && !kIsAsciiSpace(*current)) {
        const auto value = *current;
        if (value >= '0' && value <= '9') {
            has_digits = true;
            const auto digit = static_cast<std::uint64_t>(value - '0');
            if (magnitude > (limit - digit) / 10) {
                out_of_range = true;
            } else {
                magnitude = magnitude * 10 + digit;
            }
        } else {
            invalid = true;
        }

        if (const auto consumed = this->kReadByte(false); !consumed) {
            return std::unexpected(consumed.error());
        }
        current = this->kReadByte(true);
    }
    if (!current && current.error().code != ErrorCode::RunIoEof) {
        return std::unexpected(current.error());
    }
    if (!has_digits || invalid) {
        return std::unexpected(INT_FORMAT);
    }
    if (out_of_range) {
        return std::unexpected(INT_RANGE);
    }
    return std::bit_cast<std::int64_t>(negative ? std::uint64_t{0} - magnitude : magnitude);
}

std::expected<std::int64_t, IoError> IoContext::readChar()
{
    const auto byte = this->kReadByte(false);
    if (!byte) {
        return std::unexpected(byte.error());
    }
    return std::bit_cast<std::uint8_t>(*byte);
}

std::expected<void, IoError> IoContext::kWrite(const std::string_view text)
{
    if (!std::in_range<std::streamsize>(text.size())) {
        return std::unexpected(OUTPUT_FAILURE);
    }
    try {
        if (!text.empty()) {
            this->output->write(text.data(), static_cast<std::streamsize>(text.size()));
        }
        if (*this->output) {
            return {};
        }
    } catch (...) {
        // Stream exception masks or a custom streambuf may turn failures into exceptions.
    }
    return std::unexpected(OUTPUT_FAILURE);
}

std::expected<void, IoError> IoContext::printInt(const std::int64_t value)
{
    char buffer[std::numeric_limits<std::int64_t>::digits10 + 3]{};
    const auto end = std::to_chars(buffer, buffer + sizeof(buffer), value).ptr;
    return this->kWrite({buffer, static_cast<std::size_t>(end - buffer)});
}

std::expected<void, IoError> IoContext::printBool(const bool value)
{
    return this->kWrite(value ? "true" : "false");
}

std::expected<void, IoError> IoContext::printChar(const char value)
{
    return this->kWrite({&value, 1});
}

std::expected<void, IoError> IoContext::printStr(const std::string_view value)
{
    return this->kWrite(value);
}

std::expected<void, IoError> IoContext::printEndl()
{
    return this->kWrite("\n");
}

std::expected<void, IoError> IoContext::flush() noexcept
{
    try {
        this->output->flush();
        if (*this->output) {
            return {};
        }
    } catch (...) {
        // A stream exception mask or sync() can turn a flush failure into an exception.
    }
    return std::unexpected(FLUSH_FAILURE);
}
