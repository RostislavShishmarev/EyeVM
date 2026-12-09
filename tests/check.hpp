#ifndef EYEVM_TEST_CHECK_HPP
#define EYEVM_TEST_CHECK_HPP

#include <cstdlib>
#include <iostream>

#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            std::cerr << __FILE__ << ':' << __LINE__ << ": " #condition << '\n';                             \
            std::exit(EXIT_FAILURE);                                                                         \
        }                                                                                                    \
    } while (false)

#define CHECK_SEEDED(condition, seed, iteration)                                                             \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            std::cerr << __FILE__ << ':' << __LINE__ << ": " #condition << " seed=" << (seed)                \
                      << " case=" << (iteration) << '\n';                                                    \
            std::exit(EXIT_FAILURE);                                                                         \
        }                                                                                                    \
    } while (false)

#endif
