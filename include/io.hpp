#ifndef EYEVM_IO_HPP
#define EYEVM_IO_HPP

#include "errors.hpp"

#include <cstdint>
#include <expected>
#include <iosfwd>
#include <string_view>

struct IoError {
    ErrorCode code;
    std::string_view message;
};

class IoContext {
  public:
    IoContext() noexcept;
    IoContext(std::istream& input, std::ostream& output) noexcept;

    std::expected<std::int64_t, IoError> readInt();
    std::expected<std::int64_t, IoError> readChar();
    std::expected<void, IoError> printInt(std::int64_t value);
    std::expected<void, IoError> printBool(bool value);
    std::expected<void, IoError> printChar(char value);
    std::expected<void, IoError> printStr(std::string_view value);
    std::expected<void, IoError> printEndl();
    std::expected<void, IoError> flush() noexcept;

  private:
    std::expected<char, IoError> kReadByte(bool peek);
    std::expected<void, IoError> kWrite(std::string_view text);

    std::istream* input;
    std::ostream* output;
};

#endif
