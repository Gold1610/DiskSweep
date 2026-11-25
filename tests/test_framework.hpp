#pragma once

#include <concepts>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#define TEST_FRAMEWORK_READY 1

namespace disksweep_test {

struct AssertionAbort final : public std::exception {
    const char* what() const noexcept override { return "Assertion aborted"; }
};

struct TestCase {
    std::string suite;
    std::string name;
    std::function<void()> fn;
};

inline std::vector<TestCase>& test_registry() {
    static std::vector<TestCase> tests;
    return tests;
}

inline int& current_failures() {
    static int failures = 0;
    return failures;
}

struct TestRegistrar {
    TestRegistrar(std::string suite, std::string name, std::function<void()> fn) {
        test_registry().push_back(TestCase{std::move(suite), std::move(name), std::move(fn)});
    }
};

template <typename T>
struct is_standard_integer : std::false_type {};

template <> struct is_standard_integer<signed char> : std::true_type {};
template <> struct is_standard_integer<short> : std::true_type {};
template <> struct is_standard_integer<int> : std::true_type {};
template <> struct is_standard_integer<long> : std::true_type {};
template <> struct is_standard_integer<long long> : std::true_type {};
template <> struct is_standard_integer<unsigned char> : std::true_type {};
template <> struct is_standard_integer<unsigned short> : std::true_type {};
template <> struct is_standard_integer<unsigned int> : std::true_type {};
template <> struct is_standard_integer<unsigned long> : std::true_type {};
template <> struct is_standard_integer<unsigned long long> : std::true_type {};

template <typename T>
inline constexpr bool is_standard_integer_v = is_standard_integer<std::remove_cvref_t<T>>::value;

template <typename A, typename B>
inline bool compare_eq(const A& a, const B& b) {
    if constexpr (is_standard_integer_v<A> && is_standard_integer_v<B>) {
        return std::cmp_equal(a, b);
    } else {
        return a == b;
    }
}

template <typename A, typename B>
inline bool compare_gt(const A& a, const B& b) {
    if constexpr (is_standard_integer_v<A> && is_standard_integer_v<B>) {
        return std::cmp_greater(a, b);
    } else {
        return a > b;
    }
}

template <typename T>
inline std::string format_value(const T& value) {
    using Decayed = std::remove_cvref_t<T>;
    if constexpr (std::is_same_v<Decayed, bool>) {
        return value ? "true" : "false";
    } else if constexpr (std::is_enum_v<Decayed>) {
        using Underlying = std::underlying_type_t<Decayed>;
        return "<enum:" + std::to_string(static_cast<Underlying>(value)) + ">";
    } else if constexpr (std::is_same_v<Decayed, wchar_t>) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "L'\\x%X'", static_cast<unsigned int>(value));
        return std::string(buf);
    } else if constexpr (std::is_same_v<Decayed, std::wstring> || std::is_same_v<Decayed, std::wstring_view> ||
                         std::is_same_v<Decayed, const wchar_t*> || std::is_same_v<Decayed, wchar_t*>) {
        std::wstring_view ws(value);
        std::string out = "L\"";
        for (wchar_t ch : ws) {
            if (ch >= 0x20 && ch <= 0x7E) {
                out.push_back(static_cast<char>(ch));
            } else {
                char buf[16];
                std::snprintf(buf, sizeof(buf), "\\x%X", static_cast<unsigned int>(ch));
                out += buf;
            }
        }
        out.push_back('"');
        return out;
    } else if constexpr (requires(std::ostringstream& os, const Decayed& v) { os << v; }) {
        std::ostringstream os;
        os << value;
        return os.str();
    } else {
        return "<unprintable>";
    }
}

inline void record_failure(const char* file, int line, std::string_view message) {
    ++current_failures();
    std::cerr << "  [FAIL] " << file << ':' << line << ": " << message << '\n';
}

template <typename A, typename B>
inline void check_eq(const A& actual, const B& expected, const char* expr_a, const char* expr_b,
                     const char* file, int line, bool abort_on_fail) {
    if (!compare_eq(actual, expected)) {
        std::ostringstream os;
        os << "Expected " << expr_a << " == " << expr_b
           << " (actual: " << format_value(actual)
           << ", expected: " << format_value(expected) << ")";
        record_failure(file, line, os.str());
        if (abort_on_fail) {
            throw AssertionAbort{};
        }
    }
}

template <typename A, typename B>
inline void check_gt(const A& actual, const B& threshold, const char* expr_a, const char* expr_b,
                     const char* file, int line, bool abort_on_fail) {
    if (!compare_gt(actual, threshold)) {
        std::ostringstream os;
        os << "Expected " << expr_a << " > " << expr_b
           << " (actual: " << format_value(actual)
           << ", threshold: " << format_value(threshold) << ")";
        record_failure(file, line, os.str());
        if (abort_on_fail) {
            throw AssertionAbort{};
        }
    }
}

inline void check_bool(bool condition, bool expected, const char* expr,
                       const char* file, int line, bool abort_on_fail) {
    if (condition != expected) {
        std::ostringstream os;
        os << "Expected " << expr << " to be " << (expected ? "true" : "false");
        record_failure(file, line, os.str());
        if (abort_on_fail) {
            throw AssertionAbort{};
        }
    }
}

inline int run_all_tests() {
    const auto& tests = test_registry();
    std::size_t passed = 0;
    std::size_t failed = 0;

    std::cout << "Running " << tests.size() << " test(s)...\n";
    for (const auto& tc : tests) {
        current_failures() = 0;
        try {
            tc.fn();
        } catch (const AssertionAbort&) {
            // Failure already recorded.
        } catch (const std::exception& ex) {
            record_failure(__FILE__, __LINE__, std::string("Unhandled exception: ") + ex.what());
        } catch (...) {
            record_failure(__FILE__, __LINE__, "Unhandled unknown exception");
        }

        if (current_failures() == 0) {
            ++passed;
            std::cout << "[PASS] " << tc.suite << "." << tc.name << '\n';
        } else {
            ++failed;
            std::cout << "[FAIL] " << tc.suite << "." << tc.name
                      << " (" << current_failures() << " assertion(s) failed)\n";
        }
    }

    std::cout << "Summary: " << passed << "/" << tests.size() << " passed";
    if (failed > 0) {
        std::cout << ", " << failed << " failed";
    }
    std::cout << '\n';

    return failed == 0 ? 0 : 1;
}

}  // namespace disksweep_test

#define DISKSWEEP_TEST_CONCAT_IMPL(a, b) a##b
#define DISKSWEEP_TEST_CONCAT(a, b) DISKSWEEP_TEST_CONCAT_IMPL(a, b)

#define TEST(SuiteName, TestName)                                                                  \
    static void DISKSWEEP_TEST_CONCAT(test_fn_, __LINE__)();                                       \
    static ::disksweep_test::TestRegistrar DISKSWEEP_TEST_CONCAT(test_reg_, __LINE__)(             \
        #SuiteName, #TestName, &DISKSWEEP_TEST_CONCAT(test_fn_, __LINE__));                        \
    static void DISKSWEEP_TEST_CONCAT(test_fn_, __LINE__)()

#define EXPECT_EQ(a, b)                                                                            \
    ::disksweep_test::check_eq((a), (b), #a, #b, __FILE__, __LINE__, false)

#define ASSERT_EQ(a, b)                                                                            \
    ::disksweep_test::check_eq((a), (b), #a, #b, __FILE__, __LINE__, true)

#define EXPECT_GT(a, b)                                                                            \
    ::disksweep_test::check_gt((a), (b), #a, #b, __FILE__, __LINE__, false)

#define EXPECT_TRUE(cond)                                                                          \
    ::disksweep_test::check_bool(static_cast<bool>(cond), true, #cond, __FILE__, __LINE__, false)

#define ASSERT_TRUE(cond)                                                                          \
    ::disksweep_test::check_bool(static_cast<bool>(cond), true, #cond, __FILE__, __LINE__, true)

#define EXPECT_FALSE(cond)                                                                         \
    ::disksweep_test::check_bool(static_cast<bool>(cond), false, #cond, __FILE__, __LINE__, false)

#define ASSERT_FALSE(cond)                                                                         \
    ::disksweep_test::check_bool(static_cast<bool>(cond), false, #cond, __FILE__, __LINE__, true)
