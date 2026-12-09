#pragma once
#include <cwchar>
#include <string>
// Standard Bluetooth service/profile UUIDs from Windows SDK bthdef.h.
// Parse only a canonical BTHENUM service token, independent of localized names.
inline bool IsBluetoothAudioServiceInstance(const wchar_t* instance) {
    if (!instance || _wcsnicmp(instance, L"BTHENUM\\{", 9)) return false;
    static constexpr const wchar_t* uuids[] = {
        L"00001108-0000-1000-8000-00805f9b34fb", // HSP headset
        L"0000110a-0000-1000-8000-00805f9b34fb", // audio source
        L"0000110b-0000-1000-8000-00805f9b34fb", // audio sink
        L"0000110d-0000-1000-8000-00805f9b34fb", // A2DP profile
        L"00001112-0000-1000-8000-00805f9b34fb", // HSP gateway
        L"0000111e-0000-1000-8000-00805f9b34fb", // HFP handsfree
        L"0000111f-0000-1000-8000-00805f9b34fb", // HFP gateway
        L"00001131-0000-1000-8000-00805f9b34fb", // HSP HS
    };
    for (const auto* uuid : uuids)
        if (!_wcsnicmp(instance + 9, uuid, 36) && instance[45] == L'}' &&
            (instance[46] == L'\\' || instance[46] == L'_' || instance[46] == 0)) return true;
    return false;
}
// Official ARDOR Vault manual lists the Bluetooth name "Vault".
// Source: https://ardor-gaming.com/drivers/29511022/vault/ (checked 2026-12-09).
// That short name alone is ambiguous: require an audio service on the same
// Windows container. This identifies a headset, never invents a battery level.
inline bool IsArdorVaultBluetoothHeadset(const std::wstring& name, bool audioService) {
    return !_wcsicmp(name.c_str(), L"ARDOR GAMING Vault") ||
           (audioService && !_wcsicmp(name.c_str(), L"Vault"));
}
