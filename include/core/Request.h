#pragma once
#include <string>
#include "ThostFtdcUserApiStruct.h"
#include "core/Config.h"
#include "core/Secrets.h"
namespace sopt {
// 登录请求:不手填 IP/MAC,不伪造终端信息。
ctp_sopt::CThostFtdcReqUserLoginField loginRequest(const Config& c, const Secrets& s);
// 单张 GFD 限价报单(volume=1)。exchange/direction/offset 由 o 指定。
ctp_sopt::CThostFtdcInputOrderField basicOrderRequest(const Config& c, const std::string& instrument,
                                                      const std::string& exchange, const std::string& direction,
                                                      const std::string& offset, double price, const std::string& orderRef);
// 撤单请求。
ctp_sopt::CThostFtdcInputOrderActionField basicCancelRequest(const Config& c, const std::string& instrument,
                                                             const std::string& exchange, const ctp_sopt::CThostFtdcOrderField& order,
                                                             const std::string& expectedOrderRef);
// 认证请求。
ctp_sopt::CThostFtdcReqAuthenticateField authenticateRequest(const Config& c, const Secrets& s);
}
