#include "core/Config.h"
#include "core/Text.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
namespace sopt {
namespace {
std::string label(const std::string& section, const std::string& key) {
    return "[" + section + "] " + key;
}
void needDigits(const std::string& value, const char* description, std::size_t maximum) {
    if (value.empty() || value.size() > maximum ||
        !std::all_of(value.begin(), value.end(), [](unsigned char c) { return c >= '0' && c <= '9'; }))
        throw std::runtime_error(std::string(description) + " must contain 1 to " + std::to_string(maximum) + " digits");
}
void needToken(const std::string& value, const char* description, std::size_t maximum) {
    if (value.empty() || value.size() > maximum ||
        !std::all_of(value.begin(), value.end(), [](unsigned char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        }))
        throw std::runtime_error(std::string(description) + " is invalid");
}
void needTcpFront(const std::string& value, const char* description) {
    constexpr auto prefix = "tcp://";
    if (value.rfind(prefix, 0) != 0) throw std::runtime_error(std::string(description) + " must use tcp://");
    const auto hostBegin = std::char_traits<char>::length(prefix);
    const auto colon = value.find_last_of(':');
    if (colon == std::string::npos || colon <= hostBegin || colon + 1 == value.size())
        throw std::runtime_error(std::string(description) + " must include host and port");
    const auto host = value.substr(hostBegin, colon - hostBegin);
    if (host == "localhost" || host == "0.0.0.0" || host.rfind("127.", 0) == 0 || host == "[::1]")
        throw std::runtime_error(std::string(description) + " must not be a local endpoint");
    int port = 0;
    const auto portText = value.substr(colon + 1);
    const auto parsed = std::from_chars(portText.data(), portText.data() + portText.size(), port);
    if (parsed.ec != std::errc() || parsed.ptr != portText.data() + portText.size() || port < 1 || port > 65535)
        throw std::runtime_error(std::string(description) + " has an invalid port");
}
} // namespace

void Config::load(const std::string& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("Cannot read configuration file: " + path);
    std::map<std::string, std::map<std::string, std::string>> parsed;
    std::string section;
    std::string line;
    std::size_t number = 0;
    while (std::getline(stream, line)) {
        ++number;
        if (number == 1 && line.compare(0, 3, "\xEF\xBB\xBF") == 0) line.erase(0, 3);
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        auto bad = [&] { throw std::runtime_error("Invalid configuration syntax in " + path + " at line " + std::to_string(number)); };
        if (line[0] == '[') {
            if (line.back() != ']') bad();
            section = trim(line.substr(1, line.size() - 2));
            if (section.empty() || section.find_first_of("[]=\r\n") != std::string::npos) bad();
            continue;
        }
        const auto equal = line.find('=');
        if (section.empty() || equal == std::string::npos) bad();
        const auto key = trim(line.substr(0, equal));
        const auto value = trim(line.substr(equal + 1));
        if (key.empty() || key.find_first_of(" \t[]=\r\n") != std::string::npos) bad();
        if (!parsed[section].emplace(key, value).second)
            throw std::runtime_error("Duplicate configuration key " + label(section, key) + " in " + path + " at line " + std::to_string(number));
    }
    if (stream.bad()) throw std::runtime_error("Error reading configuration file: " + path);
    for (auto& [sectionName, entries] : parsed)
        for (auto& [key, value] : entries) values_[sectionName][key] = std::move(value);
}

const std::string* Config::findValue(const std::string& section, const std::string& key) const {
    const auto sectionIt = values_.find(section);
    if (sectionIt == values_.end()) return nullptr;
    const auto keyIt = sectionIt->second.find(key);
    return keyIt == sectionIt->second.end() ? nullptr : &keyIt->second;
}
std::string Config::get(const std::string& section, const std::string& key, const std::string& fallback) const {
    const auto value = findValue(section, key);
    return value ? *value : fallback;
}
std::string Config::require(const std::string& section, const std::string& key) const {
    auto value = get(section, key);
    if (value.empty()) throw std::runtime_error("Missing required configuration " + label(section, key));
    return value;
}
int Config::getInt(const std::string& section, const std::string& key, int fallback) const {
    const auto found = findValue(section, key);
    if (!found) return fallback;
    const auto& value = *found;
    if (value.empty()) return fallback;   // 空值按未配置处理(如 [risk] 留空)
    int result = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    if (parsed.ec != std::errc() || parsed.ptr != value.data() + value.size())
        throw std::runtime_error("Invalid integer setting " + label(section, key));
    return result;
}
double Config::getDouble(const std::string& section, const std::string& key, double fallback) const {
    const auto found = findValue(section, key);
    if (!found) return fallback;
    const auto& value = *found;
    std::size_t consumed = 0;
    double result = 0;
    try { result = std::stod(value, &consumed); }
    catch (...) { throw std::runtime_error("Invalid numeric setting " + label(section, key)); }
    if (consumed != value.size() || !std::isfinite(result))
        throw std::runtime_error("Invalid finite numeric setting " + label(section, key));
    return result;
}
bool Config::getBool(const std::string& section, const std::string& key, bool fallback) const {
    const auto found = findValue(section, key);
    if (!found) return fallback;
    auto value = *found;
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (value == "true" || value == "1" || value == "yes") return true;
    if (value == "false" || value == "0" || value == "no") return false;
    throw std::runtime_error("Invalid boolean setting " + label(section, key));
}

void Config::validateSimulation() const {
    if (get("network", "environment", "simulation") != "simulation")
        throw std::runtime_error("[network] environment must be simulation for this evaluation tool.");
    const std::string brokerId = require("network", "broker_id");
    const std::string userId = require("network", "user_id");
    const std::string app = require("auth", "app_id");
    needDigits(brokerId, "broker_id", 10);
    needDigits(userId, "user_id", 15);
    needToken(app, "app_id", 32);
    const std::string trader = require("network", "trader_front");
    const std::string md = require("network", "md_front");
    needTcpFront(trader, "trader_front");
    needTcpFront(md, "md_front");
    // BrokerID 白名单:1000 评测前置 / 8888 看穿仿真前置。
    const bool evalOk = brokerId == "1000" && trader == "tcp://101.226.254.157:32205" && md == "tcp://101.226.254.157:32213";
    // 8888 次席仿真前置端口由海通分阶段下发(交易 42207 或 61205;行情 42313 或 61213),IP 限电信/联通两线。
    auto penHost = [](const std::string& v) {
        return v.rfind("tcp://101.230.76.65:", 0) == 0 || v.rfind("tcp://58.246.233.226:", 0) == 0;
    };
    auto penTraderPort = [](const std::string& v) {
        return v.find(":42207") != std::string::npos || v.find(":61205") != std::string::npos;
    };
    auto penMdPort = [](const std::string& v) {
        return v.find(":42313") != std::string::npos || v.find(":61213") != std::string::npos;
    };
    const bool penOk = brokerId == "8888" && penHost(trader) && penTraderPort(trader) &&
                       penHost(md) && penMdPort(md);
    if (!evalOk && !penOk)
        throw std::runtime_error("This project permits only the supplied evaluation fronts (BrokerID 1000) and penetration-simulation fronts (BrokerID 8888).");
    const int daily = getInt("risk", "daily_max_order_count", 0);
    const int perSecond = getInt("risk", "per_second_max_order_count", 0);
    if (daily != 0 && (daily < 1 || daily > 999999999))
        throw std::runtime_error("daily_max_order_count must be 1..999999999 or left empty.");
    if (perSecond != 0 && (perSecond < 1 || perSecond > 999999999))
        throw std::runtime_error("per_second_max_order_count must be 1..999999999 or left empty.");
}

Credentials Config::credentials() const {
    Credentials result;
    result.password = get("auth", "password");
    result.authCode = get("auth", "auth_code");
    if (const char* v = std::getenv("CTP_PASSWORD"); v && *v) result.password = v;
    if (const char* v = std::getenv("CTP_AUTH_CODE"); v && *v) result.authCode = v;
    return result;
}

std::string Config::broker() const { return require("network", "broker_id"); }
std::string Config::user() const { return require("network", "user_id"); }
std::string Config::investor() const {
    auto v = get("network", "investor_id");
    return v.empty() ? user() : v;
}
std::string Config::appId() const { return require("auth", "app_id"); }
std::string Config::traderFront() const { return require("network", "trader_front"); }
std::string Config::mdFront() const { return require("network", "md_front"); }
int Config::dailyMaxOrderCount() const { return getInt("risk", "daily_max_order_count", 0); }
int Config::perSecondMaxOrderCount() const { return getInt("risk", "per_second_max_order_count", 0); }
bool Config::enableOrders() const { return getBool("safety", "enable_orders", false); }
int Config::timeoutSeconds() const { return getInt("runtime", "timeout_seconds", 30); }
}
