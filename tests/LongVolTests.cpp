// 离线价格解析测试:decimalPrice 的合法/非法输入。
#include "runner/LongVol.h"
#include <functional>
#include <iostream>
#include <stdexcept>

static int failures = 0;
static void check(bool ok, const char* name) {
    if (ok) std::cout << "PASS " << name << "\n";
    else { std::cout << "FAIL " << name << "\n"; ++failures; }
}
static bool throws(const std::function<void()>& f) {
    try { f(); return false; } catch (const std::exception&) { return true; }
}

int main() {
    using namespace sopt::long_vol;
    check(decimalPrice("0.0427") == 0.0427, "decimal valid");
    check(decimalPrice("1") == 1.0, "decimal integer");
    check(throws([] { decimalPrice("0.0427abc"); }), "decimal rejects letters");
    check(throws([] { decimalPrice(""); }), "decimal rejects empty");
    check(throws([] { decimalPrice("-1.5"); }), "decimal rejects negative");
    check(throws([] { decimalPrice("1.2.3"); }), "decimal rejects two dots");

    std::cout << (failures == 0 ? "ALL PASS\n" : "FAILURES\n");
    return failures == 0 ? 0 : 1;
}
