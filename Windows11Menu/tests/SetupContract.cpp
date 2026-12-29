// Exercise production installer policies/UI without installing or uninstalling.
#include "../Setup/Setup.cpp"
#include <stdexcept>

static void Require(bool value, const char* message)
{
    if (!value) throw std::runtime_error(message);
}

static bool CheckProgressWindow(ProgressTaskState* state, void*, std::wstring& err)
{
    SetProgressStatus(state, L"正在验证安装期间无法提前关闭进度窗口…");
    SendMessageW(state->dialog, TDM_ENABLE_BUTTON, IDOK, TRUE);
    SendMessageW(state->dialog, TDM_CLICK_BUTTON, IDOK, 0);
    if (!IsWindow(state->dialog))
    {
        err = L"The progress window closed before the worker finished.";
        return false;
    }
    return true;
}

int wmain()
{
    try
    {
        std::wstring err;
        const auto author = L"Igor Pavlov";
        Require(IsClassicProduct(L"7-Zip", L"7-Zip 26.06 (x64)", author) &&
            IsClassicProduct(L"7-Zip", L"7-Zip 26.06", author), "Official EXE not recognized");
        Require(IsClassicProduct(L"{23170F69-40C1-2702-2606-000001000000}", L"7-Zip 26.06 (x64 edition)", author) &&
            IsClassicProduct(L"{23170F69-40C1-2701-2606-000001000000}", L"7-Zip 26.06", author), "Official MSI not recognized");
        for (auto name : { L"7-Zip 26.06 Windows 11 Menu (MSI)", L"7-Zip Theme Manager", L"7-Zip" })
            Require(!IsClassicProduct(L"7-Zip", name, author), "Misidentified unrelated product");
        Require(!IsClassicProduct(L"7-Zip", L"7-Zip 26.06", L"Other") &&
            !IsClassicProduct(L"unrelated", L"7-Zip 26.06", author) && !CanRemoveClassic({}),
            "Unconfirmed product accepted");
        for (DWORD code : {0ul, 1602ul, 1223ul, 3010ul, 1641ul, 1603ul})
        {
            err.clear();
            Require(ClassicExitResult(code, err) == (code == 0 || code == 3010 || code == 1641) &&
                (err.empty() == (code == 0)), "Uninstaller result lost");
        }
        Require(MsiVersion(L"26.6.6.12") == L"26.6.1548" && !IsWrapperDriver(MsiVersion(APP_VER_STR)),
            "Incorrect MSI version or driver identity");
        const std::vector<InstalledMsixInfo> healthy = { { L"test", L"26.6.6.12", L"", true } };
        Require(ExpectedPackage(healthy, L"26.6.6.12") && ExpectedPackage({}, L"") &&
            !ExpectedPackage({}, L"26.6.6.12") && !ExpectedPackage(healthy, L"") &&
            !ExpectedPackage({{ L"test", L"26.6.6.12", L"", false }}, L"26.6.6.12") &&
            !OwnsEveryPackage(healthy, L"26.6.6.11") && OwnsEveryPackage(healthy, L"26.6.6.12"),
            "Unexpected deployment state or foreign MSI removal");
        std::puts("PASS: classic identity, uninstall results, MSI version ownership and MSIX health");
        err.clear();
        const std::vector<InstalledMsixInfo> newer = { { L"test", L"26.6.10.0", L"" } };
        const std::vector<InstalledMsixInfo> older = { { L"test", L"26.6.6.2", L"" } };
        Require(!CheckInstallVersions(newer, L"26.6.6.3", false, err), "Older installer must refuse downgrade");
        Require(CheckInstallVersions(newer, L"26.6.6.3", true, err), "Explicit downgrade must be allowed");
        Require(CheckInstallVersions(older, L"26.6.6.3", false, err), "Ordinary upgrade must succeed");
        Require(CheckInstallVersions(older, L"26.6.6.2", false, err), "Same-version repair must be allowed");
        Require(CheckInstallVersions({}, L"26.6.6.3", false, err), "Clean installation must be allowed");
        for (const auto* invalid : { L"", L"26.6.6", L"26.6.6.3.0", L"26.6.-1.0", L"26.6.65536.0", L"26.6.6.3x" })
            Require(!CheckInstallVersions({}, invalid, true, err), "Malformed target version must fail closed");
        Require(!CheckInstallVersions({ { L"test", L"unknown", L"" } }, L"26.6.6.3", true, err),
            "Unknown installed version must not be treated as absent");
        for (bool downgrade : { false, true })
            Require((InstallOptions(downgrade) & Deployment::DeploymentOptions_ForceTargetApplicationShutdown) == 0,
                "No installation path may forcibly stop package processes");
        Require(InstallOptions(false) == Deployment::DeploymentOptions_None, "Default install must not force a lower version");
        Require((InstallOptions(true) & Deployment::DeploymentOptions_ForceUpdateFromAnyVersion) != 0,
            "Only explicit downgrade may enable version override");

        ProgressTaskState state;
        Require(ProgressDialogCallback(nullptr, TDN_BUTTON_CLICKED, IDOK, 0, reinterpret_cast<LONG_PTR>(&state)) == S_FALSE,
            "Premature OK must be rejected");
        Require(ProgressDialogCallback(nullptr, TDN_BUTTON_CLICKED, IDCANCEL, 0, reinterpret_cast<LONG_PTR>(&state)) == S_FALSE,
            "Premature cancellation must be rejected");
        InterlockedExchange(&state.done, 1);
        Require(ProgressDialogCallback(nullptr, TDN_BUTTON_CLICKED, IDOK, 0, reinterpret_cast<LONG_PTR>(&state)) == S_OK,
            "Completed progress must close");

        INITCOMMONCONTROLSEX controls = { sizeof(controls), ICC_STANDARD_CLASSES };
        InitCommonControlsEx(&controls);
        err.clear();
        Require(RunWithProgressDialog(L"安装器回归检查", L"此检查不会安装或卸载程序。", CheckProgressWindow, nullptr, err),
            "Real progress dialog must stay open until the worker completes");
        std::puts("PASS: version ordering, downgrade consent, no forced shutdown, malformed versions, progress close guard + real dialog");
        return 0;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
}
