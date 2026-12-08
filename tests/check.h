#pragma once

#include <cmath>
#include <sstream>
#include <string>
#include <vector>

// A minimal test harness: TEST(name) { ... } registers a test, the CHECK
// macros record failures and let the test carry on.
namespace testing {

struct Case {
    const char* name;
    void (*run)();
};

std::vector<Case>& cases();
void fail(const char* file, int line, const std::string& message);

struct Registrar {
    Registrar(const char* name, void (*run)()) { cases().push_back({name, run}); }
};

// Values as a stream can print them: char32_t has no stream output.
template <class T>
const T& printable(const T& value) { return value; }
inline unsigned long printable(char32_t value) { return value; }

}  // namespace testing

#define TEST(name)                                                  \
    static void test_##name();                                      \
    static testing::Registrar registrar_##name(#name, test_##name); \
    static void test_##name()

#define CHECK(condition)                                                              \
    do {                                                                              \
        if (!(condition)) testing::fail(__FILE__, __LINE__, "CHECK(" #condition ")"); \
    } while (0)

#define CHECK_EQ(a, b)                                                                \
    do {                                                                              \
        /* Copies: an operand may be a piece of a temporary that is gone by the next line. */ \
        const auto check_a = (a);                                                     \
        const auto check_b = (b);                                                     \
        if (!(check_a == check_b)) {                                                  \
            std::ostringstream check_os;                                              \
            check_os << "CHECK_EQ(" #a ", " #b "): " << testing::printable(check_a)    \
                     << " != " << testing::printable(check_b);                        \
            testing::fail(__FILE__, __LINE__, check_os.str());                        \
        }                                                                             \
    } while (0)

#define CHECK_NEAR(a, b, tolerance)                                                                   \
    do {                                                                                              \
        const double check_a = (a), check_b = (b);                                                    \
        if (!(std::fabs(check_a - check_b) <= (tolerance))) {                                         \
            std::ostringstream check_os;                                                              \
            check_os << "CHECK_NEAR(" #a ", " #b "): " << check_a << " is not within " << (tolerance) \
                     << " of " << check_b;                                                            \
            testing::fail(__FILE__, __LINE__, check_os.str());                                        \
        }                                                                                             \
    } while (0)

// Passes when the expression throws the given exception type.
#define CHECK_THROWS(expression, exception)                                                    \
    do {                                                                                       \
        bool check_thrown = false;                                                             \
        try {                                                                                  \
            (void)(expression);                                                                \
        } catch (const exception&) {                                                           \
            check_thrown = true;                                                               \
        }                                                                                      \
        if (!check_thrown) testing::fail(__FILE__, __LINE__, "CHECK_THROWS(" #expression ")"); \
    } while (0)
