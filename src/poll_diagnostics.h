#pragma once
#include "devices.h"
#include <chrono>
#include <cwchar>
#include <cwctype>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

// The device path is an internal identity only. Display neither paths nor raw input reports.
namespace diagnostics {
using Clock = std::chrono::steady_clock;
struct Interface {
    std::wstring path;
    unsigned vid = 0, pid = 0;
    int iface = -1;
    unsigned page = 0, usage = 0;
    std::wstring name;
    unsigned openError = 0;
};
struct Row {
    Interface device;
    std::wstring driver, lastLevel;
    unsigned error = 0, queryError = 0;
    bool opened = false, timedOut = false;
    Clock::time_point attempt{}, measured{};
};
inline std::mutex guard;
inline std::map<std::wstring, Row> rows;
inline Clock::time_point inventoryTime{};
inline thread_local const wchar_t* activeDriver = nullptr;
inline thread_local std::wstring activePath;
struct DriverScope {
    explicit DriverScope(const wchar_t* name) : previous(activeDriver), path(std::move(activePath)) {
        activeDriver = name;
        activePath.clear();
    }
    ~DriverScope() { activeDriver = previous; activePath = std::move(path); }
    DriverScope(const DriverScope&) = delete;
private:
    const wchar_t* previous;
    std::wstring path;
};

inline unsigned HardwareId(std::wstring path, const wchar_t* label) {
    for (auto& ch : path) ch = static_cast<wchar_t>(std::towlower(ch));
    auto pos = path.find(label);
    if (pos == path.npos) return 0;
    pos += std::wcslen(label);
    if (pos + 4 > path.size()) return 0;
    unsigned id = 0;
    for (auto ch : path.substr(pos, 4)) {
        if (!std::iswxdigit(ch)) return 0;
        id = id * 16 + (ch <= L'9' ? ch - L'0' : ch - L'a' + 10);
    }
    return id;
}
inline void Inventory(const std::vector<Interface>& present) {
    std::lock_guard<std::mutex> lock(guard);
    std::map<std::wstring, Row> next;
    for (const auto& device : present) {
        auto previous = rows.find(device.path);
        Row row = previous == rows.end() ? Row{} : std::move(previous->second);
        Interface merged = device;
        if (merged.name.empty()) merged.name = row.device.name;
        if (!merged.page && !merged.usage) {
            merged.page = row.device.page; merged.usage = row.device.usage;
        }
        row.device = std::move(merged);
        next.emplace(device.path, std::move(row));
    }
    rows.swap(next);
    inventoryTime = Clock::now();
}
inline void Describe(const Interface& info) {
    std::lock_guard<std::mutex> lock(guard);
    auto it = rows.find(info.path);
    if (it == rows.end()) return;
    auto& d = it->second.device;
    if (info.vid) d.vid = info.vid;
    if (info.pid) d.pid = info.pid;
    if (info.iface >= 0) d.iface = info.iface;
    if (!info.name.empty()) d.name = info.name;
    d.page = info.page; d.usage = info.usage; d.openError = info.openError;
}
inline void Opened(const std::wstring& path, unsigned error) {
    if (!activeDriver) return;
    activePath = path;
    std::lock_guard<std::mutex> lock(guard);
    auto it = rows.find(path);
    if (it == rows.end()) return;
    auto& r = it->second;
    r.driver = activeDriver; r.opened = !error; r.error = error; r.queryError = 0; r.timedOut = false;
    r.attempt = Clock::now();
}
inline void UsingPath(const std::wstring& path) {
    if (activeDriver && activePath != path) activePath = path;
}
inline void QueryFailed(const std::wstring& path, unsigned error) {
    if (!activeDriver) return;
    std::lock_guard<std::mutex> lock(guard);
    auto it = rows.find(path);
    if (it == rows.end()) return;
    auto& r = it->second;
    r.timedOut = false; r.queryError = error; r.driver = activeDriver; r.attempt = Clock::now();
}
inline void TimedOut(const std::wstring& path) {
    if (!activeDriver) return;
    std::lock_guard<std::mutex> lock(guard);
    auto it = rows.find(path);
    if (it == rows.end()) return;
    it->second.timedOut = true; it->second.queryError = 0;
    it->second.driver = activeDriver;
    it->second.attempt = Clock::now();
}
inline void Result(unsigned vid, unsigned pid, const DeviceStatus& status) {
    if (!activeDriver || activePath.empty()) return;
    std::lock_guard<std::mutex> lock(guard);
    auto it = rows.find(activePath);
    if (it == rows.end() || it->second.device.vid != vid || it->second.device.pid != pid) return;
    auto& r = it->second;
    r.driver = activeDriver; r.error = 0; r.queryError = 0; r.timedOut = false; r.opened = true;
    r.attempt = Clock::now();
    if (!status.name.empty() && r.device.name.empty()) r.device.name = status.name;
    if (!status.connected) { r.lastLevel.clear(); r.measured = {}; }
    else if (!status.asleep && status.percent >= 0 && status.percent <= 100) {
        r.lastLevel = std::to_wstring(status.percent) + L"%";
        r.measured = r.attempt;
    }
}
inline std::wstring Text() {
    std::map<std::wstring, Row> snapshot;
    Clock::time_point seen;
    { std::lock_guard<std::mutex> lock(guard); snapshot = rows; seen = inventoryTime; }
    if (seen == Clock::time_point{}) return L"Ожидание первого списка HID-интерфейсов Windows.\r\n";
    auto now = Clock::now();
    auto age = [now](Clock::time_point when) { return std::chrono::duration_cast<std::chrono::seconds>(now - when).count(); };
    std::wostringstream out;
    out << L"HID-интерфейсы Windows. Список обновлён " << age(seen) << L" с назад.\r\n";
    if (snapshot.empty()) out << L"Список пуст.\r\n";
    for (const auto& pair : snapshot) {
        const Row& r = pair.second;
        const auto& d = r.device;
        wchar_t ids[32];
        std::swprintf(ids, 32, L"%04X:%04X", d.vid, d.pid);
        out << L"\r\n" << ids << L"  " << d.name;
        if (d.iface >= 0) out << L"  IF " << d.iface;
        if (d.page || d.usage) {
            std::swprintf(ids, 32, L"%04X:%04X", d.page, d.usage);
            out << L"  HID " << ids;
        }
        out << L"\r\n";
        if (!r.driver.empty()) out << r.driver << L" · ";
        unsigned err = d.openError ? d.openError : r.error;
        if (err == 5) out << L"отказано в доступе";
        else if (err) out << L"ошибка открытия Windows " << err;
        else if (r.timedOut) out << L"истекло время ожидания ответа";
        else if (r.queryError) out << L"ошибка запроса Windows " << r.queryError;
        else if (r.opened) out << L"интерфейс открыт";
        else out << L"нет зарегистрированного обращения драйвера";
        if (r.attempt != Clock::time_point{}) out << L" (" << age(r.attempt) << L" с назад)";
        if (!r.lastLevel.empty()) out << L" · последнее показание " << r.lastLevel << L" (" << age(r.measured) << L" с назад)";
        out << L"\r\n";
    }
    return out.str();
}
}  // namespace diagnostics
