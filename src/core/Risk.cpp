#include "core/Risk.h"
#include "core/Text.h"
#include <algorithm>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif
namespace sopt {
namespace {
std::uint64_t orderUptimeMs() {
#ifdef _WIN32
    return static_cast<std::uint64_t>(GetTickCount64());
#else
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        Clock::now().time_since_epoch()).count());
#endif
}
unsigned long processIdNumber() {
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return static_cast<unsigned long>(getpid());
#endif
}
std::string safeFilePart(std::string value) {
    for (char& ch : value) {
        const bool safe = (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') ||
                          (ch >= 'a' && ch <= 'z') || ch == '-' || ch == '_';
        if (!safe) ch = '_';
    }
    return value.empty() ? "unknown" : value;
}
}

DailyOrderRiskDecision evaluateDailyOrderRisk(int configuredLimit, int submittedBefore,
                                              const std::string& tradingDay) {
    if (configuredLimit < 1 || submittedBefore < 0)
        throw std::runtime_error("Invalid daily order risk-control state.");
    DailyOrderRiskDecision result;
    result.allowed = submittedBefore < configuredLimit;
    result.configuredLimit = configuredLimit;
    result.submittedBefore = submittedBefore;
    result.submittedAfter = submittedBefore + (result.allowed ? 1 : 0);
    result.tradingDay = tradingDay;
    if (!result.allowed) result.blockedRule = "daily_max_order_count";
    return result;
}
DailyOrderRiskDecision evaluateOrderRisk(int dailyLimit, int dailyCount, int secondLimit,
                                         int secondCount, const std::string& tradingDay) {
    if (secondLimit < 1 || secondCount < 0)
        throw std::runtime_error("Invalid per-second order risk-control state.");
    auto result = evaluateDailyOrderRisk(dailyLimit, dailyCount, tradingDay);
    result.perSecondLimit = secondLimit;
    result.secondBefore = result.secondAfter = secondCount;
    if (result.allowed && secondCount >= secondLimit) {
        result.allowed = false;
        result.blockedRule = "per_second_max_order_count";
        result.submittedAfter = dailyCount;
    }
    if (result.allowed) ++result.secondAfter;
    result.peakPerSecond = result.secondAfter;
    return result;
}
std::filesystem::path dailyOrderStatePath(const std::string& broker, const std::string& user) {
    return std::filesystem::path("state") /
        ("daily_order_count_" + safeFilePart(broker) + "_" + safeFilePart(user) + ".ini");
}

struct DailyOrderCounter::Impl {
    struct StoredState {
        std::string tradingDay;
        int submittedCount = 0, peakPerSecond = 0;
        std::vector<std::uint64_t> recent;
        bool pending = false;
    };
    std::filesystem::path path;
    int configuredLimit, secondLimit;
    std::string broker, user;
#ifdef _WIN32
    HANDLE mutex = nullptr;
#endif

    StoredState readLocked() const {
        if (!std::filesystem::exists(path)) return {};
        std::ifstream input(path, std::ios::binary);
        if (!input) throw std::runtime_error("Daily order count state cannot be opened; order blocked.");
        StoredState state;
        bool sawDay = false, sawCount = false, sawRecent = false, sawPeak = false, sawPending = false;
        std::string line;
        while (std::getline(input, line)) {
            line = trim(line);
            if (line.empty()) continue;
            const auto equal = line.find('=');
            if (equal == std::string::npos)
                throw std::runtime_error("Daily order count state is invalid; order blocked.");
            const std::string key = trim(line.substr(0, equal));
            const std::string value = trim(line.substr(equal + 1));
            if (key == "trading_day" && !sawDay) {
                if (!validTradingDay(value))
                    throw std::runtime_error("Daily order count trading day is invalid; order blocked.");
                state.tradingDay = value; sawDay = true;
            } else if (key == "submitted_count" && !sawCount) {
                if (value.empty() || value.size() > 9 || value.find_first_not_of("0123456789") != std::string::npos)
                    throw std::runtime_error("Daily order count value is invalid; order blocked.");
                const auto parsed = std::stoll(value);
                if (parsed < 0 || parsed > 999999999)
                    throw std::runtime_error("Daily order count value is invalid; order blocked.");
                state.submittedCount = static_cast<int>(parsed); sawCount = true;
            } else if (key == "recent_uptime_ms" && !sawRecent) {
                sawRecent = true;
                if (!value.empty()) {
                    std::istringstream values(value);
                    std::string part;
                    if (value.back() == ',') throw std::runtime_error("Invalid recent order timestamps; order blocked.");
                    while (std::getline(values, part, ',')) {
                        if (part.empty() || part.size() > 19 || part.find_first_not_of("0123456789") != std::string::npos)
                            throw std::runtime_error("Invalid recent order timestamps; order blocked.");
                        const auto tick = std::stoull(part);
                        if (!state.recent.empty() && tick < state.recent.back())
                            throw std::runtime_error("Unsorted recent order timestamps; order blocked.");
                        state.recent.push_back(tick);
                    }
                }
            } else if (key == "peak_per_second" && !sawPeak) {
                if (value.empty() || value.size() > 9 || value.find_first_not_of("0123456789") != std::string::npos)
                    throw std::runtime_error("Invalid per-second peak value; order blocked.");
                state.peakPerSecond = std::stoi(value); sawPeak = true;
            } else if (key == "submission_pending" && !sawPending) {
                if (value != "0" && value != "1")
                    throw std::runtime_error("Invalid pending submission state; order blocked.");
                state.pending = value == "1"; sawPending = true;
            } else {
                throw std::runtime_error("Daily order count state has duplicate or unknown fields; order blocked.");
            }
        }
        if (input.bad() || !sawDay || !sawCount)
            throw std::runtime_error("Daily order count state is incomplete; order blocked.");
        if ((sawRecent || sawPeak || sawPending) && !(sawRecent && sawPeak && sawPending))
            throw std::runtime_error("Per-second order state is incomplete; order blocked.");
        if (state.recent.size() > 999999999u)
            throw std::runtime_error("Too many recent order timestamps; order blocked.");
        return state;
    }
    void writeLocked(const StoredState& state) const {
        std::filesystem::create_directories(path.parent_path());
        std::filesystem::path temporary = path;
        temporary += ".tmp." + std::to_string(processIdNumber());
        {
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            if (!output) throw std::runtime_error("Daily order count state cannot be written; order blocked.");
            output << "trading_day=" << state.tradingDay << '\n'
                   << "submitted_count=" << state.submittedCount << '\n'
                   << "peak_per_second=" << state.peakPerSecond << '\n'
                   << "submission_pending=" << (state.pending ? 1 : 0) << '\n'
                   << "recent_uptime_ms=";
            for (std::size_t i = 0; i < state.recent.size(); ++i) {
                if (i) output << ',';
                output << state.recent[i];
            }
            output << '\n';
            output.flush();
            if (!output) {
                std::error_code ignored; std::filesystem::remove(temporary, ignored);
                throw std::runtime_error("Daily order count state write failed; order blocked.");
            }
        }
#ifdef _WIN32
        if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            std::error_code ignored; std::filesystem::remove(temporary, ignored);
            throw std::runtime_error("Daily order count state replacement failed; order blocked.");
        }
#else
        std::error_code error;
        std::filesystem::rename(temporary, path, error);
        if (error) {
            std::error_code ignored; std::filesystem::remove(temporary, ignored);
            throw std::runtime_error("Daily order count state replacement failed; order blocked.");
        }
#endif
    }
    DailyOrderRiskDecision reserveLocked(const std::string& tradingDay, std::uint64_t now,
                                         bool pending = false, bool preview = false) {
        StoredState state = readLocked();
        if (state.pending)
            throw std::runtime_error("Previous submission was interrupted; reconcile the order and risk state before sending again.");
        bool stateChanged = false;
        if (state.tradingDay != tradingDay) {
            state.tradingDay = tradingDay;
            state.submittedCount = 0;
            state.peakPerSecond = 0;
            stateChanged = true;
        }
        if (!state.recent.empty() && state.recent.back() > now) {
            std::fill(state.recent.begin(), state.recent.end(), now);
            stateChanged = true;
        }
        const auto first = std::find_if(state.recent.begin(), state.recent.end(),
            [now](std::uint64_t tick) { return now - tick < 1000; });
        if (first != state.recent.begin()) {
            state.recent.erase(state.recent.begin(), first);
            stateChanged = true;
        }
        auto decision = secondLimit > 0
            ? evaluateOrderRisk(configuredLimit, state.submittedCount, secondLimit,
                                static_cast<int>(state.recent.size()), tradingDay)
            : evaluateDailyOrderRisk(configuredLimit, state.submittedCount, tradingDay);
        if (decision.allowed && !preview) {
            state.submittedCount = decision.submittedAfter;
            if (secondLimit > 0) state.recent.push_back(now);
            state.pending = pending;
            stateChanged = true;
        }
        state.peakPerSecond = std::max(state.peakPerSecond, static_cast<int>(state.recent.size()));
        decision.peakPerSecond = state.peakPerSecond;
        if (stateChanged) writeLocked(state);
        if (preview) {
            decision.submittedAfter = decision.submittedBefore;
            decision.secondAfter = decision.secondBefore;
        }
        return decision;
    }
    template<class Operation> auto locked(Operation operation) -> decltype(operation()) {
#ifdef _WIN32
        const DWORD wait = WaitForSingleObject(mutex, 5000);
        if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED)
            throw std::runtime_error("Order risk lock timeout; order blocked.");
        struct Release { HANDLE handle; ~Release() { ReleaseMutex(handle); } } release{mutex};
#else
        std::filesystem::create_directories(path.parent_path());
        const std::string lockPath = path.string() + ".lock";
        const int fd = open(lockPath.c_str(), O_CREAT | O_RDWR, 0600);
        if (fd < 0) throw std::runtime_error("Order risk lock cannot be opened; order blocked.");
        struct Release { int fd; ~Release() { flock(fd, LOCK_UN); close(fd); } } release{fd};
        const auto deadline = Clock::now() + std::chrono::seconds(5);
        while (flock(fd, LOCK_EX | LOCK_NB) != 0) {
            if (Clock::now() >= deadline) throw std::runtime_error("Order risk lock timeout; order blocked.");
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
#endif
        return operation();
    }
};

DailyOrderCounter::DailyOrderCounter(std::filesystem::path path, int configuredLimit, int perSecondLimit,
                                     const std::string& broker, const std::string& user)
    : impl_(new Impl) {
    impl_->path = std::move(path);
    impl_->configuredLimit = configuredLimit;
    impl_->secondLimit = perSecondLimit;
    impl_->broker = broker;
    impl_->user = user;
    if (configuredLimit < 1) throw std::runtime_error("daily_max_order_count is not configured; order blocked.");
#ifdef _WIN32
    const std::string suffix = safeFilePart(broker) + "_" + safeFilePart(user);
    const std::wstring name = L"Global\\CTPStockConnectivity_OrderRisk_" +
                              std::wstring(suffix.begin(), suffix.end());
    impl_->mutex = CreateMutexW(nullptr, FALSE, name.c_str());
    if (!impl_->mutex) throw std::runtime_error("Daily order count mutex creation failed; order blocked.");
#endif
}
DailyOrderCounter::~DailyOrderCounter() {
#ifdef _WIN32
    if (impl_->mutex) CloseHandle(impl_->mutex);
#endif
    delete impl_;
}
DailyOrderRiskDecision DailyOrderCounter::reserve(const std::string& tradingDay) {
    return reserveAt(tradingDay, orderUptimeMs());
}
DailyOrderRiskDecision DailyOrderCounter::reserveAt(const std::string& tradingDay, std::uint64_t now) {
    if (!validTradingDay(tradingDay))
        throw std::runtime_error("Login did not return a valid trading day; order blocked by risk control.");
    return impl_->locked([&] { return impl_->reserveLocked(tradingDay, now); });
}
DailyOrderRiskDecision DailyOrderCounter::check(const std::string& tradingDay) {
    if (!validTradingDay(tradingDay) || impl_->secondLimit < 1)
        throw std::runtime_error("Risk check requires a valid trading day and both configured limits.");
    return impl_->locked([&] { return impl_->reserveLocked(tradingDay, orderUptimeMs(), false, true); });
}
OrderSubmission DailyOrderCounter::submit(const std::string& tradingDay, const std::function<int()>& send,
                                          Clock::time_point deadline) {
    if (!validTradingDay(tradingDay) || impl_->secondLimit < 1)
        throw std::runtime_error("Live order requires a valid trading day and both configured risk limits.");
    return impl_->locked([&] {
        if (Clock::now() >= deadline)
            throw std::runtime_error("Order send deadline expired while acquiring risk lock; no order sent.");
        const bool bounded = deadline != Clock::time_point::max();
        Impl::StoredState beforeReservation;
        if (bounded) {
            impl_->reserveLocked(tradingDay, orderUptimeMs(), false, true);
            beforeReservation = impl_->readLocked();
        }
        OrderSubmission result;
        result.risk = impl_->reserveLocked(tradingDay, orderUptimeMs(), true);
        if (!result.risk.allowed) return result;
        if (Clock::now() >= deadline) {
            impl_->writeLocked(beforeReservation);
            throw std::runtime_error("Order send deadline expired before SDK call; reservation rolled back; no order sent.");
        }
        result.immediateRc = send();
        try {
            Impl::StoredState state = impl_->readLocked();
            const auto completed = orderUptimeMs();
            if (!state.recent.empty()) state.recent.back() = std::max(state.recent.back(), completed);
            state.pending = false;
            impl_->writeLocked(state);
        } catch (...) {
            result.stateFinalized = false;
        }
        return result;
    });
}
}
