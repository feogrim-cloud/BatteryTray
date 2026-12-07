#pragma once

#include "devices.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace polling {

// StableKey() assigns suffixes inside one driver context. These assignments
// also distinguish independent receivers that happened to choose the same
// key, and survive updates that arrive in a different order.
class DeviceKeys {
public:
    std::vector<DeviceStatus> Select(std::vector<DeviceStatus> rows) {
        std::map<std::wstring, std::vector<DeviceStatus>> byKey;
        for (auto& row : rows) byKey[row.key].push_back(std::move(row));
        std::vector<DeviceStatus> selected;
        decltype(assigned_) next;
        std::set<std::wstring> used;
        for (auto& [base, group] : byKey) {
            std::vector<Choice> choices;
            for (auto& row : group) {
                auto same = std::find_if(choices.begin(), choices.end(), [&](const Choice& choice) {
                    return choice.status.receiverIdentity == row.receiverIdentity ||
                           choice.status.receiverIdentity.empty() || row.receiverIdentity.empty();
                });
                if (same == choices.end()) {
                    std::wstring receiver = row.receiverIdentity;
                    choices.push_back({std::move(row), {std::move(receiver)}, {}});
                } else if (Prefer(row, same->status)) {
                    same->identities.insert(row.receiverIdentity);
                    same->status = std::move(row);
                }
            }
            // Existing logical keys can span the matching cable and receiver.
            // With several matching receivers there is no evidence about the
            // pairing, so keep their readings independently addressable.
            if (choices.size() == 2 && (OnCable(choices[0].status) != OnCable(choices[1].status))) {
                auto& first = choices[0];
                auto& second = choices[1];
                first.identities.insert(second.identities.begin(), second.identities.end());
                if (Prefer(second.status, first.status)) first.status = std::move(second.status);
                choices.pop_back();
            }
            for (auto& choice : choices) {
                for (const auto& identity : choice.identities) {
                    auto old = assigned_.find({base, identity});
                    if (old == assigned_.end() || (old->second != base && byKey.count(old->second))) continue;
                    if (used.insert(old->second).second) {
                        choice.key = old->second;
                        break;
                    }
                }
            }
            unsigned suffix = 2;
            for (auto& choice : choices) {
                if (choice.key.empty()) {
                    choice.key = base;
                    if (!used.insert(choice.key).second) {
                        do { choice.key = base + L"#" + std::to_wstring(suffix++); }
                        while (byKey.count(choice.key) || !used.insert(choice.key).second);
                    }
                }
                for (const auto& identity : choice.identities) next[{base, identity}] = choice.key;
                choice.status.key = std::move(choice.key);
                selected.push_back(std::move(choice.status));
            }
        }
        assigned_.swap(next);
        return selected;
    }

private:
    struct Choice {
        DeviceStatus status;
        std::set<std::wstring> identities;
        std::wstring key;
    };

    static bool OnCable(const DeviceStatus& status) { return status.via == L"USB cable"; }

    static bool Prefer(const DeviceStatus& candidate, const DeviceStatus& current) {
        if (candidate.connected != current.connected) return candidate.connected;
        if (candidate.temporaryMiss != current.temporaryMiss) return !candidate.temporaryMiss;
        if (OnCable(candidate) != OnCable(current)) return OnCable(candidate);
        return candidate.percent >= 0 && current.percent < 0;
    }

    std::map<std::pair<std::wstring, std::wstring>, std::wstring> assigned_;
};

}  // namespace polling
