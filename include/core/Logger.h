#pragma once
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include "core/Secrets.h"
namespace sopt {
class Logger {
    std::ofstream file_;
    const Secrets& secret_;
    std::mutex mutex_;
public:
    Logger(const std::filesystem::path& path, const Secrets& secret);
    void write(const std::string& message);
};
// 凭据优先级:非空本地配置 > 环境变量 > 隐藏输入提示。
std::string getSecret(const std::string& configured, const char* envName, const char* prompt);
// 非交互版:非空本地配置 > 环境变量;缺失直接报错,不提示输入。
std::string nonInteractiveSecret(const std::string& configured, const char* envName);
}
