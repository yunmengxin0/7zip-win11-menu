#define NOMINMAX
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include <tlhelp32.h>
#include <roapi.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <wrl/wrappers/corewrappers.h>
#include <windows.foundation.h>
#include <windows.foundation.collections.h>
#include <windows.applicationmodel.h>
#include <windows.management.deployment.h>
#include <windows.storage.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Setup.h"
#include "SetupVersion.h"

#ifndef APP_VER_STR
#define APP_VER_STR L"26.6.6.0"
#endif
#ifndef APP_PUBLISHER
#define APP_PUBLISHER L"CN=7-Zip Local Menu"
#endif
#ifndef APP_PACKAGE_NAME
#define APP_PACKAGE_NAME L"Local.SevenZip.ExplorerMenu"
#endif

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Wrappers::HString;
using Microsoft::WRL::Wrappers::HStringReference;

namespace Deployment = ABI::Windows::Management::Deployment;
namespace AppModel = ABI::Windows::ApplicationModel;
namespace Foundation = ABI::Windows::Foundation;
namespace Storage = ABI::Windows::Storage;

namespace
{

constexpr wchar_t kAppTitle[] = L"7-Zip Windows 11 右键菜单安装程序";

struct InstalledMsixInfo
{
    std::wstring fullName;
    std::wstring version;
    std::wstring installLocation;
};

struct ClassicInstallInfo
{
    std::wstring displayName;
    std::wstring displayVersion;
    std::wstring uninstallString;
    std::wstring installLocation;
};

struct CertDetails
{
    std::wstring thumbprint;
    std::wstring subject;
};

struct DeployResult
{
    bool ok = false;
    HRESULT hr = E_FAIL;
    std::wstring errorText;
};

std::wstring FormatHexHr(HRESULT hr)
{
    wchar_t buf[32] = {};
    swprintf_s(buf, L"0x%08X", static_cast<unsigned int>(hr));
    return buf;
}

std::wstring FormatWin32Error(DWORD code)
{
    LPWSTR msg = nullptr;
    DWORD len = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&msg), 0, nullptr);
    std::wstring out;
    if (len && msg)
    {
        out.assign(msg, len);
        while (!out.empty() && (out.back() == L'\r' || out.back() == L'\n' || out.back() == L' '))
            out.pop_back();
    }
    if (msg) LocalFree(msg);
    if (out.empty()) out = L"Win32 错误 " + std::to_wstring(code);
    return out;
}

std::wstring ToUpperHex(const BYTE* data, DWORD len)
{
    static constexpr wchar_t kHex[] = L"0123456789ABCDEF";
    std::wstring out;
    out.reserve(len * 2);
    for (DWORD i = 0; i < len; ++i)
    {
        out.push_back(kHex[(data[i] >> 4) & 0xF]);
        out.push_back(kHex[data[i] & 0xF]);
    }
    return out;
}

bool HexToBytes(const std::wstring& hex, std::vector<BYTE>& out)
{
    if (hex.empty() || (hex.size() % 2) != 0) return false;
    out.clear();
    out.reserve(hex.size() / 2);
    auto nibble = [](wchar_t c) -> int {
        if (c >= L'0' && c <= L'9') return c - L'0';
        if (c >= L'A' && c <= L'F') return 10 + (c - L'A');
        if (c >= L'a' && c <= L'f') return 10 + (c - L'a');
        return -1;
    };
    for (size_t i = 0; i < hex.size(); i += 2)
    {
        int hi = nibble(hex[i]);
        int lo = nibble(hex[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out.push_back(static_cast<BYTE>((hi << 4) | lo));
    }
    return true;
}

bool EqualsIgnoreCase(const std::wstring& a, const std::wstring& b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
    {
        if (towlower(a[i]) != towlower(b[i])) return false;
    }
    return true;
}

bool StartsWithIgnoreCase(const std::wstring& s, const std::wstring& prefix)
{
    if (s.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i)
    {
        if (towlower(s[i]) != towlower(prefix[i])) return false;
    }
    return true;
}

std::wstring Trim(const std::wstring& s)
{
    size_t start = 0;
    while (start < s.size() && iswspace(s[start])) ++start;
    size_t end = s.size();
    while (end > start && iswspace(s[end - 1])) --end;
    return s.substr(start, end - start);
}

void WriteCliLine(const std::wstring& line)
{
    std::wstring full = line + L"\r\n";
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD fileType = (hOut && hOut != INVALID_HANDLE_VALUE) ? GetFileType(hOut) : FILE_TYPE_UNKNOWN;
    if (fileType == FILE_TYPE_CHAR)
    {
        DWORD written = 0;
        WriteConsoleW(hOut, full.c_str(), static_cast<DWORD>(full.size()), &written, nullptr);
        return;
    }
    if (fileType == FILE_TYPE_PIPE || fileType == FILE_TYPE_DISK)
    {
        int utf8Len = WideCharToMultiByte(CP_UTF8, 0, full.c_str(), static_cast<int>(full.size()), nullptr, 0, nullptr, nullptr);
        if (utf8Len > 0)
        {
            std::string utf8(static_cast<size_t>(utf8Len), '\0');
            WideCharToMultiByte(CP_UTF8, 0, full.c_str(), static_cast<int>(full.size()), utf8.data(), utf8Len, nullptr, nullptr);
            DWORD written = 0;
            WriteFile(hOut, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
        }
    }
}

void InitCliConsole()
{
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD fileType = (hOut && hOut != INVALID_HANDLE_VALUE) ? GetFileType(hOut) : FILE_TYPE_UNKNOWN;
    if (fileType == FILE_TYPE_UNKNOWN)
    {
        AttachConsole(ATTACH_PARENT_PROCESS);
    }
}

std::wstring GetSelfExePath()
{
    std::wstring path(MAX_PATH, L'\0');
    for (;;)
    {
        DWORD len = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (len == 0) return {};
        if (len < path.size())
        {
            path.resize(len);
            return path;
        }
        path.resize(path.size() * 2);
    }
}

class TempDir
{
public:
    bool Create(std::wstring& err)
    {
        wchar_t base[MAX_PATH] = {};
        DWORD len = GetTempPathW(MAX_PATH, base);
        if (len == 0 || len >= MAX_PATH)
        {
            err = L"无法获取临时目录。";
            return false;
        }
        GUID guid = {};
        if (FAILED(CoCreateGuid(&guid)))
        {
            err = L"无法创建临时目录标识。";
            return false;
        }
        wchar_t guidStr[64] = {};
        StringFromGUID2(guid, guidStr, 64);
        path_ = std::wstring(base) + L"7ZipMenuSetup-" + guidStr;
        if (!CreateDirectoryW(path_.c_str(), nullptr))
        {
            err = L"创建临时目录失败：" + FormatWin32Error(GetLastError());
            path_.clear();
            return false;
        }
        return true;
    }

    ~TempDir()
    {
        if (!path_.empty())
            DeleteRecursive(path_);
    }

    const std::wstring& Path() const { return path_; }

private:
    static void DeleteRecursive(const std::wstring& dir)
    {
        WIN32_FIND_DATAW fd = {};
        HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE)
        {
            do
            {
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
                    continue;
                std::wstring child = dir + L"\\" + fd.cFileName;
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                    DeleteRecursive(child);
                else
                {
                    SetFileAttributesW(child.c_str(), FILE_ATTRIBUTE_NORMAL);
                    DeleteFileW(child.c_str());
                }
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        RemoveDirectoryW(dir.c_str());
    }

    std::wstring path_;
};

bool LoadEmbeddedResource(int resId, const BYTE*& data, DWORD& size)
{
    HRSRC hrsrc = FindResourceW(nullptr, MAKEINTRESOURCEW(resId), RT_RCDATA);
    if (!hrsrc) return false;
    HGLOBAL hglob = LoadResource(nullptr, hrsrc);
    if (!hglob) return false;
    data = static_cast<const BYTE*>(LockResource(hglob));
    size = SizeofResource(nullptr, hrsrc);
    return data != nullptr && size > 0;
}

bool WriteFileBytes(const std::wstring& path, const BYTE* data, DWORD size, std::wstring& err)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        err = L"写入文件失败：" + path + L" (" + FormatWin32Error(GetLastError()) + L")";
        return false;
    }
    DWORD total = 0;
    while (total < size)
    {
        DWORD written = 0;
        if (!WriteFile(h, data + total, size - total, &written, nullptr) || written == 0)
        {
            DWORD e = GetLastError();
            CloseHandle(h);
            err = L"写入文件内容失败：" + FormatWin32Error(e);
            return false;
        }
        total += written;
    }
    CloseHandle(h);
    return true;
}

bool ReadFileBytes(const std::wstring& path, std::vector<BYTE>& out, std::wstring& err)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        err = L"无法读取文件：" + path + L" (" + FormatWin32Error(GetLastError()) + L")";
        return false;
    }
    LARGE_INTEGER sz = {};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 64 * 1024 * 1024)
    {
        CloseHandle(h);
        err = L"证书文件大小无效。";
        return false;
    }
    out.resize(static_cast<size_t>(sz.QuadPart));
    DWORD readTotal = 0;
    while (readTotal < out.size())
    {
        DWORD n = 0;
        if (!ReadFile(h, out.data() + readTotal, static_cast<DWORD>(out.size() - readTotal), &n, nullptr) || n == 0)
        {
            DWORD e = GetLastError();
            CloseHandle(h);
            err = L"读取文件失败：" + FormatWin32Error(e);
            return false;
        }
        readTotal += n;
    }
    CloseHandle(h);
    return true;
}

bool ExtractCertDetails(PCCERT_CONTEXT ctx, CertDetails& details)
{
    BYTE hash[20] = {};
    DWORD hashLen = sizeof(hash);
    if (!CertGetCertificateContextProperty(ctx, CERT_SHA1_HASH_PROP_ID, hash, &hashLen) || hashLen != 20)
        return false;
    details.thumbprint = ToUpperHex(hash, hashLen);

    DWORD nameLen = CertNameToStrW(
        X509_ASN_ENCODING,
        &ctx->pCertInfo->Subject,
        CERT_X500_NAME_STR,
        nullptr,
        0);
    if (nameLen <= 1) return false;
    std::wstring subj(nameLen - 1, L'\0');
    CertNameToStrW(
        X509_ASN_ENCODING,
        &ctx->pCertInfo->Subject,
        CERT_X500_NAME_STR,
        subj.data(),
        nameLen);
    details.subject = subj;
    return true;
}

bool ParseCertBytes(const BYTE* bytes, DWORD size, CertDetails& details, std::wstring& err)
{
    PCCERT_CONTEXT ctx = CertCreateCertificateContext(X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, bytes, size);
    if (!ctx)
    {
        err = L"解析内置签名证书失败：" + FormatWin32Error(GetLastError());
        return false;
    }
    bool ok = ExtractCertDetails(ctx, details);
    CertFreeCertificateContext(ctx);
    if (!ok)
    {
        err = L"读取内置签名证书指纹或主体名称失败。";
        return false;
    }
    return true;
}

bool VerifyMsixSignerMatchesCert(const std::wstring& msixPath, const CertDetails& expected, std::wstring& err)
{
    WINTRUST_FILE_INFO fileInfo = {};
    fileInfo.cbStruct = sizeof(fileInfo);
    fileInfo.pcwszFilePath = msixPath.c_str();

    WINTRUST_DATA data = {};
    data.cbStruct = sizeof(data);
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &fileInfo;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    data.dwProvFlags = WTD_REVOCATION_CHECK_NONE;

    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    // Even if the self-signed cert is not yet trusted, WinVerifyTrust populates
    // the provider state via AppxSip.dll so we can inspect the MSIX signer certificate.
    WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);

    CertDetails actual;
    bool extracted = false;
    if (data.hWVTStateData)
    {
        CRYPT_PROVIDER_DATA* provData = WTHelperProvDataFromStateData(data.hWVTStateData);
        if (provData)
        {
            CRYPT_PROVIDER_SGNR* signer = WTHelperGetProvSignerFromChain(provData, 0, FALSE, 0);
            if (signer)
            {
                CRYPT_PROVIDER_CERT* provCert = WTHelperGetProvCertFromChain(signer, 0);
                if (provCert && provCert->pCert)
                    extracted = ExtractCertDetails(provCert->pCert, actual);
            }
        }
    }

    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);

    if (!extracted)
    {
        err = L"未能从 MSIX 签名中提取签名证书。";
        return false;
    }
    if (!EqualsIgnoreCase(actual.thumbprint, expected.thumbprint) ||
        actual.subject != expected.subject ||
        expected.subject != APP_PUBLISHER)
    {
        err = L"安装包签名与随附证书不匹配，已中止安装。";
        return false;
    }
    return true;
}

bool IsCertTrustedInTrustedPeople(const std::wstring& thumbprintHex)
{
    std::vector<BYTE> hash;
    if (!HexToBytes(thumbprintHex, hash) || hash.size() != 20)
        return false;

    HCERTSTORE store = CertOpenStore(
        CERT_STORE_PROV_SYSTEM_W,
        0,
        0,
        CERT_SYSTEM_STORE_LOCAL_MACHINE | CERT_STORE_READONLY_FLAG,
        L"TrustedPeople");
    if (!store) return false;

    CRYPT_HASH_BLOB blob = { static_cast<DWORD>(hash.size()), hash.data() };
    PCCERT_CONTEXT found = CertFindCertificateInStore(
        store,
        X509_ASN_ENCODING | PKCS_7_ASN_ENCODING,
        0,
        CERT_FIND_SHA1_HASH,
        &blob,
        nullptr);
    if (found) CertFreeCertificateContext(found);
    CertCloseStore(store, 0);
    return found != nullptr;
}

bool VerifyMsixTrust(const std::wstring& msixPath, DWORD& trustStatus)
{
    WINTRUST_FILE_INFO fileInfo = {};
    fileInfo.cbStruct = sizeof(fileInfo);
    fileInfo.pcwszFilePath = msixPath.c_str();

    WINTRUST_DATA data = {};
    data.cbStruct = sizeof(data);
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &fileInfo;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    data.dwProvFlags = WTD_REVOCATION_CHECK_NONE;

    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    LONG status = WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);
    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);

    trustStatus = static_cast<DWORD>(status);
    return status == ERROR_SUCCESS;
}

int RunTrustCertElevated(const std::wstring& cerPath, const std::wstring& expectedThumbprint)
{
    std::vector<BYTE> bytes;
    std::wstring err;
    if (!ReadFileBytes(cerPath, bytes, err))
        return 10;

    PCCERT_CONTEXT ctx = CertCreateCertificateContext(
        X509_ASN_ENCODING | PKCS_7_ASN_ENCODING,
        bytes.data(),
        static_cast<DWORD>(bytes.size()));
    if (!ctx) return 11;

    CertDetails details;
    bool ok = ExtractCertDetails(ctx, details);
    if (!ok || !EqualsIgnoreCase(details.thumbprint, expectedThumbprint) || details.subject != APP_PUBLISHER)
    {
        CertFreeCertificateContext(ctx);
        return 12;
    }

    HCERTSTORE store = CertOpenStore(
        CERT_STORE_PROV_SYSTEM_W,
        0,
        0,
        CERT_SYSTEM_STORE_LOCAL_MACHINE,
        L"TrustedPeople");
    if (!store)
    {
        CertFreeCertificateContext(ctx);
        return 13;
    }

    BOOL added = CertAddCertificateContextToStore(store, ctx, CERT_STORE_ADD_REPLACE_EXISTING, nullptr);
    CertFreeCertificateContext(ctx);
    CertCloseStore(store, 0);
    return added ? 0 : 14;
}

int RunUntrustCertElevated(const std::wstring& thumbprintHex)
{
    std::vector<BYTE> hash;
    if (!HexToBytes(thumbprintHex, hash) || hash.size() != 20)
        return 20;

    HCERTSTORE store = CertOpenStore(
        CERT_STORE_PROV_SYSTEM_W,
        0,
        0,
        CERT_SYSTEM_STORE_LOCAL_MACHINE,
        L"TrustedPeople");
    if (!store) return 21;

    CRYPT_HASH_BLOB blob = { static_cast<DWORD>(hash.size()), hash.data() };
    PCCERT_CONTEXT found = CertFindCertificateInStore(
        store,
        X509_ASN_ENCODING | PKCS_7_ASN_ENCODING,
        0,
        CERT_FIND_SHA1_HASH,
        &blob,
        nullptr);
    if (!found)
    {
        CertCloseStore(store, 0);
        return 0; // Already removed
    }

    CertDetails details;
    if (!ExtractCertDetails(found, details) || details.subject != APP_PUBLISHER)
    {
        CertFreeCertificateContext(found);
        CertCloseStore(store, 0);
        return 22;
    }

    // CertDeleteCertificateFromStore always frees the context.
    BOOL deleted = CertDeleteCertificateFromStore(found);
    CertCloseStore(store, 0);
    return deleted ? 0 : 23;
}

bool RunElevatedSelfHelper(const std::wstring& args, DWORD& exitCode, std::wstring& err)
{
    std::wstring exe = GetSelfExePath();
    if (exe.empty())
    {
        err = L"无法定位安装程序路径。";
        return false;
    }

    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_HIDE;

    if (!ShellExecuteExW(&sei))
    {
        DWORD e = GetLastError();
        if (e == ERROR_CANCELLED)
            err = L"你取消了管理员权限授权，证书未导入。";
        else
            err = L"请求管理员权限失败：" + FormatWin32Error(e);
        return false;
    }

    if (sei.hProcess)
    {
        WaitForSingleObject(sei.hProcess, INFINITE);
        GetExitCodeProcess(sei.hProcess, &exitCode);
        CloseHandle(sei.hProcess);
        return true;
    }
    exitCode = 1;
    return false;
}

std::wstring ReadRegString(HKEY root, const std::wstring& subKey, const wchar_t* valueName, REGSAM extraFlags)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subKey.c_str(), 0, KEY_READ | extraFlags, &key) != ERROR_SUCCESS)
        return {};
    DWORD type = 0;
    DWORD cb = 0;
    if (RegQueryValueExW(key, valueName, nullptr, &type, nullptr, &cb) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ) || cb < sizeof(wchar_t))
    {
        RegCloseKey(key);
        return {};
    }
    std::wstring val(cb / sizeof(wchar_t), L'\0');
    if (RegQueryValueExW(key, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(val.data()), &cb) != ERROR_SUCCESS)
    {
        RegCloseKey(key);
        return {};
    }
    RegCloseKey(key);
    while (!val.empty() && val.back() == L'\0') val.pop_back();
    if (type == REG_EXPAND_SZ)
    {
        DWORD need = ExpandEnvironmentStringsW(val.c_str(), nullptr, 0);
        if (need > 1)
        {
            std::wstring expanded(need - 1, L'\0');
            ExpandEnvironmentStringsW(val.c_str(), expanded.data(), need);
            return expanded;
        }
    }
    return val;
}

std::vector<ClassicInstallInfo> DetectClassicSevenZip()
{
    std::vector<ClassicInstallInfo> results;
    struct RootScan
    {
        HKEY root;
        REGSAM flags;
    };
    const RootScan scans[] = {
        { HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY },
        { HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY },
        { HKEY_CURRENT_USER, 0 },
    };

    const std::wstring uninstallBase = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
    for (const auto& scan : scans)
    {
        HKEY baseKey = nullptr;
        if (RegOpenKeyExW(scan.root, uninstallBase.c_str(), 0, KEY_READ | scan.flags, &baseKey) != ERROR_SUCCESS)
            continue;

        for (DWORD idx = 0;; ++idx)
        {
            wchar_t subName[256] = {};
            DWORD subLen = 256;
            LONG r = RegEnumKeyExW(baseKey, idx, subName, &subLen, nullptr, nullptr, nullptr, nullptr);
            if (r == ERROR_NO_MORE_ITEMS) break;
            if (r != ERROR_SUCCESS) continue;

            std::wstring fullKey = uninstallBase + L"\\" + subName;
            std::wstring disp = ReadRegString(scan.root, fullKey, L"DisplayName", scan.flags);
            std::wstring uninst = ReadRegString(scan.root, fullKey, L"UninstallString", scan.flags);
            std::wstring loc = ReadRegString(scan.root, fullKey, L"InstallLocation", scan.flags);
            std::wstring ver = ReadRegString(scan.root, fullKey, L"DisplayVersion", scan.flags);

            bool isClassic = false;
            if (EqualsIgnoreCase(subName, L"7-Zip"))
            {
                isClassic = true;
            }
            else if (StartsWithIgnoreCase(disp, L"7-Zip ") || EqualsIgnoreCase(disp, L"7-Zip"))
            {
                if (!StartsWithIgnoreCase(disp, L"7-Zip Windows 11 Menu"))
                    isClassic = true;
            }

            if (isClassic && (!uninst.empty() || !loc.empty()))
            {
                bool dup = false;
                for (const auto& existing : results)
                {
                    if (EqualsIgnoreCase(existing.uninstallString, uninst) &&
                        EqualsIgnoreCase(existing.displayName, disp))
                    {
                        dup = true;
                        break;
                    }
                }
                if (!dup)
                {
                    ClassicInstallInfo info;
                    info.displayName = disp.empty() ? L"7-Zip (旧版)" : disp;
                    info.displayVersion = ver;
                    info.uninstallString = uninst;
                    info.installLocation = loc;
                    results.push_back(std::move(info));
                }
            }
        }
        RegCloseKey(baseKey);
    }

    if (results.empty())
    {
        const wchar_t* fallbackPaths[] = {
            L"%ProgramFiles%\\7-Zip\\7zFM.exe",
            L"%ProgramFiles(x86)%\\7-Zip\\7zFM.exe",
        };
        for (const wchar_t* raw : fallbackPaths)
        {
            wchar_t expanded[MAX_PATH] = {};
            if (ExpandEnvironmentStringsW(raw, expanded, MAX_PATH) > 0 &&
                GetFileAttributesW(expanded) != INVALID_FILE_ATTRIBUTES)
            {
                std::wstring dir = expanded;
                size_t slash = dir.find_last_of(L'\\');
                if (slash != std::wstring::npos) dir.resize(slash);
                ClassicInstallInfo info;
                info.displayName = L"原版 7-Zip 目录残留";
                info.installLocation = dir;
                std::wstring uninstExe = dir + L"\\Uninstall.exe";
                if (GetFileAttributesW(uninstExe.c_str()) != INVALID_FILE_ATTRIBUTES)
                    info.uninstallString = L"\"" + uninstExe + L"\"";
                results.push_back(std::move(info));
            }
        }
    }
    return results;
}

bool IsProcessElevated()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    TOKEN_ELEVATION elev = {};
    DWORD cb = sizeof(elev);
    bool elevated = GetTokenInformation(token, TokenElevation, &elev, sizeof(elev), &cb) && elev.TokenIsElevated != 0;
    CloseHandle(token);
    return elevated;
}

bool CheckWindows11OrLater(std::wstring& osDesc)
{
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    auto rtlGetVersion = ntdll ? reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion")) : nullptr;
    if (!rtlGetVersion)
    {
        osDesc = L"未知";
        return true;
    }
    RTL_OSVERSIONINFOW ver = {};
    ver.dwOSVersionInfoSize = sizeof(ver);
    if (rtlGetVersion(&ver) != 0)
    {
        osDesc = L"未知";
        return true;
    }
    osDesc = std::to_wstring(ver.dwMajorVersion) + L"." + std::to_wstring(ver.dwMinorVersion) +
             L"." + std::to_wstring(ver.dwBuildNumber);
    return ver.dwMajorVersion > 10 || (ver.dwMajorVersion == 10 && ver.dwBuildNumber >= 22000);
}

void SplitCommandLinePath(const std::wstring& cmdRaw, std::wstring& file, std::wstring& params)
{
    std::wstring cmd = Trim(cmdRaw);
    file.clear();
    params.clear();
    if (cmd.empty()) return;

    if (cmd.front() == L'"')
    {
        size_t close = cmd.find(L'"', 1);
        if (close != std::wstring::npos)
        {
            file = cmd.substr(1, close - 1);
            params = Trim(cmd.substr(close + 1));
        }
        else
        {
            file = cmd.substr(1);
        }
        return;
    }

    auto isExistingFile = [](const std::wstring& candidate) -> bool {
        DWORD attr = GetFileAttributesW(candidate.c_str());
        return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
    };

    // Unquoted full path with spaces (e.g. C:\Program Files\7-Zip\Uninstall.exe)
    if (isExistingFile(cmd))
    {
        file = cmd;
        return;
    }

    // Try progressively longer prefixes ending before spaces to handle unquoted paths + args.
    size_t pos = 0;
    while ((pos = cmd.find(L' ', pos)) != std::wstring::npos)
    {
        std::wstring cand = Trim(cmd.substr(0, pos));
        if (!cand.empty() && isExistingFile(cand))
        {
            file = cand;
            params = Trim(cmd.substr(pos + 1));
            return;
        }
        ++pos;
    }

    // Fallback: match ".exe " boundary (e.g. MsiExec.exe /X{GUID}) or first space.
    std::wstring lower = cmd;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
    size_t exePos = lower.find(L".exe ");
    if (exePos != std::wstring::npos)
    {
        file = Trim(cmd.substr(0, exePos + 4));
        params = Trim(cmd.substr(exePos + 5));
        return;
    }

    size_t sp = cmd.find(L' ');
    if (sp != std::wstring::npos)
    {
        file = cmd.substr(0, sp);
        params = Trim(cmd.substr(sp + 1));
    }
    else
    {
        file = cmd;
    }
}

bool LaunchClassicUninstaller(const ClassicInstallInfo& info, std::wstring& err)
{
    std::wstring cmd = Trim(info.uninstallString);
    if (cmd.empty())
    {
        err = L"未找到该旧版 7-Zip 的卸载程序，请先在系统“已安装的应用”中手动卸载。";
        return false;
    }

    std::wstring file;
    std::wstring params;
    SplitCommandLinePath(cmd, file, params);

    // MSI uninstall strings often store /I{GUID} or -I{GUID} instead of /X{GUID}.
    if (StartsWithIgnoreCase(file, L"MsiExec") || file.find(L"msiexec.exe") != std::wstring::npos ||
        file.find(L"MsiExec.exe") != std::wstring::npos)
    {
        for (const wchar_t* pat : { L"/I", L"/i", L"-I", L"-i" })
        {
            size_t pos = params.find(pat);
            if (pos != std::wstring::npos)
            {
                params[pos + 1] = L'X';
                break;
            }
        }
    }

    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = file.c_str();
    sei.lpParameters = params.empty() ? nullptr : params.c_str();
    sei.nShow = SW_SHOWNORMAL;

    if (!ShellExecuteExW(&sei))
    {
        DWORD e = GetLastError();
        if (e == ERROR_CANCELLED)
            err = L"已取消卸载旧版 7-Zip。";
        else
            err = L"启动旧版 7-Zip 卸载程序失败：" + FormatWin32Error(e);
        return false;
    }
    if (sei.hProcess)
    {
        WaitForSingleObject(sei.hProcess, INFINITE);
        CloseHandle(sei.hProcess);
    }
    return true;
}

template <typename Fn>
void RunOnMtaThread(Fn&& fn)
{
    struct Context
    {
        Fn* fn;
    } ctx{ &fn };

    HANDLE thread = CreateThread(
        nullptr,
        0,
        [](LPVOID param) -> DWORD {
            auto* c = static_cast<Context*>(param);
            HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
            (*c->fn)();
            if (SUCCEEDED(hr)) RoUninitialize();
            return 0;
        },
        &ctx,
        0,
        nullptr);
    if (thread)
    {
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
    else
    {
        fn();
    }
}

using DeployOp = Foundation::IAsyncOperationWithProgress<Deployment::DeploymentResult*, Deployment::DeploymentProgress>;
using DeployCompletedHandler = Foundation::IAsyncOperationWithProgressCompletedHandler<Deployment::DeploymentResult*, Deployment::DeploymentProgress>;

DeployResult WaitDeploymentOperation(DeployOp* op)
{
    DeployResult res;
    if (!op)
    {
        res.errorText = L"部署操作对象为空。";
        return res;
    }

    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!done)
    {
        res.hr = HRESULT_FROM_WIN32(GetLastError());
        res.errorText = L"创建等待事件失败。";
        return res;
    }

    auto handler = Callback<DeployCompletedHandler>(
        [done](DeployOp*, Foundation::AsyncStatus) -> HRESULT {
            SetEvent(done);
            return S_OK;
        });

    HRESULT hr = op->put_Completed(handler.Get());
    if (FAILED(hr))
    {
        CloseHandle(done);
        res.hr = hr;
        res.errorText = L"注册部署完成回调失败 (" + FormatHexHr(hr) + L")。";
        return res;
    }

    WaitForSingleObject(done, INFINITE);
    CloseHandle(done);

    ComPtr<Foundation::IAsyncInfo> asyncInfo;
    Foundation::AsyncStatus status = Foundation::AsyncStatus::Error;
    if (SUCCEEDED(op->QueryInterface(IID_PPV_ARGS(&asyncInfo))))
        asyncInfo->get_Status(&status);

    ComPtr<Deployment::IDeploymentResult> depRes;
    HRESULT getResHr = op->GetResults(&depRes);
    if (status == Foundation::AsyncStatus::Completed && SUCCEEDED(getResHr))
    {
        res.ok = true;
        res.hr = S_OK;
        return res;
    }

    HRESULT extHr = E_FAIL;
    std::wstring errText;
    if (depRes)
    {
        depRes->get_ExtendedErrorCode(&extHr);
        HString hErr;
        if (SUCCEEDED(depRes->get_ErrorText(hErr.GetAddressOf())) && hErr.IsValid())
        {
            UINT32 len = 0;
            const wchar_t* raw = hErr.GetRawBuffer(&len);
            if (raw && len) errText.assign(raw, len);
        }
    }
    if (extHr == E_FAIL && asyncInfo)
        asyncInfo->get_ErrorCode(&extHr);
    if (extHr == E_FAIL)
        extHr = FAILED(getResHr) ? getResHr : E_FAIL;

    res.ok = false;
    res.hr = extHr;
    res.errorText = errText.empty() ? (L"Windows 应用部署失败 (" + FormatHexHr(extHr) + L")。") : errText;
    return res;
}

std::vector<InstalledMsixInfo> QueryInstalledPackagesMta()
{
    std::vector<InstalledMsixInfo> list;
    ComPtr<IInspectable> insp;
    HStringReference pmClass(RuntimeClass_Windows_Management_Deployment_PackageManager);
    if (FAILED(RoActivateInstance(pmClass.Get(), &insp))) return list;

    ComPtr<Deployment::IPackageManager> pm;
    if (FAILED(insp.As(&pm))) return list;

    HStringReference pkgName(APP_PACKAGE_NAME);
    HStringReference pubName(APP_PUBLISHER);
    ComPtr<Foundation::Collections::IIterable<AppModel::Package*>> iterable;
    if (FAILED(pm->FindPackagesByUserSecurityIdNamePublisher(nullptr, pkgName.Get(), pubName.Get(), &iterable)) || !iterable)
        return list;

    ComPtr<Foundation::Collections::IIterator<AppModel::Package*>> it;
    if (FAILED(iterable->First(&it)) || !it) return list;

    boolean hasCurrent = FALSE;
    while (SUCCEEDED(it->get_HasCurrent(&hasCurrent)) && hasCurrent)
    {
        ComPtr<AppModel::IPackage> pkg;
        if (SUCCEEDED(it->get_Current(&pkg)) && pkg)
        {
            ComPtr<AppModel::IPackageId> id;
            if (SUCCEEDED(pkg->get_Id(&id)) && id)
            {
                InstalledMsixInfo info;
                HString full;
                if (SUCCEEDED(id->get_FullName(full.GetAddressOf())) && full.IsValid())
                    info.fullName = full.GetRawBuffer(nullptr);
                AppModel::PackageVersion v = {};
                if (SUCCEEDED(id->get_Version(&v)))
                {
                    info.version = std::to_wstring(v.Major) + L"." + std::to_wstring(v.Minor) +
                                   L"." + std::to_wstring(v.Build) + L"." + std::to_wstring(v.Revision);
                }
                ComPtr<Storage::IStorageFolder> folder;
                ComPtr<Storage::IStorageItem> item;
                if (SUCCEEDED(pkg->get_InstalledLocation(&folder)) && folder && SUCCEEDED(folder.As(&item)))
                {
                    HString loc;
                    if (SUCCEEDED(item->get_Path(loc.GetAddressOf())) && loc.IsValid())
                        info.installLocation = loc.GetRawBuffer(nullptr);
                }
                if (!info.fullName.empty())
                    list.push_back(std::move(info));
            }
        }
        if (FAILED(it->MoveNext(&hasCurrent)) || !hasCurrent) break;
    }
    return list;
}

std::vector<InstalledMsixInfo> QueryInstalledPackages()
{
    std::vector<InstalledMsixInfo> result;
    RunOnMtaThread([&]() { result = QueryInstalledPackagesMta(); });
    return result;
}

DeployResult InstallMsixPackage(const std::wstring& msixPath)
{
    DeployResult result;
    RunOnMtaThread([&]() {
        ComPtr<IInspectable> insp;
        HStringReference pmClass(RuntimeClass_Windows_Management_Deployment_PackageManager);
        HRESULT hr = RoActivateInstance(pmClass.Get(), &insp);
        if (FAILED(hr))
        {
            result.hr = hr;
            result.errorText = L"初始化 Windows PackageManager 失败 (" + FormatHexHr(hr) + L")。";
            return;
        }
        ComPtr<Deployment::IPackageManager> pm;
        hr = insp.As(&pm);
        if (FAILED(hr))
        {
            result.hr = hr;
            result.errorText = L"获取 IPackageManager 接口失败 (" + FormatHexHr(hr) + L")。";
            return;
        }

        wchar_t urlBuf[4096] = {};
        DWORD urlLen = 4096;
        hr = UrlCreateFromPathW(msixPath.c_str(), urlBuf, &urlLen, 0);
        if (FAILED(hr))
        {
            result.hr = hr;
            result.errorText = L"构造安装包 URI 失败 (" + FormatHexHr(hr) + L")。";
            return;
        }

        ComPtr<Foundation::IUriRuntimeClassFactory> uriFactory;
        HStringReference uriClass(RuntimeClass_Windows_Foundation_Uri);
        hr = RoGetActivationFactory(uriClass.Get(), IID_PPV_ARGS(&uriFactory));
        if (FAILED(hr))
        {
            result.hr = hr;
            result.errorText = L"获取 Uri 工厂失败 (" + FormatHexHr(hr) + L")。";
            return;
        }

        HString uriStr;
        hr = uriStr.Set(urlBuf);
        ComPtr<Foundation::IUriRuntimeClass> uri;
        if (SUCCEEDED(hr))
            hr = uriFactory->CreateUri(uriStr.Get(), &uri);
        if (FAILED(hr) || !uri)
        {
            result.hr = hr;
            result.errorText = L"创建安装包 URI 失败 (" + FormatHexHr(hr) + L")。";
            return;
        }

        ComPtr<DeployOp> op;
        auto options = static_cast<Deployment::DeploymentOptions>(
            Deployment::DeploymentOptions_ForceTargetApplicationShutdown |
            Deployment::DeploymentOptions_ForceUpdateFromAnyVersion);
        hr = pm->AddPackageAsync(uri.Get(), nullptr, options, &op);
        if (FAILED(hr))
        {
            result.hr = hr;
            result.errorText = L"启动 MSIX 安装失败 (" + FormatHexHr(hr) + L")。";
            return;
        }
        result = WaitDeploymentOperation(op.Get());
    });
    return result;
}

DeployResult UninstallMsixPackages()
{
    DeployResult result;
    result.ok = true;
    result.hr = S_OK;

    RunOnMtaThread([&]() {
        auto pkgs = QueryInstalledPackagesMta();
        if (pkgs.empty()) return;

        ComPtr<IInspectable> insp;
        HStringReference pmClass(RuntimeClass_Windows_Management_Deployment_PackageManager);
        HRESULT hr = RoActivateInstance(pmClass.Get(), &insp);
        if (FAILED(hr))
        {
            result.ok = false;
            result.hr = hr;
            result.errorText = L"初始化 PackageManager 失败 (" + FormatHexHr(hr) + L")。";
            return;
        }
        ComPtr<Deployment::IPackageManager> pm;
        hr = insp.As(&pm);
        if (FAILED(hr))
        {
            result.ok = false;
            result.hr = hr;
            result.errorText = L"获取 IPackageManager 失败 (" + FormatHexHr(hr) + L")。";
            return;
        }

        for (const auto& pkg : pkgs)
        {
            HString full;
            full.Set(pkg.fullName.c_str());
            ComPtr<DeployOp> op;
            hr = pm->RemovePackageAsync(full.Get(), &op);
            if (FAILED(hr))
            {
                result.ok = false;
                result.hr = hr;
                result.errorText = L"启动卸载失败 (" + FormatHexHr(hr) + L")。";
                return;
            }
            result = WaitDeploymentOperation(op.Get());
            if (!result.ok) return;
        }
    });
    return result;
}

void RestartExplorerShell()
{
    // Prefer graceful shell shutdown so taskbar/Explorer state is saved cleanly.
    std::vector<HANDLE> explorerProcs;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE)
    {
        PROCESSENTRY32W pe = {};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe))
        {
            do
            {
                if (EqualsIgnoreCase(pe.szExeFile, L"explorer.exe"))
                {
                    HANDLE proc = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
                    if (proc) explorerProcs.push_back(proc);
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }

    HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (tray)
        PostMessageW(tray, 0x05B4, 0, 0); // WM_USER + 436: graceful Explorer exit

    if (!explorerProcs.empty())
    {
        DWORD count = static_cast<DWORD>(std::min<size_t>(explorerProcs.size(), MAXIMUM_WAIT_OBJECTS));
        DWORD waitRes = WaitForMultipleObjects(count, explorerProcs.data(), TRUE, 2500);
        if (waitRes == WAIT_TIMEOUT)
        {
            for (HANDLE proc : explorerProcs)
                TerminateProcess(proc, 1);
            WaitForMultipleObjects(count, explorerProcs.data(), TRUE, 1500);
        }
        for (HANDLE proc : explorerProcs)
            CloseHandle(proc);
    }

    Sleep(800);

    // Ensure explorer is running even if AutoRestartShell is disabled.
    bool running = false;
    HANDLE snap2 = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap2 != INVALID_HANDLE_VALUE)
    {
        PROCESSENTRY32W pe = {};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap2, &pe))
        {
            do
            {
                if (EqualsIgnoreCase(pe.szExeFile, L"explorer.exe"))
                {
                    running = true;
                    break;
                }
            } while (Process32NextW(snap2, &pe));
        }
        CloseHandle(snap2);
    }
    if (!running)
        ShellExecuteW(nullptr, nullptr, L"explorer.exe", nullptr, nullptr, SW_SHOWNORMAL);
}

void LaunchInstalledSevenZip()
{
    auto pkgs = QueryInstalledPackages();
    if (!pkgs.empty() && !pkgs[0].installLocation.empty())
    {
        std::wstring fm = pkgs[0].installLocation + L"\\7zFM.exe";
        ShellExecuteW(nullptr, L"open", fm.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

void ShowErrorDialog(const std::wstring& instruction, const std::wstring& content)
{
    TASKDIALOGCONFIG cfg = {};
    cfg.cbSize = sizeof(cfg);
    cfg.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
    cfg.dwCommonButtons = TDCBF_OK_BUTTON;
    cfg.pszWindowTitle = kAppTitle;
    cfg.pszMainIcon = TD_ERROR_ICON;
    cfg.pszMainInstruction = instruction.c_str();
    cfg.pszContent = content.c_str();
    TaskDialogIndirect(&cfg, nullptr, nullptr, nullptr);
}

void ShowInfoDialog(const std::wstring& instruction, const std::wstring& content)
{
    TASKDIALOGCONFIG cfg = {};
    cfg.cbSize = sizeof(cfg);
    cfg.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
    cfg.dwCommonButtons = TDCBF_OK_BUTTON;
    cfg.pszWindowTitle = kAppTitle;
    cfg.pszMainIcon = TD_INFORMATION_ICON;
    cfg.pszMainInstruction = instruction.c_str();
    cfg.pszContent = content.c_str();
    TaskDialogIndirect(&cfg, nullptr, nullptr, nullptr);
}

bool ExtractAndVerifyPayloads(TempDir& temp, std::wstring& msixPath, std::wstring& cerPath, CertDetails& certDetails, std::wstring& err)
{
    const BYTE* msixData = nullptr;
    DWORD msixSize = 0;
    const BYTE* certData = nullptr;
    DWORD certSize = 0;
    if (!LoadEmbeddedResource(IDR_MSIX, msixData, msixSize) ||
        !LoadEmbeddedResource(IDR_CERT, certData, certSize))
    {
        err = L"安装程序内置资源损坏或不完整。";
        return false;
    }

    if (!ParseCertBytes(certData, certSize, certDetails, err))
        return false;

    if (!temp.Create(err))
        return false;

    msixPath = temp.Path() + L"\\7-Zip-Menu-x64.msix";
    cerPath = temp.Path() + L"\\7-Zip-Menu.cer";
    if (!WriteFileBytes(msixPath, msixData, msixSize, err))
        return false;
    if (!WriteFileBytes(cerPath, certData, certSize, err))
        return false;

    if (!VerifyMsixSignerMatchesCert(msixPath, certDetails, err))
        return false;

    return true;
}

class SingleInstanceGuard
{
public:
    bool Acquire()
    {
        h_ = CreateMutexW(nullptr, FALSE, L"Local\\SevenZipWin11MenuSetupMutex");
        if (!h_) return true;
        if (GetLastError() == ERROR_ALREADY_EXISTS)
        {
            CloseHandle(h_);
            h_ = nullptr;
            return false;
        }
        return true;
    }

    ~SingleInstanceGuard()
    {
        if (h_) CloseHandle(h_);
    }

private:
    HANDLE h_ = nullptr;
};

struct ProgressTaskState
{
    std::wstring instruction;
    std::wstring statusText;
    bool (*workFn)(ProgressTaskState* state, void* userData, std::wstring& err) = nullptr;
    void* userData = nullptr;
    bool ok = false;
    std::wstring err;
    HANDLE thread = nullptr;
    CRITICAL_SECTION lock = {};
    bool statusDirty = false;
    std::wstring pendingStatus;
    volatile LONG done = 0;
    bool closing = false;
};

void SetProgressStatus(ProgressTaskState* state, const wchar_t* text)
{
    if (!state || !text) return;
    EnterCriticalSection(&state->lock);
    state->pendingStatus = text;
    state->statusDirty = true;
    LeaveCriticalSection(&state->lock);
}

HRESULT CALLBACK ProgressDialogCallback(HWND hwnd, UINT msg, WPARAM, LPARAM, LONG_PTR lpRefData)
{
    auto* state = reinterpret_cast<ProgressTaskState*>(lpRefData);
    if (!state) return S_OK;

    if (msg == TDN_CREATED)
    {
        // Disable close button while deployment runs to avoid half-finished UI state.
        HMENU sysMenu = GetSystemMenu(hwnd, FALSE);
        if (sysMenu) EnableMenuItem(sysMenu, SC_CLOSE, MF_BYCOMMAND | MF_GRAYED);
        SendMessageW(hwnd, TDM_SET_PROGRESS_BAR_MARQUEE, TRUE, 30);

        state->thread = CreateThread(
            nullptr,
            0,
            [](LPVOID p) -> DWORD {
                auto* s = static_cast<ProgressTaskState*>(p);
                HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                s->ok = s->workFn(s, s->userData, s->err);
                if (SUCCEEDED(hr)) CoUninitialize();
                InterlockedExchange(&s->done, 1);
                return 0;
            },
            state,
            0,
            nullptr);
        if (!state->thread)
        {
            state->ok = false;
            state->err = L"无法启动安装工作线程。";
            InterlockedExchange(&state->done, 1);
        }
    }
    else if (msg == TDN_TIMER)
    {
        std::wstring nextStatus;
        bool hasStatus = false;
        EnterCriticalSection(&state->lock);
        if (state->statusDirty)
        {
            nextStatus = state->pendingStatus;
            state->statusDirty = false;
            hasStatus = true;
        }
        LeaveCriticalSection(&state->lock);

        if (hasStatus)
            SendMessageW(hwnd, TDM_UPDATE_ELEMENT_TEXT, TDE_CONTENT, reinterpret_cast<LPARAM>(nextStatus.c_str()));

        if (InterlockedCompareExchange(&state->done, 0, 0) != 0 && !state->closing)
        {
            state->closing = true;
            SendMessageW(hwnd, TDM_CLICK_BUTTON, IDOK, 0);
        }
    }
    return S_OK;
}

bool RunWithProgressDialog(
    const std::wstring& instruction,
    const std::wstring& initialStatus,
    bool (*workFn)(ProgressTaskState* state, void* userData, std::wstring& err),
    void* userData,
    std::wstring& err)
{
    ProgressTaskState state;
    InitializeCriticalSection(&state.lock);
    state.instruction = instruction;
    state.statusText = initialStatus;
    state.workFn = workFn;
    state.userData = userData;

    TASKDIALOGCONFIG cfg = {};
    cfg.cbSize = sizeof(cfg);
    cfg.hInstance = GetModuleHandleW(nullptr);
    cfg.dwFlags = TDF_SHOW_MARQUEE_PROGRESS_BAR | TDF_CALLBACK_TIMER | TDF_SIZE_TO_CONTENT;
    cfg.dwCommonButtons = 0;
    cfg.pszWindowTitle = kAppTitle;
    cfg.pszMainIcon = MAKEINTRESOURCEW(IDI_APP_ICON);
    cfg.pszMainInstruction = state.instruction.c_str();
    cfg.pszContent = state.statusText.c_str();
    cfg.pfCallback = ProgressDialogCallback;
    cfg.lpCallbackData = reinterpret_cast<LONG_PTR>(&state);

    TaskDialogIndirect(&cfg, nullptr, nullptr, nullptr);
    if (state.thread)
    {
        WaitForSingleObject(state.thread, INFINITE);
        CloseHandle(state.thread);
    }
    DeleteCriticalSection(&state.lock);
    err = state.err;
    return state.ok;
}

bool PerformInstallCore(const std::wstring& msixPath, const std::wstring& cerPath, const CertDetails& certDetails, std::wstring& err, ProgressTaskState* progress = nullptr)
{
    std::wstring osDesc;
    if (!CheckWindows11OrLater(osDesc))
    {
        err = L"本安装包仅支持 Windows 11（Build 22000 及以上），当前系统版本为 " + osDesc + L"，未对系统做任何更改。";
        return false;
    }

    if (!IsCertTrustedInTrustedPeople(certDetails.thumbprint))
    {
        SetProgressStatus(progress, L"正在请求管理员授权以信任安装包签名证书，请在 UAC 窗口中点击“是”...");
        DWORD helperExit = 1;
        if (IsProcessElevated())
        {
            helperExit = static_cast<DWORD>(RunTrustCertElevated(cerPath, certDetails.thumbprint));
        }
        else
        {
            std::wstring args = L"--trust-cert-elevated \"" + cerPath + L"\" " + certDetails.thumbprint;
            if (!RunElevatedSelfHelper(args, helperExit, err))
                return false;
        }
        if (helperExit != 0)
        {
            err = L"导入签名证书到本机“受信任人”存储失败（错误码 " + std::to_wstring(helperExit) + L"）。";
            return false;
        }
    }

    SetProgressStatus(progress, L"正在验证 Windows 签名信任状态...");
    DWORD trustStatus = 0;
    if (!VerifyMsixTrust(msixPath, trustStatus))
    {
        err = L"Windows 无法验证 MSIX 签名（状态 " + FormatHexHr(static_cast<HRESULT>(trustStatus)) + L"）。";
        return false;
    }

    SetProgressStatus(progress, L"正在为当前用户部署 7-Zip Windows 11 右键菜单（MSIX），请稍候...");
    DeployResult dep = InstallMsixPackage(msixPath);
    if (!dep.ok)
    {
        err = dep.errorText;
        return false;
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return true;
}

bool PerformUninstallCore(bool removeCert, const CertDetails& certDetails, std::wstring& err, ProgressTaskState* progress = nullptr)
{
    SetProgressStatus(progress, L"正在从当前用户移除 7-Zip Windows 11 右键菜单...");
    DeployResult dep = UninstallMsixPackages();
    if (!dep.ok)
    {
        err = dep.errorText;
        return false;
    }

    if (removeCert && IsCertTrustedInTrustedPeople(certDetails.thumbprint))
    {
        SetProgressStatus(progress, L"正在请求管理员授权以清理本机签名证书...");
        DWORD helperExit = 1;
        if (IsProcessElevated())
        {
            helperExit = static_cast<DWORD>(RunUntrustCertElevated(certDetails.thumbprint));
        }
        else
        {
            std::wstring args = L"--untrust-cert-elevated " + certDetails.thumbprint;
            if (!RunElevatedSelfHelper(args, helperExit, err))
                return false;
        }
        if (helperExit != 0)
        {
            err = L"卸载程序成功，但移除签名证书失败（错误码 " + std::to_wstring(helperExit) + L"）。";
            return false;
        }
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return true;
}

int RunInteractiveGui()
{
    SingleInstanceGuard guard;
    if (!guard.Acquire())
    {
        ShowInfoDialog(L"安装程序已在运行", L"另一个 7-Zip Windows 11 右键菜单安装程序实例正在运行，请先完成或关闭该窗口。");
        return 0;
    }

    std::wstring osDesc;
    if (!CheckWindows11OrLater(osDesc))
    {
        ShowErrorDialog(
            L"当前系统版本不支持",
            L"7-Zip Windows 11 右键菜单安装包需要 Windows 11（Build 22000 及以上）。\n\n"
            L"当前系统版本：" + osDesc + L"\n未对系统做出任何修改。");
        return 1;
    }
    const BYTE* certData = nullptr;
    DWORD certSize = 0;
    CertDetails certDetails;
    std::wstring err;
    if (!LoadEmbeddedResource(IDR_CERT, certData, certSize) ||
        !ParseCertBytes(certData, certSize, certDetails, err))
    {
        ShowErrorDialog(L"安装包资源异常", err);
        return 1;
    }

    auto installed = QueryInstalledPackages();
    bool isInstalled = !installed.empty();
    bool certTrusted = IsCertTrustedInTrustedPeople(certDetails.thumbprint);
    auto classics = DetectClassicSevenZip();
    bool hasClassic = !classics.empty();

    std::wstring mainInstr = isInstalled
        ? (L"已安装 7-Zip Windows 11 右键菜单（当前版本 " + installed[0].version + L"）")
        : (L"安装 7-Zip Windows 11 右键菜单（版本 " + std::wstring(APP_VER_STR) + L"）");

    std::wstring content;
    content += L"• 安装版本：";
    content += APP_VER_STR;
    content += L"（包含完整 7-Zip 26.06、开始菜单入口、Win11 一级右键菜单与完整原生二级菜单）\n";
    content += L"• 签名证书：";
    content += certTrusted
        ? L"已受本机信任（本次安装/升级无需管理员 UAC 提示）\n"
        : L"首次安装需在 UAC 提示中点“是”以信任本包签名证书（仅提权导证书，程序仍安装到当前登录用户）\n";
    content += L"• 证书指纹：" + certDetails.thumbprint;

    if (hasClassic)
    {
        content += L"\n\n⚠ 检测到本机已安装原版 7-Zip：";
        for (size_t i = 0; i < classics.size(); ++i)
        {
            if (i > 0) content += L"；";
            content += classics[i].displayName;
            if (!classics[i].installLocation.empty())
                content += L" (" + classics[i].installLocation + L")";
        }
        content += L"\n如不卸载旧版，资源管理器传统菜单与“打开方式”中会同时出现两个 7-Zip 入口。";
    }

    constexpr int kBtnInstall = 1001;
    constexpr int kBtnUninstall = 1002;
    std::vector<TASKDIALOG_BUTTON> buttons;

    std::wstring installLabel = isInstalled
        ? (L"升级 / 修复安装到 " + std::wstring(APP_VER_STR) + L"\n保留现有 7-Zip 设置并更新右键菜单与开始菜单入口")
        : L"一键安装 7-Zip（推荐）\n自动信任证书并为当前用户完成安装，无需解压或命令行";
    buttons.push_back({ kBtnInstall, installLabel.c_str() });

    std::wstring uninstallLabel = L"卸载 7-Zip Windows 11 右键菜单\n从当前用户移除应用，并可选择一并清理本机签名证书";
    if (isInstalled || certTrusted)
        buttons.push_back({ kBtnUninstall, uninstallLabel.c_str() });

    TASKDIALOGCONFIG cfg = {};
    cfg.cbSize = sizeof(cfg);
    cfg.hInstance = GetModuleHandleW(nullptr);
    cfg.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
    cfg.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    cfg.pszWindowTitle = kAppTitle;
    cfg.pszMainIcon = MAKEINTRESOURCEW(IDI_APP_ICON);
    cfg.pszMainInstruction = mainInstr.c_str();
    cfg.pszContent = content.c_str();
    cfg.pButtons = buttons.data();
    cfg.cButtons = static_cast<UINT>(buttons.size());
    cfg.nDefaultButton = kBtnInstall;

    int chosen = 0;
    if (FAILED(TaskDialogIndirect(&cfg, &chosen, nullptr, nullptr)) || chosen == IDCANCEL)
        return 0;

    if (chosen == kBtnInstall)
    {
        if (hasClassic)
        {
            constexpr int kBtnUninstallClassic = 2001;
            constexpr int kBtnKeepClassic = 2002;
            const TASKDIALOG_BUTTON conflictBtns[] = {
                { kBtnUninstallClassic, L"先卸载旧版 7-Zip，再安装新版（推荐）\n调用原版卸载程序清理旧入口，避免出现两个 7-Zip" },
                { kBtnKeepClassic,      L"保留旧版 7-Zip，继续并存安装\n不影响现有原版目录与默认关联" },
            };

            std::wstring cMsg = L"检测到以下原版 7-Zip：\n";
            for (const auto& c : classics)
            {
                cMsg += L"• " + c.displayName;
                if (!c.installLocation.empty()) cMsg += L" [" + c.installLocation + L"]";
                cMsg += L"\n";
            }
            cMsg += L"\n新安装包已内置完整 7-Zip 26.06 运行程序，通常无需保留旧版。";

            TASKDIALOGCONFIG cCfg = {};
            cCfg.cbSize = sizeof(cCfg);
            cCfg.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
            cCfg.dwCommonButtons = TDCBF_CANCEL_BUTTON;
            cCfg.pszWindowTitle = kAppTitle;
            cCfg.pszMainIcon = TD_WARNING_ICON;
            cCfg.pszMainInstruction = L"检测到旧版 7-Zip，请选择处理方式";
            cCfg.pszContent = cMsg.c_str();
            cCfg.pButtons = conflictBtns;
            cCfg.cButtons = ARRAYSIZE(conflictBtns);
            cCfg.nDefaultButton = kBtnUninstallClassic;

            int conflictChoice = 0;
            if (FAILED(TaskDialogIndirect(&cCfg, &conflictChoice, nullptr, nullptr)) || conflictChoice == IDCANCEL)
                return 0;

            if (conflictChoice == kBtnUninstallClassic)
            {
                for (const auto& c : classics)
                {
                    if (!LaunchClassicUninstaller(c, err))
                    {
                        ShowErrorDialog(L"未能卸载旧版 7-Zip", err);
                        return 1;
                    }
                }
                auto remaining = DetectClassicSevenZip();
                if (!remaining.empty())
                {
                    constexpr int kBtnContinueAnyway = 2003;
                    const TASKDIALOG_BUTTON remBtns[] = {
                        { kBtnContinueAnyway, L"仍继续并存安装新版\n保留尚未卸载的旧版 7-Zip" },
                    };
                    TASKDIALOGCONFIG rCfg = {};
                    rCfg.cbSize = sizeof(rCfg);
                    rCfg.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
                    rCfg.dwCommonButtons = TDCBF_CANCEL_BUTTON;
                    rCfg.pszWindowTitle = kAppTitle;
                    rCfg.pszMainIcon = TD_WARNING_ICON;
                    rCfg.pszMainInstruction = L"检测到旧版 7-Zip 仍在系统中";
                    rCfg.pszContent = L"你可能取消了旧版卸载，或旧版卸载尚未完成。是否仍要继续并存安装新版？";
                    rCfg.pButtons = remBtns;
                    rCfg.cButtons = ARRAYSIZE(remBtns);
                    rCfg.nDefaultButton = IDCANCEL;
                    int remChoice = 0;
                    if (FAILED(TaskDialogIndirect(&rCfg, &remChoice, nullptr, nullptr)) || remChoice != kBtnContinueAnyway)
                        return 0;
                }
            }
        }

        struct InstallWorkCtx
        {
            CertDetails* certDetails;
        } installCtx{ &certDetails };

        bool installedOk = RunWithProgressDialog(
            isInstalled ? L"正在升级 7-Zip Windows 11 右键菜单..." : L"正在安装 7-Zip Windows 11 右键菜单...",
            L"正在释放并校验内置安装包与签名证书...",
            [](ProgressTaskState* progress, void* p, std::wstring& outErr) -> bool {
                auto* ctx = static_cast<InstallWorkCtx*>(p);
                TempDir temp;
                std::wstring msixPath, cerPath;
                if (!ExtractAndVerifyPayloads(temp, msixPath, cerPath, *ctx->certDetails, outErr))
                    return false;
                return PerformInstallCore(msixPath, cerPath, *ctx->certDetails, outErr, progress);
            },
            &installCtx,
            err);

        if (!installedOk)
        {
            ShowErrorDialog(L"安装未完成", err);
            return 1;
        }

        // Finish dialog with convenient actions
        constexpr int kBtnOpen7z = 3001;
        constexpr int kBtnRestartExplorer = 3002;
        const TASKDIALOG_BUTTON doneBtns[] = {
            { kBtnOpen7z,          L"打开 7-Zip 文件管理器\n立即启动已安装的 7-Zip" },
            { kBtnRestartExplorer, L"重启 Windows 资源管理器\n若当前已打开文件夹窗口未立即显示新菜单，点此刷新" },
        };

        std::wstring doneText =
            L"版本 " + std::wstring(APP_VER_STR) + L" 已安装到当前用户。\n\n"
            L"• 开始菜单：可直接搜索并打开「7-Zip」。\n"
            L"• 一级右键菜单：右键文件或文件夹即可看到「7-Zip」（不含 CRC SHA）。\n"
            L"• 二级传统菜单：「显示更多选项 → 7-Zip」保留完整原生菜单及 CRC SHA。\n"
            L"• 打开方式：已为 40 种压缩格式注册「打开方式 → 选择其他应用 → 7-Zip」，不覆盖你原有的默认程序。";

        TASKDIALOGCONFIG doneCfg = {};
        doneCfg.cbSize = sizeof(doneCfg);
        doneCfg.hInstance = GetModuleHandleW(nullptr);
        doneCfg.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
        doneCfg.dwCommonButtons = TDCBF_CLOSE_BUTTON;
        doneCfg.pszWindowTitle = kAppTitle;
        doneCfg.pszMainIcon = MAKEINTRESOURCEW(IDI_APP_ICON);
        doneCfg.pszMainInstruction = L"安装成功！";
        doneCfg.pszContent = doneText.c_str();
        doneCfg.pButtons = doneBtns;
        doneCfg.cButtons = ARRAYSIZE(doneBtns);
        doneCfg.nDefaultButton = IDCLOSE;

        int doneChoice = 0;
        if (SUCCEEDED(TaskDialogIndirect(&doneCfg, &doneChoice, nullptr, nullptr)))
        {
            if (doneChoice == kBtnOpen7z)
                LaunchInstalledSevenZip();
            else if (doneChoice == kBtnRestartExplorer)
                RestartExplorerShell();
        }
        return 0;
    }

    if (chosen == kBtnUninstall)
    {
        constexpr int kBtnUninstAndCert = 4001;
        constexpr int kBtnUninstOnly = 4002;
        const TASKDIALOG_BUTTON uBtns[] = {
            { kBtnUninstAndCert, L"卸载程序并移除签名证书（完全清理，推荐）\n同时从本机“受信任人”删除本包证书（需要一次 UAC 确认）" },
            { kBtnUninstOnly,    L"仅卸载程序（保留证书）\n不需要管理员权限，以后重新安装时可免 UAC" },
        };

        TASKDIALOGCONFIG uCfg = {};
        uCfg.cbSize = sizeof(uCfg);
        uCfg.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
        uCfg.dwCommonButtons = TDCBF_CANCEL_BUTTON;
        uCfg.pszWindowTitle = kAppTitle;
        uCfg.pszMainIcon = TD_WARNING_ICON;
        uCfg.pszMainInstruction = L"确认卸载 7-Zip Windows 11 右键菜单？";
        uCfg.pszContent = L"卸载会移除当前用户的 7-Zip MSIX 包、开始菜单入口及右键菜单扩展。";
        uCfg.pButtons = uBtns;
        uCfg.cButtons = ARRAYSIZE(uBtns);
        uCfg.nDefaultButton = kBtnUninstAndCert;

        int uChoice = 0;
        if (FAILED(TaskDialogIndirect(&uCfg, &uChoice, nullptr, nullptr)) || uChoice == IDCANCEL)
            return 0;

        bool removeCert = (uChoice == kBtnUninstAndCert);
        struct UninstallWorkCtx
        {
            bool removeCert;
            const CertDetails* certDetails;
        } uninstallCtx{ removeCert, &certDetails };

        bool uninstalledOk = RunWithProgressDialog(
            L"正在卸载 7-Zip Windows 11 右键菜单...",
            L"正在从当前用户移除应用，请稍候...",
            [](ProgressTaskState* progress, void* p, std::wstring& outErr) -> bool {
                auto* ctx = static_cast<UninstallWorkCtx*>(p);
                return PerformUninstallCore(ctx->removeCert, *ctx->certDetails, outErr, progress);
            },
            &uninstallCtx,
            err);

        if (!uninstalledOk)
        {
            ShowErrorDialog(L"卸载未完成", err);
            return 1;
        }

        ShowInfoDialog(
            L"卸载完成",
            removeCert
                ? L"已移除 7-Zip Windows 11 右键菜单及本机签名证书。"
                : L"已移除 7-Zip Windows 11 右键菜单（已按选择保留签名证书）。");
        return 0;
    }

    return 0;
}

int RunCliMode(int argc, wchar_t** argv)
{
    InitCliConsole();

    bool modeStatus = false;
    bool modeInstall = false;
    bool modeUninstall = false;
    bool removeCert = false;
    bool quiet = false;

    for (int i = 1; i < argc; ++i)
    {
        std::wstring arg = argv[i];
        if (EqualsIgnoreCase(arg, L"--status")) modeStatus = true;
        else if (EqualsIgnoreCase(arg, L"--install")) modeInstall = true;
        else if (EqualsIgnoreCase(arg, L"--uninstall")) modeUninstall = true;
        else if (EqualsIgnoreCase(arg, L"--remove-cert")) removeCert = true;
        else if (EqualsIgnoreCase(arg, L"--quiet") || EqualsIgnoreCase(arg, L"/S")) quiet = true;
        else if (EqualsIgnoreCase(arg, L"--help") || EqualsIgnoreCase(arg, L"-h") || EqualsIgnoreCase(arg, L"/?"))
        {
            WriteCliLine(L"7-Zip Windows 11 Menu Setup " APP_VER_STR);
            WriteCliLine(L"Usage:");
            WriteCliLine(L"  Setup.exe                             启动图形化安装/卸载向导");
            WriteCliLine(L"  Setup.exe --status                    查看当前安装、证书及旧版检测状态");
            WriteCliLine(L"  Setup.exe --install [--quiet]         命令行安装/升级（未信任证书时自动弹 UAC）");
            WriteCliLine(L"  Setup.exe --uninstall [--remove-cert] [--quiet]  命令行卸载");
            return 0;
        }
    }

    const BYTE* certData = nullptr;
    DWORD certSize = 0;
    CertDetails certDetails;
    std::wstring err;
    if (!LoadEmbeddedResource(IDR_CERT, certData, certSize) ||
        !ParseCertBytes(certData, certSize, certDetails, err))
    {
        WriteCliLine(L"ERROR: " + err);
        return 1;
    }

    if (modeStatus)
    {
        std::wstring osDesc;
        bool win11 = CheckWindows11OrLater(osDesc);
        auto installed = QueryInstalledPackages();
        auto classics = DetectClassicSevenZip();
        bool trusted = IsCertTrustedInTrustedPeople(certDetails.thumbprint);
        WriteCliLine(L"SetupVersion=" APP_VER_STR);
        WriteCliLine(L"OsVersion=" + osDesc + (win11 ? L" (Win11+)" : L" (Unsupported)"));
        WriteCliLine(L"Publisher=" APP_PUBLISHER);
        WriteCliLine(L"CertThumbprint=" + certDetails.thumbprint);
        WriteCliLine(std::wstring(L"CertTrusted=") + (trusted ? L"true" : L"false"));
        if (!installed.empty())
        {
            WriteCliLine(L"InstalledVersion=" + installed[0].version);
            WriteCliLine(L"InstalledFullName=" + installed[0].fullName);
            WriteCliLine(L"InstallLocation=" + installed[0].installLocation);
        }
        else
        {
            WriteCliLine(L"InstalledVersion=none");
        }
        WriteCliLine(L"ClassicCount=" + std::to_wstring(classics.size()));
        for (const auto& c : classics)
            WriteCliLine(L"Classic=" + c.displayName + L"|" + c.installLocation);
        return 0;
    }

    if (modeInstall)
    {
        SingleInstanceGuard guard;
        if (!guard.Acquire())
        {
            WriteCliLine(L"ERROR: Another Setup.exe instance is already running.");
            return 1;
        }
        auto classics = DetectClassicSevenZip();
        if (!classics.empty())
            WriteCliLine(L"WARN: Classic 7-Zip detected (" + std::to_wstring(classics.size()) + L"); run Setup.exe without --install for guided classic removal.");
        TempDir temp;
        std::wstring msixPath, cerPath;
        if (!ExtractAndVerifyPayloads(temp, msixPath, cerPath, certDetails, err))
        {
            WriteCliLine(L"ERROR: " + err);
            if (!quiet) ShowErrorDialog(L"校验安装包失败", err);
            return 1;
        }
        if (!PerformInstallCore(msixPath, cerPath, certDetails, err))
        {
            WriteCliLine(L"ERROR: " + err);
            if (!quiet) ShowErrorDialog(L"安装失败", err);
            return 1;
        }
        WriteCliLine(L"OK: Installed " APP_VER_STR);
        return 0;
    }

    if (modeUninstall)
    {
        SingleInstanceGuard guard;
        if (!guard.Acquire())
        {
            WriteCliLine(L"ERROR: Another Setup.exe instance is already running.");
            return 1;
        }
        if (!PerformUninstallCore(removeCert, certDetails, err))
        {
            WriteCliLine(L"ERROR: " + err);
            if (!quiet) ShowErrorDialog(L"卸载失败", err);
            return 1;
        }
        WriteCliLine(L"OK: Uninstalled");
        return 0;
    }

    return RunInteractiveGui();
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 1;

    // Internal elevated certificate helpers (invoked via ShellExecuteEx "runas")
    if (argc >= 4 && EqualsIgnoreCase(argv[1], L"--trust-cert-elevated"))
    {
        int code = RunTrustCertElevated(argv[2], argv[3]);
        LocalFree(argv);
        return code;
    }
    if (argc >= 3 && EqualsIgnoreCase(argv[1], L"--untrust-cert-elevated"))
    {
        int code = RunUntrustCertElevated(argv[2]);
        LocalFree(argv);
        return code;
    }

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);
    HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    int exitCode = (argc > 1) ? RunCliMode(argc, argv) : RunInteractiveGui();

    if (SUCCEEDED(comHr)) CoUninitialize();
    LocalFree(argv);
    return exitCode;
}
