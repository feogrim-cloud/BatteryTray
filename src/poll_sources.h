#pragma once

#include "drivers/bluetooth_identity.h"

#include <algorithm>
#include <set>
#include <utility>

namespace polling {

enum class Source { Hid, Serial, GameSirBle, AirPods, Phone, Galaxy, Nothing, HeadsetControl, Bluetooth, XInput };
using Product = std::pair<unsigned short, unsigned short>;
using Claims = std::set<Product>;

struct Candidate {
    const DeviceStatus* status;
    Source source;
    bool fresh;
};

inline bool GenericHid(const Candidate& item) { return item.source == Source::Hid && item.status->via == L"HID"; }

// Native device claims precede HeadsetControl, Windows Bluetooth, generic
// HID and XInput, even when those sources complete in a different order.
inline std::vector<Candidate> SelectSources(const std::vector<Candidate>& candidates,
                                             const Claims& claims,
                                             std::set<std::wstring> claimedContainers) {
    std::vector<DeviceStatus> preferredRows;
    Claims headsetProducts;
    for (const auto& item : candidates) {
        const auto& row = *item.status;
        if (item.source == Source::HeadsetControl && !claims.count({row.vid, row.pid})) {
            headsetProducts.emplace(row.vid, row.pid);
            if (!row.receiverIdentity.empty()) claimedContainers.insert(row.receiverIdentity);
            if (row.connected) preferredRows.push_back(row);
        }
        if (item.source < Source::HeadsetControl && !GenericHid(item) && row.connected && !row.temporaryMiss)
            preferredRows.push_back(row);
    }

    std::set<const DeviceStatus*> bluetoothRows;
    std::set<std::wstring> bluetoothContainers;
    bool bluetoothXbox = false;
    for (const auto& item : candidates) {
        const auto& row = *item.status;
        if (item.source != Source::Bluetooth || !row.connected || claimedContainers.count(row.receiverIdentity) ||
            headsetProducts.count({row.vid, row.pid}) || IsDuplicateBluetoothDevice(row, preferredRows)) continue;
        bluetoothRows.insert(&row);
        if (!row.receiverIdentity.empty()) bluetoothContainers.insert(row.receiverIdentity);
        bluetoothXbox |= row.name.find(L"Xbox") != row.name.npos;
    }

    std::vector<Candidate> selected;
    for (const auto& item : candidates) {
        const auto& row = *item.status;
        const Product product{row.vid, row.pid};
        if (GenericHid(item) && (headsetProducts.count(product) || bluetoothContainers.count(row.receiverIdentity))) continue;
        if (item.source == Source::Bluetooth && !bluetoothRows.count(&row)) continue;
        if (item.source == Source::HeadsetControl && claims.count(product)) continue;
        if (item.source == Source::XInput &&
            (claims.count(product) || (row.kind == DeviceKind::Gamepad && bluetoothXbox))) continue;
        if (row.temporaryMiss && (headsetProducts.count(product) ||
            std::any_of(bluetoothRows.begin(), bluetoothRows.end(), [&](const DeviceStatus* bt) {
                return (!bt->receiverIdentity.empty() && bt->receiverIdentity == row.receiverIdentity) ||
                       bt->name == row.name;
            }))) continue;
        selected.push_back(item);
    }
    return selected;
}

}  // namespace polling
