#include "core/Text.h"
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
namespace sopt {
std::string trim(std::string s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? "" : s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}
std::tm localTime(std::time_t t) {
    std::tm out{};
#ifdef _WIN32
    localtime_s(&out, &t);
#else
    localtime_r(&t, &out);
#endif
    return out;
}
std::string timestamp(bool filename) {
    const auto now = std::chrono::system_clock::now();
    const auto t = std::chrono::system_clock::to_time_t(now);
    const auto tm = localTime(t);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    std::ostringstream out;
    out << std::put_time(&tm, filename ? "%Y%m%d_%H%M%S" : "%Y-%m-%d %H:%M:%S")
        << (filename ? "_" : ".") << std::setfill('0') << std::setw(3) << ms;
    if (!filename) out << " LOCAL";
    return out.str();
}
std::string clean(std::string s, const Secrets& secret) {
    for (const auto* value : {&secret.password, &secret.auth}) {
        if (value->empty()) continue;
        std::size_t pos = 0;
        while ((pos = s.find(*value, pos)) != std::string::npos) {
            s.replace(pos, value->size(), "[REDACTED]"); pos += 10;
        }
    }
    for (char& ch : s) if (static_cast<unsigned char>(ch) < 32 || ch == 127) ch = ' ';
    return s;
}
bool validTradingDay(const std::string& value) {
    return value.size() == 8 && value.find_first_not_of("0123456789") == std::string::npos;
}
std::string localCalendarDay() {
    std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    std::ostringstream out;
    out << std::put_time(&local, "%Y%m%d");
    return out.str();
}
}
