#include <Windows.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {

constexpr std::array<char, 8> kFooterMagic{
    'W', '2', 'M', 'S', 'E', 'T', 'U', 'P'};
constexpr std::uint64_t kMaximumPayloadBytes = 128ULL * 1024ULL * 1024ULL;

struct InstallerFooter {
    std::array<char, 8> magic{};
    std::uint64_t payloadSize{};
};

static_assert(sizeof(InstallerFooter) == 16);

class FileHandle {
public:
    FileHandle() = default;
    explicit FileHandle(HANDLE handle) noexcept : handle_(handle) {}
    ~FileHandle() {
        if (handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
    }

    FileHandle(const FileHandle&) = delete;
    FileHandle& operator=(const FileHandle&) = delete;

    [[nodiscard]] HANDLE get() const noexcept {
        return handle_;
    }
    [[nodiscard]] explicit operator bool() const noexcept {
        return handle_ != INVALID_HANDLE_VALUE;
    }

    void close() noexcept {
        if (handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
        }
    }

private:
    HANDLE handle_{INVALID_HANDLE_VALUE};
};

std::wstring modulePath() {
    std::vector<wchar_t> buffer(32 * 1024);
    const auto length = GetModuleFileNameW(
        nullptr,
        buffer.data(),
        static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) {
        return {};
    }
    return std::wstring(buffer.data(), length);
}

std::wstring escapePowerShellLiteral(std::wstring value) {
    std::wstring escaped;
    escaped.reserve(value.size() + 4);
    for (const auto character : value) {
        escaped.push_back(character);
        if (character == L'\'') {
            escaped.push_back(L'\'');
        }
    }
    return escaped;
}

bool removeDirectoryRecursively(const std::wstring& path) {
    const auto pattern = path + L"\\*";
    WIN32_FIND_DATAW data{};
    const auto search = FindFirstFileW(pattern.c_str(), &data);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring name(data.cFileName);
            if (name == L"." || name == L"..") {
                continue;
            }
            const auto child = path + L"\\" + name;
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                removeDirectoryRecursively(child);
            }
            else {
                SetFileAttributesW(child.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(child.c_str());
            }
        } while (FindNextFileW(search, &data));
        FindClose(search);
    }
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (RemoveDirectoryW(path.c_str()) ||
            GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
            return true;
        }
        Sleep(150);
    }
    return false;
}

std::wstring readErrorLog(const std::wstring& path) {
    FileHandle file(CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!file) {
        return L"The installer did not provide additional error details.";
    }

    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.get(), &size) || size.QuadPart <= 0) {
        return L"The installer did not provide additional error details.";
    }
    const auto length = static_cast<DWORD>(
        size.QuadPart < 32 * 1024 ? size.QuadPart : 32 * 1024);
    std::string bytes(length, '\0');
    DWORD read = 0;
    ReadFile(file.get(), bytes.data(), length, &read, nullptr);
    bytes.resize(read);

    if (bytes.starts_with("\xEF\xBB\xBF")) {
        bytes.erase(0, 3);
    }
    const auto wideLength = MultiByteToWideChar(
        CP_UTF8,
        MB_ERR_INVALID_CHARS,
        bytes.data(),
        static_cast<int>(bytes.size()),
        nullptr,
        0);
    if (wideLength > 0) {
        std::wstring text(static_cast<std::size_t>(wideLength), L'\0');
        MultiByteToWideChar(
            CP_UTF8,
            MB_ERR_INVALID_CHARS,
            bytes.data(),
            static_cast<int>(bytes.size()),
            text.data(),
            wideLength);
        return text;
    }
    return std::wstring(bytes.begin(), bytes.end());
}

int fail(const std::wstring& message) {
    MessageBoxW(
        nullptr,
        message.c_str(),
        L"Window to Mac Setup",
        MB_OK | MB_ICONERROR | MB_TASKMODAL);
    return 1;
}

} // namespace

int WINAPI WinMain(
    HINSTANCE,
    HINSTANCE,
    PSTR,
    int) {
    const auto executable = modulePath();
    if (executable.empty()) {
        return fail(L"Unable to locate the installer executable.");
    }

    FileHandle source(CreateFileW(
        executable.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!source) {
        return fail(L"Unable to open the installer executable.");
    }

    LARGE_INTEGER executableSize{};
    if (!GetFileSizeEx(source.get(), &executableSize) ||
        executableSize.QuadPart < static_cast<LONGLONG>(sizeof(InstallerFooter))) {
        return fail(L"The installer package is incomplete.");
    }

    InstallerFooter footer{};
    LARGE_INTEGER footerOffset{};
    footerOffset.QuadPart =
        executableSize.QuadPart - static_cast<LONGLONG>(sizeof(InstallerFooter));
    if (!SetFilePointerEx(source.get(), footerOffset, nullptr, FILE_BEGIN)) {
        return fail(L"Unable to read the installer package.");
    }
    DWORD footerRead = 0;
    if (!ReadFile(
            source.get(),
            &footer,
            sizeof(footer),
            &footerRead,
            nullptr) ||
        footerRead != sizeof(footer) ||
        footer.magic != kFooterMagic ||
        footer.payloadSize == 0 ||
        footer.payloadSize > kMaximumPayloadBytes ||
        footer.payloadSize >
            static_cast<std::uint64_t>(footerOffset.QuadPart)) {
        return fail(L"This file is not a valid Window to Mac installer.");
    }

    std::array<wchar_t, MAX_PATH + 1> tempRoot{};
    const auto tempLength = GetTempPathW(
        static_cast<DWORD>(tempRoot.size()),
        tempRoot.data());
    if (tempLength == 0 || tempLength >= tempRoot.size()) {
        return fail(L"Unable to access the temporary folder.");
    }

    const auto workDirectory =
        std::wstring(tempRoot.data(), tempLength) +
        L"WindowToMac-Setup-" +
        std::to_wstring(GetCurrentProcessId()) +
        L"-" +
        std::to_wstring(GetTickCount64());
    if (!CreateDirectoryW(workDirectory.c_str(), nullptr)) {
        return fail(L"Unable to create a temporary installation folder.");
    }

    const auto archivePath = workDirectory + L"\\package.zip";
    const auto extractPath = workDirectory + L"\\package";
    const auto errorLogPath = workDirectory + L"\\installer-error.txt";
    CreateDirectoryW(extractPath.c_str(), nullptr);

    FileHandle archive(CreateFileW(
        archivePath.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!archive) {
        removeDirectoryRecursively(workDirectory);
        return fail(L"Unable to create the temporary package.");
    }

    LARGE_INTEGER payloadOffset{};
    payloadOffset.QuadPart =
        footerOffset.QuadPart - static_cast<LONGLONG>(footer.payloadSize);
    if (!SetFilePointerEx(source.get(), payloadOffset, nullptr, FILE_BEGIN)) {
        removeDirectoryRecursively(workDirectory);
        return fail(L"Unable to read the embedded installation package.");
    }

    std::array<BYTE, 64 * 1024> buffer{};
    auto remaining = footer.payloadSize;
    while (remaining > 0) {
        const auto requested = static_cast<DWORD>(
            remaining < buffer.size() ? remaining : buffer.size());
        DWORD read = 0;
        DWORD written = 0;
        if (!ReadFile(source.get(), buffer.data(), requested, &read, nullptr) ||
            read == 0 ||
            !WriteFile(archive.get(), buffer.data(), read, &written, nullptr) ||
            written != read) {
            removeDirectoryRecursively(workDirectory);
            return fail(L"Unable to unpack the embedded installation package.");
        }
        remaining -= read;
    }
    FlushFileBuffers(archive.get());
    archive.close();

    const auto powershell = [] {
        std::wstring buffer(MAX_PATH + 1, L'\0');
        const auto length = GetSystemDirectoryW(
            buffer.data(),
            static_cast<UINT>(buffer.size()));
        buffer.resize(length);
        return buffer +
            L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    }();

    const auto escapedArchive = escapePowerShellLiteral(archivePath);
    const auto escapedExtract = escapePowerShellLiteral(extractPath);
    const auto escapedInstall =
        escapePowerShellLiteral(extractPath + L"\\install.ps1");
    const auto escapedExe =
        escapePowerShellLiteral(extractPath + L"\\gesture_agent.exe");
    const auto escapedError = escapePowerShellLiteral(errorLogPath);
    const auto commandText =
        L"& { $ErrorActionPreference = 'Stop'; try { " +
        std::wstring(L"Expand-Archive -LiteralPath '") + escapedArchive +
        L"' -DestinationPath '" + escapedExtract + L"' -Force; " +
        L"& '" + escapedInstall + L"' -SourceExe '" + escapedExe +
        L"' -ShowInstallMessage -OpenSettings" +
        L" } catch { $_ | Out-String | Set-Content -LiteralPath '" +
        escapedError + L"' -Encoding UTF8; exit 1 } }";
    const auto commandLine =
        L"\"" + powershell +
        L"\" -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -Command \"" +
        commandText + L"\"";

    std::vector<wchar_t> mutableCommandLine(
        commandLine.begin(),
        commandLine.end());
    mutableCommandLine.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const auto launched = CreateProcessW(
        powershell.c_str(),
        mutableCommandLine.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_NO_WINDOW,
        nullptr,
        extractPath.c_str(),
        &startup,
        &process);

    auto exitCode = 1;
    if (launched) {
        WaitForSingleObject(process.hProcess, INFINITE);
        DWORD processExitCode = 1;
        GetExitCodeProcess(process.hProcess, &processExitCode);
        exitCode = static_cast<int>(processExitCode);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }

    std::wstring errorDetails;
    std::wstring diagnosticPath;
    if (exitCode != 0) {
        errorDetails = launched
            ? readErrorLog(errorLogPath)
            : L"Unable to start Windows PowerShell.";
        diagnosticPath =
            std::wstring(tempRoot.data(), tempLength) +
            L"WindowToMac-Setup-error.txt";
        const auto utf8Length = WideCharToMultiByte(
            CP_UTF8,
            0,
            errorDetails.data(),
            static_cast<int>(errorDetails.size()),
            nullptr,
            0,
            nullptr,
            nullptr);
        if (utf8Length > 0) {
            std::string utf8(static_cast<std::size_t>(utf8Length), '\0');
            WideCharToMultiByte(
                CP_UTF8,
                0,
                errorDetails.data(),
                static_cast<int>(errorDetails.size()),
                utf8.data(),
                utf8Length,
                nullptr,
                nullptr);
            FileHandle diagnostic(CreateFileW(
                diagnosticPath.c_str(),
                GENERIC_WRITE,
                FILE_SHARE_READ,
                nullptr,
                CREATE_ALWAYS,
                FILE_ATTRIBUTE_NORMAL,
                nullptr));
            if (diagnostic) {
                DWORD written = 0;
                WriteFile(
                    diagnostic.get(),
                    utf8.data(),
                    static_cast<DWORD>(utf8.size()),
                    &written,
                    nullptr);
            }
        }
    }

    removeDirectoryRecursively(workDirectory);
    if (exitCode != 0) {
        return fail(
            L"Window to Mac could not be installed.\n\n" +
            errorDetails +
            L"\n\nDiagnostic log:\n" +
            diagnosticPath);
    }
    return 0;
}
