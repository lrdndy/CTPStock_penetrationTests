#pragma once
#include <string>
#include "ThostFtdcUserApiStruct.h"
namespace sopt {
// SDK 本地语言文本为 GBK/CP936;统一转为 UTF-8 后再显示和写日志。
std::string sdkText(std::string raw);
std::string sdkMessage(const ctp_sopt::CThostFtdcRspInfoField& info);
const char* orderSubmitStatusName(char status);
const char* orderStatusName(char status);
}
