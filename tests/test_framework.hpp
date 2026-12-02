#pragma once
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace videsk::test {

struct TestCase {
    std::string name;
    void (*fn)();
};

inline std::vector<TestCase>& Registry() {
    static std::vector<TestCase> r;
    return r;
}

struct Registrar {
    Registrar(const char* name, void (*fn)()) {
        Registry().push_back({name, fn});
    }
};

inline void Fail(const char* file, int line, const std::string& msg) {
    std::ostringstream oss;
    oss << file << ":" << line << ": " << msg;
    throw std::runtime_error(oss.str());
}

} // namespace videsk::test

#define TEST_CASE(name) \
    static void test_fn_##name(); \
    static ::videsk::test::Registrar test_reg_##name(#name, &test_fn_##name); \
    static void test_fn_##name()

#define ASSERT_TRUE(cond) \
    do { if (!(cond)) ::videsk::test::Fail(__FILE__, __LINE__, "ASSERT_TRUE failed: " #cond); } while (0)

#define ASSERT_FALSE(cond) \
    do { if ((cond)) ::videsk::test::Fail(__FILE__, __LINE__, "ASSERT_FALSE failed: " #cond); } while (0)

#define ASSERT_EQ(a, b) \
    do { if (!((a) == (b))) ::videsk::test::Fail(__FILE__, __LINE__, "ASSERT_EQ failed: " #a " == " #b); } while (0)

#define ASSERT_NEAR(a, b, eps) \
    do { \
        auto _va = (a); auto _vb = (b); \
        if (std::abs(_va - _vb) > (eps)) \
            ::videsk::test::Fail(__FILE__, __LINE__, "ASSERT_NEAR failed: " #a " ~= " #b); \
    } while (0)
