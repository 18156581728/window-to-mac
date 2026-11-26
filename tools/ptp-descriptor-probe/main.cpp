#include <Windows.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <setupapi.h>

#include <algorithm>
#include <cwchar>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace {

constexpr GUID kHidClassGuid = {
    0x4D1E55B2,
    0xF16F,
    0x11CF,
    {0x88, 0xCB, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30}};

struct HandleCloser {
    void operator()(HANDLE handle) const noexcept {
        if (handle != INVALID_HANDLE_VALUE && handle) {
            CloseHandle(handle);
        }
    }
};

using UniqueHandle = std::unique_ptr<void, HandleCloser>;

std::string utf8(const std::wstring& value) {
    if (value.empty()) {
        return {};
    }
    const auto length = WideCharToMultiByte(
        CP_UTF8,
        0,
        value.data(),
        static_cast<int>(value.size()),
        nullptr,
        0,
        nullptr,
        nullptr);
    std::string result(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(
        CP_UTF8,
        0,
        value.data(),
        static_cast<int>(value.size()),
        result.data(),
        length,
        nullptr,
        nullptr);
    return result;
}

void dumpInterface(const wchar_t* path) {
    UniqueHandle device(CreateFileW(
        path,
        0,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (device.get() == INVALID_HANDLE_VALUE) {
        std::cerr << "open failed: " << GetLastError() << '\n';
        return;
    }

    PHIDP_PREPARSED_DATA preparsed = nullptr;
    if (!HidD_GetPreparsedData(device.get(), &preparsed)) {
        std::cerr << "HidD_GetPreparsedData failed: " << GetLastError() << '\n';
        return;
    }
    const auto freePreparsed = std::unique_ptr<_HIDP_PREPARSED_DATA, decltype(&HidD_FreePreparsedData)>(
        preparsed,
        HidD_FreePreparsedData);

    HIDP_CAPS capabilities{};
    if (HidP_GetCaps(preparsed, &capabilities) != HIDP_STATUS_SUCCESS) {
        std::cerr << "HidP_GetCaps failed\n";
        return;
    }

    std::wstring product(256, L'\0');
    if (HidD_GetProductString(device.get(), product.data(), 512)) {
        product.resize(std::wcslen(product.c_str()));
    } else {
        product.clear();
    }

    std::cout
        << "path=" << utf8(path) << '\n'
        << "product=" << utf8(product) << '\n'
        << "usagePage=0x" << std::hex << capabilities.UsagePage
        << " usage=0x" << capabilities.Usage << std::dec
        << " inputReportBytes=" << capabilities.InputReportByteLength
        << " inputButtonCaps=" << capabilities.NumberInputButtonCaps
        << " inputValueCaps=" << capabilities.NumberInputValueCaps << '\n';

    USHORT valueCapsCount = capabilities.NumberInputValueCaps;
    std::vector<HIDP_VALUE_CAPS> valueCaps(valueCapsCount);
    if (HidP_GetValueCaps(
            HidP_Input,
            valueCaps.data(),
            &valueCapsCount,
            preparsed) == HIDP_STATUS_SUCCESS) {
        valueCaps.resize(valueCapsCount);
    } else {
        valueCaps.clear();
    }
    for (const auto& value : valueCaps) {
        const auto usageMin = value.IsRange ? value.Range.UsageMin : value.NotRange.Usage;
        const auto usageMax = value.IsRange ? value.Range.UsageMax : value.NotRange.Usage;
        std::cout
            << "  value report=" << static_cast<unsigned>(value.ReportID)
            << " usagePage=0x" << std::hex << value.UsagePage
            << " usageMin=0x" << usageMin
            << " usageMax=0x" << usageMax
            << std::dec
            << " bitSize=" << value.BitSize
            << " reportCount=" << value.ReportCount
            << " logicalMin=" << value.LogicalMin
            << " logicalMax=" << value.LogicalMax
            << " physicalMin=" << value.PhysicalMin
            << " physicalMax=" << value.PhysicalMax
            << " unit=0x" << std::hex << value.Units
            << " exponent=" << static_cast<int>(value.UnitsExp) << std::dec
            << " linkCollection=" << value.LinkCollection << '\n';
    }

    USHORT buttonCapsCount = capabilities.NumberInputButtonCaps;
    std::vector<HIDP_BUTTON_CAPS> buttonCaps(buttonCapsCount);
    if (HidP_GetButtonCaps(
            HidP_Input,
            buttonCaps.data(),
            &buttonCapsCount,
            preparsed) == HIDP_STATUS_SUCCESS) {
        buttonCaps.resize(buttonCapsCount);
    } else {
        buttonCaps.clear();
    }
    for (const auto& button : buttonCaps) {
        const auto usageMin = button.IsRange ? button.Range.UsageMin : button.NotRange.Usage;
        const auto usageMax = button.IsRange ? button.Range.UsageMax : button.NotRange.Usage;
        std::cout
            << "  button report=" << static_cast<unsigned>(button.ReportID)
            << " usagePage=0x" << std::hex << button.UsagePage
            << " usageMin=0x" << usageMin
            << " usageMax=0x" << usageMax
            << " bitField=" << button.BitField
            << std::dec
            << " linkCollection=" << button.LinkCollection << '\n';
    }
}

} // namespace

int main() {
    HDEVINFO devices = SetupDiGetClassDevsW(
        &kHidClassGuid,
        nullptr,
        nullptr,
        DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devices == INVALID_HANDLE_VALUE) {
        std::cerr << "SetupDiGetClassDevs failed\n";
        return 1;
    }

    SP_DEVICE_INTERFACE_DATA interfaceData{};
    interfaceData.cbSize = sizeof(interfaceData);
    bool found = false;
    for (DWORD index = 0;
         SetupDiEnumDeviceInterfaces(devices, nullptr, &kHidClassGuid, index, &interfaceData);
         ++index) {
        DWORD required = 0;
        SetupDiGetDeviceInterfaceDetailW(
            devices,
            &interfaceData,
            nullptr,
            0,
            &required,
            nullptr);
        if (required == 0) {
            continue;
        }

        std::vector<BYTE> detailBytes(required);
        auto* detail =
            reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(detailBytes.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(
                devices,
                &interfaceData,
                detail,
                required,
                nullptr,
                nullptr)) {
            continue;
        }

        UniqueHandle device(CreateFileW(
            detail->DevicePath,
            0,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr));
        if (device.get() == INVALID_HANDLE_VALUE) {
            continue;
        }

        PHIDP_PREPARSED_DATA preparsed = nullptr;
        if (!HidD_GetPreparsedData(device.get(), &preparsed)) {
            continue;
        }
        HIDP_CAPS caps{};
        const auto status = HidP_GetCaps(preparsed, &caps);
        HidD_FreePreparsedData(preparsed);
        if (status == HIDP_STATUS_SUCCESS &&
            caps.UsagePage == 0x0D &&
            caps.Usage == 0x05) {
            dumpInterface(detail->DevicePath);
            found = true;
        }
    }

    SetupDiDestroyDeviceInfoList(devices);
    if (!found) {
        std::cerr << "Precision touchpad HID interface not found\n";
        return 2;
    }
    return 0;
}

