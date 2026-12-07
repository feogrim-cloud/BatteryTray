"""Compile real Bluetooth identity/connection helpers without polling hardware."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = (root / "src/drivers/generic.cpp").read_text(encoding="utf-8")
functions = []
for name in ("BtAddress", "IsBluetoothMainNode", "IsLiveBluetoothConnection"):
    import re
    match = re.search(r"(?:constexpr )?(?:bool|UINT64) " + name + r"\(", source)
    assert match, "Missing production helper: " + name
    start = match.start()
    end = source.index("{", start) + 1
    depth = 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    functions.append(source[start:end])
harness = '''
#include <cassert>
#include <cwchar>
using UINT64 = unsigned long long;
FUNCTIONS
int main() {
    assert(BtAddress(L"BTHENUM\\\\Dev_02AABBCCDDEE\\\\node") == 0x02AABBCCDDEEULL);
    assert(BtAddress(L"bthle\\\\dev_02aabbccddee\\\\node") == 0x02AABBCCDDEEULL);
    assert(BtAddress(L"BTHENUM\\\\Dev_123") == 0);
    assert(BtAddress(L"BTHENUM\\\\Dev_X2AABBCCDDEE") == 0);
    EXTRA
}
'''.replace("FUNCTIONS", "\n".join(functions))
extra = '''
    assert(IsBluetoothMainNode(L"BTHENUM\\\\Dev_02AABBCCDDEE\\\\node"));
    assert(IsBluetoothMainNode(L"bthle\\\\dev_02aabbccddee\\\\node"));
    assert(!IsBluetoothMainNode(L"BTHENUM\\\\{service}\\\\node"));
    assert(!IsLiveBluetoothConnection(false, false, false));
    assert(IsLiveBluetoothConnection(false, false, true));
    assert(IsLiveBluetoothConnection(true, true, false));
    assert(!IsLiveBluetoothConnection(true, false, true));
'''
harness = harness.replace("EXTRA", extra)
with tempfile.TemporaryDirectory(prefix="bluetooth_connection_test_") as temp:
    temp = Path(temp)
    cpp = temp / "connection.cpp"
    cpp.write_text(harness, encoding="utf-8")
    subprocess.run(["cl", "/nologo", "/std:c++17", "/EHsc", "/W4", str(cpp),
                    "/Fe:" + str(temp / "connection.exe"), "/Fo:" + str(temp / "connection.obj")], check=True)
    subprocess.run([str(temp / "connection.exe")], check=True)
print("Bluetooth identity and connection regression: passed")
