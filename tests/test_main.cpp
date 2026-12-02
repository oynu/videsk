#include "test_framework.hpp"
#include "common/win_headers.hpp"

int main() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET);

    int passed = 0;
    int failed = 0;
    for (const auto& tc : videsk::test::Registry()) {
        try {
            tc.fn();
            std::cout << "[PASS] " << tc.name << "\n";
            ++passed;
        } catch (const std::exception& ex) {
            std::cerr << "[FAIL] " << tc.name << " -> " << ex.what() << "\n";
            ++failed;
        }
    }

    std::cout << "\nSummary: " << passed << " passed, " << failed << " failed\n";
    MFShutdown();
    CoUninitialize();
    return failed == 0 ? 0 : 1;
}
