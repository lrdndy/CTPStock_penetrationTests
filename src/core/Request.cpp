#include "core/Request.h"
#include "core/Field.h"
#include "ThostFtdcUserApiDataType.h"
namespace sopt {
ctp_sopt::CThostFtdcReqUserLoginField loginRequest(const Config& c, const Secrets& s) {
    ctp_sopt::CThostFtdcReqUserLoginField request{};
    field(request.BrokerID, c.broker(), "broker_id"); field(request.UserID, c.user(), "user_id");
    field(request.Password, s.password, "password");
    return request;
}
ctp_sopt::CThostFtdcReqAuthenticateField authenticateRequest(const Config& c, const Secrets& s) {
    ctp_sopt::CThostFtdcReqAuthenticateField auth{};
    field(auth.BrokerID, c.broker(), "broker_id"); field(auth.UserID, c.user(), "user_id");
    field(auth.AppID, c.appId(), "app_id"); field(auth.AuthCode, s.auth, "auth_code");
    return auth;
}
ctp_sopt::CThostFtdcInputOrderField basicOrderRequest(const Config& c, const std::string& instrument,
                                                      const std::string& exchange, const std::string& direction,
                                                      const std::string& offset, double price, const std::string& orderRef) {
    ctp_sopt::CThostFtdcInputOrderField request{};
    field(request.BrokerID, c.broker(), "broker_id");
    field(request.InvestorID, c.investor(), "investor_id");
    field(request.UserID, c.user(), "user_id");
    field(request.InstrumentID, instrument, "instrument");
    field(request.ExchangeID, exchange, "exchange");
    field(request.OrderRef, orderRef, "order_ref");
    request.OrderPriceType = THOST_FTDC_OPT_LimitPrice;
    request.Direction = direction == "buy" ? THOST_FTDC_D_Buy : THOST_FTDC_D_Sell;
    request.CombOffsetFlag[0] = offset == "open" ? THOST_FTDC_OF_Open : THOST_FTDC_OF_Close;
    request.CombHedgeFlag[0] = THOST_FTDC_HF_Speculation;
    request.LimitPrice = price;
    request.VolumeTotalOriginal = 1;
    request.TimeCondition = THOST_FTDC_TC_GFD;
    request.VolumeCondition = THOST_FTDC_VC_AV;
    request.MinVolume = 1;
    request.ContingentCondition = THOST_FTDC_CC_Immediately;
    request.ForceCloseReason = THOST_FTDC_FCC_NotForceClose;
    request.IsAutoSuspend = 0;
    request.RequestID = 4;
    request.UserForceClose = 0;
    request.IsSwapOrder = 0;
    return request;
}
ctp_sopt::CThostFtdcInputOrderActionField basicCancelRequest(const Config& c, const std::string& instrument,
                                                             const std::string& exchange, const ctp_sopt::CThostFtdcOrderField& order,
                                                             const std::string& expectedOrderRef) {
    ctp_sopt::CThostFtdcInputOrderActionField action{};
    field(action.BrokerID, c.broker(), "broker_id");
    field(action.InvestorID, c.investor(), "investor_id");
    field(action.UserID, c.user(), "user_id");
    const std::string returnedInstrument = textField(order.InstrumentID);
    const std::string returnedExchange = textField(order.ExchangeID);
    const std::string returnedOrderRef = textField(order.OrderRef);
    field(action.InstrumentID, returnedInstrument.empty() ? instrument : returnedInstrument, "instrument");
    field(action.ExchangeID, returnedExchange.empty() ? exchange : returnedExchange, "exchange");
    field(action.OrderRef, returnedOrderRef.empty() ? expectedOrderRef : returnedOrderRef, "order_ref");
    const std::string orderSysId = textField(order.OrderSysID);
    if (!orderSysId.empty()) field(action.OrderSysID, orderSysId, "order_sys_id");
    action.FrontID = order.FrontID;
    action.SessionID = order.SessionID;
    action.OrderActionRef = 1;
    action.RequestID = 5;
    action.ActionFlag = THOST_FTDC_AF_Delete;
    return action;
}
}
