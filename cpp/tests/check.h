// The test programs use no test framework: CHECK prints the line of a
// check that fails, and `test_result` is what `main` returns.
#pragma once

#include <iostream>

inline int failed_checks = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            ++failed_checks;                                                      \
            std::cerr << __FILE__ << ":" << __LINE__ << ": " #condition "\n";      \
        }                                                                         \
    } while (false)

// 0 when every check held, else 1 (with the number of checks that failed).
inline int test_result(const char* name) {
    if (failed_checks != 0) {
        std::cerr << failed_checks << " checks failed\n";
        return 1;
    }
    std::cout << "all " << name << " passed\n";
    return 0;
}
