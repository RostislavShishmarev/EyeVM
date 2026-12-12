#ifndef EYEVM_CLI_OUTPUT_HPP
#define EYEVM_CLI_OUTPUT_HPP

#include <cstdio>
#include <iostream>

#include "errors.hpp"

namespace cli_output {

// Informational commands succeed only when their complete output is delivered.
template <typename Writer>
int write(const char* tool, Writer writer) {
    try {
        writer(std::cout);
        std::cout.flush();
        if (std::cout) {
            return 0;
        }
    } catch (const std::ios_base::failure&) {
        // Streams with exceptions enabled report the same output error.
    }
    const auto name = kErrorName(ErrorCode::RunIoWrite);
    std::fprintf(stderr, "%s: %.*s (%u)\n  message: output stream write or flush failed\n",
                 tool, static_cast<int>(name.size()), name.data(),
                 static_cast<unsigned>(ErrorCode::RunIoWrite));
    return 1;
}

} // namespace cli_output

#endif
