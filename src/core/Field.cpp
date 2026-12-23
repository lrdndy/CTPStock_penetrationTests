#include "core/Field.h"
#include "core/Text.h"
namespace sopt {
std::string nextOrderRef(const ctp_sopt::CThostFtdcRspUserLoginField& login) {
    const std::string current = trim(textField(login.MaxOrderRef));
    unsigned long long value = 0;
    if (!current.empty()) {
        if (current.find_first_not_of("0123456789") != std::string::npos)
            throw std::runtime_error("Login MaxOrderRef is not numeric; live order test stopped.");
        try { value = std::stoull(current); }
        catch (...) { throw std::runtime_error("Login MaxOrderRef is invalid; live order test stopped."); }
    }
    if (value >= 999999999999ULL)
        throw std::runtime_error("Login MaxOrderRef has no safe room for the next order reference.");
    return std::to_string(value + 1);
}
}
