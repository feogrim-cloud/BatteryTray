#include "../src/drivers/ardor_vault_bluetooth.h"
#include <cassert>
#include <cstdio>
int main() {
    for (const auto* uuid : {L"1108",L"110a",L"110b",L"110d",L"1112",L"111e",L"111f",L"1131"}) {
        std::wstring instance=L"BTHENUM\\{0000" + std::wstring(uuid) + L"-0000-1000-8000-00805f9b34fb}\\node";
        assert(IsBluetoothAudioServiceInstance(instance.c_str()));
    }
    assert(!IsBluetoothAudioServiceInstance(nullptr));
    assert(!IsBluetoothAudioServiceInstance(L"BTHENUM\\{0000110b-0000-1000-8000-00805f9b34fbX}\\node"));
    assert(!IsBluetoothAudioServiceInstance(L"BTHENUM\\{00001124-0000-1000-8000-00805f9b34fb}\\node"));
    assert(!IsBluetoothAudioServiceInstance(L"USB\\{0000110b-0000-1000-8000-00805f9b34fb}\\node"));
    assert(IsArdorVaultBluetoothHeadset(L"Vault", true));
    assert(IsArdorVaultBluetoothHeadset(L"vAuLt", true));
    assert(IsArdorVaultBluetoothHeadset(L"ARDOR GAMING Vault", false));
    assert(!IsArdorVaultBluetoothHeadset(L"Vault", false));
    assert(!IsArdorVaultBluetoothHeadset(L"Vault keyboard", true));
    assert(!IsArdorVaultBluetoothHeadset(L"My Vault", true));
    assert(!IsArdorVaultBluetoothHeadset(L"", true));
    puts("Vault Bluetooth exact identity/audio evidence passed");
}
