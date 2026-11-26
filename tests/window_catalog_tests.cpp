#include "gesture/agent/window_catalog.hpp"

#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

class TestFailure final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            throw TestFailure(std::string("check failed: ") + #condition + \
                " at " + __FILE__ + ":" + std::to_string(__LINE__)); \
        } \
    } while (false)

gesture::agent::WindowRecord window(
    std::uintptr_t handle,
    std::wstring identity,
    bool foreground,
    bool maximized,
    bool fullscreen = false) {

    gesture::agent::WindowRecord result{};
    result.hwnd = reinterpret_cast<HWND>(handle);
    result.processId = static_cast<std::uint32_t>(handle);
    result.appIdentity = std::move(identity);
    result.executablePath = result.appIdentity;
    result.monitor = reinterpret_cast<HMONITOR>(1);
    result.frameBounds = RECT{0, 0, 1920, 1080};
    result.foreground = foreground;
    result.maximized = maximized;
    result.fullscreen = fullscreen;
    return result;
}

gesture::agent::WindowCatalogSnapshot snapshot(
    std::vector<gesture::agent::WindowRecord> windows) {

    gesture::agent::WindowCatalogSnapshot result{};
    result.targetMonitor = reinterpret_cast<HMONITOR>(1);
    result.targetMonitorBounds = RECT{0, 0, 1920, 1080};
    result.targetMonitorWorkArea = RECT{0, 0, 1920, 1040};
    result.windows = std::move(windows);
    return result;
}

void testOnlyMaximizedOrFullscreenWindowsBecomePages() {
    const auto catalog = snapshot({
        window(1, L"editor", true, false),
        window(2, L"browser", false, true),
        window(3, L"terminal", false, false, true),
    });
    const auto pages = gesture::agent::buildAppPages(catalog);
    CHECK(pages.size() == 2);
    CHECK(pages[0].appIdentity == L"browser");
    CHECK(pages[1].appIdentity == L"terminal");
}

void testOnePagePerAppAndForegroundRepresentativeWins() {
    auto first = window(10, L"editor", false, true);
    auto second = window(11, L"editor", true, true);
    const auto catalog = snapshot({first, second, window(12, L"browser", false, false)});
    const auto pages = gesture::agent::buildAppPages(catalog);
    CHECK(pages.size() == 1);
    CHECK(pages[0].representative.hwnd == second.hwnd);
    CHECK(gesture::agent::findForegroundPageIndex(pages, second.hwnd) == 0);
}

void testPreferredOrderIsStableAndNewAppsAppend() {
    const auto catalog = snapshot({
        window(20, L"browser", false, true),
        window(21, L"editor", true, true),
        window(22, L"terminal", false, false, true),
    });
    const auto pages = gesture::agent::buildAppPages(
        catalog,
        {L"terminal", L"editor"});
    CHECK(pages.size() == 3);
    CHECK(pages[0].appIdentity == L"terminal");
    CHECK(pages[1].appIdentity == L"editor");
    CHECK(pages[2].appIdentity == L"browser");
}

void testOrdinaryForegroundHasNoPageIndex() {
    const auto catalog = snapshot({
        window(30, L"browser", false, true),
        window(31, L"editor", true, false),
    });
    const auto pages = gesture::agent::buildAppPages(catalog);
    CHECK(pages.size() == 1);
    CHECK(!gesture::agent::findForegroundPageIndex(
        pages,
        reinterpret_cast<HWND>(31)).has_value());
}

struct TestCase {
    const char* name;
    void (*body)();
};

} // namespace

int main() {
    const TestCase tests[] = {
        {"only maximized/fullscreen windows become pages", testOnlyMaximizedOrFullscreenWindowsBecomePages},
        {"one page per app and foreground representative", testOnePagePerAppAndForegroundRepresentativeWins},
        {"preferred order is stable and new apps append", testPreferredOrderIsStableAndNewAppsAppend},
        {"ordinary foreground has no page index", testOrdinaryForegroundHasNoPageIndex},
    };

    std::size_t passed = 0;
    for (const auto& test : tests) {
        try {
            test.body();
            ++passed;
            std::cout << "[PASS] " << test.name << '\n';
        } catch (const std::exception& error) {
            std::cerr << "[FAIL] " << test.name << ": " << error.what() << '\n';
        }
    }
    std::cout << passed << "/" << std::size(tests) << " tests passed\n";
    return passed == std::size(tests) ? 0 : 1;
}

