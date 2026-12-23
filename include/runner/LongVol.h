#pragma once
#include <functional>
#include <string>
#include "core/Config.h"
#include "core/CtpSession.h"
#include "core/Secrets.h"
namespace sopt {
namespace long_vol {
constexpr const char* version = "v0.1.1";
struct Settings {
    std::string exchange = "SSE", call, put;
    double callPrice = 0, putPrice = 0;
    int timeout = 60, fillWait = 10;
    bool send = false, help = false;
};
double decimalPrice(const std::string& raw);
// 运行买入跨式:查询合约→配对校验→解析两腿价格(手动或对手价)→实发或演练。
int run(const Settings& s, const Config& c, const Secrets& secret, CtpSession& session,
        const std::function<void(const std::string&)>& log);
}
}
