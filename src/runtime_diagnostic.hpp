#ifndef EYEVM_RUNTIME_DIAGNOSTIC_HPP
#define EYEVM_RUNTIME_DIAGNOSTIC_HPP

#include "interpreter.hpp"

#include <format>
#include <new>
#include <utility>

// A diagnostic allocation must not change the error already identified.
template <typename... Args>
RuntimeError kRuntimeError(const ErrorCode code, const std::format_string<Args...> message,
                           Args&&... args) noexcept
{
    try {
        return {code, std::format(message, std::forward<Args>(args)...)};
    } catch (const std::bad_alloc&) {
        return {code, {}};
    }
}

#endif
