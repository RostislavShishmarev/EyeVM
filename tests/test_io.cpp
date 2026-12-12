#include "check.hpp"
#include "io.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <string_view>

namespace {

class FailedStreamBuffer : public std::streambuf {
    int_type overflow(int_type) override
    {
        return traits_type::eof();
    }
};

class InterruptedInputBuffer : public std::streambuf {
  public:
    InterruptedInputBuffer(const std::string_view text, const std::size_t fail_at, const bool on_consume)
        : text(text), fail_at(fail_at), on_consume(on_consume)
    {
    }

  private:
    int_type underflow() override
    {
        if (!this->on_consume && this->position == this->fail_at) {
            throw std::runtime_error("input interrupted during peek");
        }
        return this->position == this->text.size() ? traits_type::eof()
                                                   : traits_type::to_int_type(this->text[this->position]);
    }

    int_type uflow() override
    {
        if (this->on_consume && this->position == this->fail_at) {
            throw std::runtime_error("input interrupted during consume");
        }
        const auto next = this->underflow();
        if (next != traits_type::eof()) {
            ++this->position;
        }
        return next;
    }

    std::string_view text;
    std::size_t fail_at;
    bool on_consume;
    std::size_t position{};
};

void kTestInterruptedInput()
{
    for (const std::size_t position : {0, 1, 2}) {
        // Interrupt consumption of whitespace, then the sign, then the digit.
        InterruptedInputBuffer buffer(" +7", position, true);
        std::istream input(&buffer);
        input.exceptions(std::ios::badbit);
        std::ostringstream output;
        IoContext io(input, output);
        const auto result = io.readInt();
        CHECK(!result && result.error().code == ErrorCode::RunIoFormat);
    }

    InterruptedInputBuffer buffer("7", 1, false);
    std::istream input(&buffer);
    std::ostringstream output;
    IoContext io(input, output);
    const auto result = io.readInt();
    CHECK(!result && result.error().code == ErrorCode::RunIoFormat);
}

class ShortWriteBuffer : public std::streambuf {
  public:
    std::string written;

  private:
    std::streamsize xsputn(const char* data, const std::streamsize count) override
    {
        const auto accepted = std::min<std::streamsize>(count, 2);
        this->written.append(data, static_cast<std::size_t>(accepted));
        return accepted;
    }
};

class FailedSyncBuffer : public std::stringbuf {
    int sync() override { return -1; }
};

void kTestFlushFailure()
{
    for (const bool exceptions : {false, true}) {
        FailedSyncBuffer buffer;
        std::ostream output(&buffer);
        if (exceptions) {
            output.exceptions(std::ios::badbit);
        }
        std::istringstream input;
        IoContext io(input, output);
        CHECK(io.printInt(42));
        CHECK(buffer.str() == "42");
        const auto flushed = io.flush();
        CHECK(!flushed && flushed.error().code == ErrorCode::RunIoWrite);
        CHECK(flushed.error().message.contains("flush"));
    }
}

void kTestPartialWriteAndNullInput()
{
    for (const bool exceptions : {false, true}) {
        ShortWriteBuffer buffer;
        std::ostream output(&buffer);
        if (exceptions) {
            output.exceptions(std::ios::badbit);
        }
        std::istringstream input(std::string("4\0", 2));
        IoContext io(input, output);
        const auto partial = io.printStr("abcd");
        CHECK(!partial && partial.error().code == ErrorCode::RunIoWrite);
        CHECK(buffer.written == "ab");
        CHECK(io.readChar() == 52);
        CHECK(io.readChar() == 0);
        const auto eof = io.readChar();
        CHECK(!eof && eof.error().code == ErrorCode::RunIoEof);
    }
}

void kTestIntegerInput()
{
    std::istringstream input(" \t\n\v\f\r+0 -9223372036854775808 9223372036854775807");
    std::ostringstream output;
    IoContext io(input, output);
    CHECK(io.readInt() == 0);
    CHECK(io.readInt() == std::numeric_limits<std::int64_t>::min());
    CHECK(io.readInt() == std::numeric_limits<std::int64_t>::max());
    const auto eof = io.readInt();
    CHECK(!eof && eof.error().code == ErrorCode::RunIoEof);

    for (const auto* token : {"1b", "abc", "+", "--1", "9223372036854775808", "-9223372036854775809",
                              "99999999999999999999999999999"}) {
        std::istringstream malformed(token);
        IoContext bad_io(malformed, output);
        const auto value = bad_io.readInt();
        CHECK(!value && value.error().code == ErrorCode::RunIoFormat);
    }

    std::istringstream whitespace(" \t");
    whitespace.exceptions(std::ios::eofbit | std::ios::failbit);
    IoContext eof_io(whitespace, output);
    const auto value = eof_io.readInt();
    CHECK(!value && value.error().code == ErrorCode::RunIoEof);
}

void kTestCharactersAndOutput()
{
    constexpr auto HIGH_BYTE = std::bit_cast<char>(std::uint8_t{0xff});
    std::istringstream input(std::string("12 ") + HIGH_BYTE + '\n');
    std::ostringstream output;
    output << std::hex;
    IoContext io(input, output);
    CHECK(io.readInt() == 12);
    CHECK(io.readChar() == 32);
    CHECK(io.readChar() == 255);
    CHECK(io.readChar() == 10);
    const auto eof = io.readChar();
    CHECK(!eof && eof.error().code == ErrorCode::RunIoEof);

    CHECK(io.printInt(std::numeric_limits<std::int64_t>::min()));
    CHECK(io.printBool(true));
    CHECK(io.printBool(false));
    CHECK(io.printChar(HIGH_BYTE));
    CHECK(io.printStr(std::string_view{"s\0x", 3}));
    CHECK(io.printStr({}));
    CHECK(io.printEndl());
    CHECK(output.str() ==
          std::string("-9223372036854775808truefalse") + HIGH_BYTE + std::string("s\0x\n", 4));

    FailedStreamBuffer buffer;
    std::ostream failed_output(&buffer);
    failed_output.exceptions(std::ios::badbit);
    IoContext failed_io(input, failed_output);
    const auto printed = failed_io.printInt(1);
    CHECK(!printed && printed.error().code == ErrorCode::RunIoWrite);
    CHECK(!failed_io.printStr({}));

    std::istringstream bad_input("1");
    bad_input.setstate(std::ios::badbit);
    IoContext failed_input(bad_input, output);
    const auto read = failed_input.readInt();
    CHECK(!read && read.error().code == ErrorCode::RunIoFormat);

    std::istringstream bad_eof;
    bad_eof.setstate(std::ios::badbit | std::ios::eofbit);
    IoContext failed_at_eof(bad_eof, output);
    const auto interrupted = failed_at_eof.readChar();
    CHECK(!interrupted && interrupted.error().code == ErrorCode::RunIoFormat);
}

} // namespace

int main()
{
    kTestInterruptedInput();
    kTestPartialWriteAndNullInput();
    kTestFlushFailure();
    kTestIntegerInput();
    kTestCharactersAndOutput();
}
