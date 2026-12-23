#pragma once
#include <map>
#include <string>
namespace sopt {
struct Credentials {
    std::string password;
    std::string authCode;
};

class Config {
public:
    // 后 load 的文件按 (section,key) 覆盖先 load 的文件;同一文件内重复键抛异常。
    void load(const std::string& path);
    std::string get(const std::string& section, const std::string& key, const std::string& fallback = "") const;
    std::string require(const std::string& section, const std::string& key) const;
    int getInt(const std::string& section, const std::string& key, int fallback) const;
    double getDouble(const std::string& section, const std::string& key, double fallback) const;
    bool getBool(const std::string& section, const std::string& key, bool fallback) const;
    // 校验评测/看穿仿真前置与 BrokerID 白名单;只读命令与实发命令都在连接前调用。
    void validateSimulation() const;
    // 凭据:非空本地配置优先,其次 CTP_PASSWORD / CTP_AUTH_CODE 环境变量;缺失返回空串。
    Credentials credentials() const;

    // 类型化访问器
    std::string broker() const;
    std::string user() const;
    std::string investor() const;
    std::string appId() const;
    std::string traderFront() const;
    std::string mdFront() const;
    int dailyMaxOrderCount() const;
    int perSecondMaxOrderCount() const;
    bool enableOrders() const;
    int timeoutSeconds() const;
private:
    const std::string* findValue(const std::string& section, const std::string& key) const;
    std::map<std::string, std::map<std::string, std::string>> values_;
};
}
