#include "core/Sdk.h"
#include "core/Field.h"
#include "ThostFtdcUserApiDataType.h"
#ifdef _WIN32
#include <windows.h>
#endif
namespace sopt {
std::string sdkText(std::string raw) {
#ifdef _WIN32
    if (raw.empty()) return raw;
    const int wideChars = MultiByteToWideChar(936, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
    if (wideChars > 0) {
        std::wstring wide(wideChars, L'\0');
        MultiByteToWideChar(936, 0, raw.data(), static_cast<int>(raw.size()), wide.data(), wideChars);
        const int utf8Bytes = WideCharToMultiByte(CP_UTF8, 0, wide.data(), wideChars, nullptr, 0, nullptr, nullptr);
        if (utf8Bytes > 0) {
            std::string utf8(utf8Bytes, '\0');
            WideCharToMultiByte(CP_UTF8, 0, wide.data(), wideChars, utf8.data(), utf8Bytes, nullptr, nullptr);
            return utf8;
        }
    }
#endif
    return raw;
}
std::string sdkMessage(const ctp_sopt::CThostFtdcRspInfoField& info) {
    return sdkText(textField(info.ErrorMsg));
}
const char* orderSubmitStatusName(char status) {
    switch (status) {
    case THOST_FTDC_OSS_InsertSubmitted: return "INSERT_SUBMITTED";
    case THOST_FTDC_OSS_CancelSubmitted: return "CANCEL_SUBMITTED";
    case THOST_FTDC_OSS_ModifySubmitted: return "MODIFY_SUBMITTED";
    case THOST_FTDC_OSS_Accepted: return "ACCEPTED";
    case THOST_FTDC_OSS_InsertRejected: return "INSERT_REJECTED";
    case THOST_FTDC_OSS_CancelRejected: return "CANCEL_REJECTED";
    case THOST_FTDC_OSS_ModifyRejected: return "MODIFY_REJECTED";
    default: return "UNKNOWN_CODE";
    }
}
const char* orderStatusName(char status) {
    switch (status) {
    case THOST_FTDC_OST_AllTraded: return "ALL_TRADED";
    case THOST_FTDC_OST_PartTradedQueueing: return "PART_TRADED_QUEUEING";
    case THOST_FTDC_OST_PartTradedNotQueueing: return "PART_TRADED_NOT_QUEUEING";
    case THOST_FTDC_OST_NoTradeQueueing: return "NO_TRADE_QUEUEING";
    case THOST_FTDC_OST_NoTradeNotQueueing: return "NO_TRADE_NOT_QUEUEING";
    case THOST_FTDC_OST_Canceled: return "CANCELED";
    case THOST_FTDC_OST_Unknown: return "UNKNOWN";
    case THOST_FTDC_OST_NotTouched: return "NOT_TOUCHED";
    case THOST_FTDC_OST_Touched: return "TOUCHED";
    default: return "UNKNOWN_CODE";
    }
}
}
