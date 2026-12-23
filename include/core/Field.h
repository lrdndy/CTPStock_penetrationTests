#pragma once
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <string>
#include "ThostFtdcUserApiStruct.h"
namespace sopt {
// 超长输入必须报错,不能静默截断密码、账号或 AppID。
template <std::size_t N> void field(char (&out)[N], const std::string& in, const char* name) {
    if (in.empty() || in.size() >= N || in.find_first_of("\r\n\t") != std::string::npos || in.find('\0') != std::string::npos)
        throw std::runtime_error(std::string("Invalid or overlong field: ") + name);
    std::memset(out, 0, N);
    std::memcpy(out, in.data(), in.size());
}
template <std::size_t N> std::string textField(const char (&value)[N]) {
    return std::string(value, std::find(value, value + N, '\0'));
}
std::string nextOrderRef(const ctp_sopt::CThostFtdcRspUserLoginField& login);
}
