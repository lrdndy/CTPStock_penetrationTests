#pragma once
#include <string>
namespace sopt {
// 尽量清除字符串缓冲;配置文件、操作系统环境和 SDK 内部副本不受此函数控制。
void eraseSecret(std::string& s);
struct Secrets {
    std::string password, auth;
    ~Secrets();
};
}
