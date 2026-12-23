#include "core/Secrets.h"
#include <string>
namespace sopt {
void eraseSecret(std::string& s) {
    volatile char* p = s.empty() ? nullptr : &s[0];
    for (std::size_t i = 0; i < s.size(); ++i) p[i] = 0;
    s.clear();
}
Secrets::~Secrets() { eraseSecret(password); eraseSecret(auth); }
}
