#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <stdexcept>
#include <vector>
#include <algorithm>
#include <set>
#include "../../CPP/7zip/UI/Explorer/MenuHostPolicy.h"

using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

static void Require(bool condition, const char *message)
{
  if (!condition) throw std::runtime_error(message);
}

static void Check(HRESULT result)
{
  if (FAILED(result)) {
    char text[64];
    std::snprintf(text, sizeof(text), "HRESULT %08lx", result);
    throw std::runtime_error(text);
  }
}

// Redirect this test process only. Never change the user's 7-Zip preferences.
class IsolatedSettings {
  HKEY root_ = nullptr;
  std::wstring path_;
  bool redirected_ = false;
public:
  void Open() {
    GUID id;
    Check(CoCreateGuid(&id));
    wchar_t name[40];
    StringFromGUID2(id, name, ARRAYSIZE(name));
    path_ = std::wstring(L"Software\\SevenZipMenuContract-") + name;
    Check(HRESULT_FROM_WIN32(RegCreateKeyExW(HKEY_CURRENT_USER, path_.c_str(), 0, nullptr,
        0, KEY_ALL_ACCESS, nullptr, &root_, nullptr)));
    Check(HRESULT_FROM_WIN32(RegOverridePredefKey(HKEY_CURRENT_USER, root_)));
    redirected_ = true;
    HKEY options;
    Check(HRESULT_FROM_WIN32(RegCreateKeyExW(root_, L"Software\\7-Zip\\Options", 0, nullptr,
        0, KEY_SET_VALUE, nullptr, &options, nullptr)));
    const DWORD on = 1, flags = 0xFFFFFFFF;
    LONG result = RegSetValueExW(options, L"CascadedMenu", 0, REG_DWORD, (const BYTE*)&on, sizeof(on));
    if (result == ERROR_SUCCESS) result = RegSetValueExW(options, L"MenuIcons", 0, REG_DWORD, (const BYTE*)&on, sizeof(on));
    if (result == ERROR_SUCCESS) result = RegSetValueExW(options, L"ContextMenu", 0, REG_DWORD, (const BYTE*)&flags, sizeof(flags));
    RegCloseKey(options);
    Check(HRESULT_FROM_WIN32(result));
  }
  ~IsolatedSettings() {
    if (redirected_) RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
    if (root_) {
      RegCloseKey(root_);
      RegDeleteTreeW(HKEY_CURRENT_USER, path_.c_str());
    }
  }
};

static std::wstring Title(HMENU menu, int index)
{
  wchar_t text[1024] = {};
  GetMenuStringW(menu, index, text, 1024, MF_BYPOSITION);
  return text;
}

class MockClassicSite : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IOleWindow>
{
public:
  STDMETHODIMP GetWindow(HWND *phwnd) override { if (phwnd) *phwnd = nullptr; return S_OK; }
  STDMETHODIMP ContextSensitiveHelp(BOOL) override { return E_NOTIMPL; }
};

static int CheckModern(IExplorerCommand *command, const std::wstring &folder = {},
    IShellItemArray *extractTo = nullptr)
{
  ComPtr<IEnumExplorerCommand> items;
  Check(command->EnumSubCommands(&items));
  ULONG fetched = 0;
  ComPtr<IExplorerCommand> child;
  int count = 0;
  bool foundFolder = false;
  HRESULT result;
  while ((result = items->Next(1, &child, &fetched)) == S_OK)
  {
    Require(fetched == 1 && child, "Missing modern command");
    count++;
    PWSTR title = nullptr;
    Check(child->GetTitle(nullptr, &title));
    Require(title && *title && wcscmp(title, L"CRC SHA") && wcscmp(title, L"SHA-256"),
        "Modern menu unexpectedly contains checksum commands");
    if (!folder.empty() && title && wcsstr(title, folder.c_str()))
    {
      Require(!foundFolder, "现代菜单出现重复的解压目标");
      foundFolder = true;
      if (extractTo) Check(child->Invoke(extractTo, nullptr));
    }
    CoTaskMemFree(title);
    EXPCMDFLAGS flags;
    Check(child->GetFlags(&flags));
    Require(!(flags & ECF_HASSUBCOMMANDS), "Modern menu must not contain nested submenus");
    child.Reset();
  }
  Require(result == S_FALSE && fetched == 0, "Unexpected end of modern enumeration");
  Require(folder.empty() || foundFolder, "现代菜单的解压目录不正确");
  return count;
}

static void CheckIndependentEnumerators(IExplorerCommand *command)
{
  ComPtr<IEnumExplorerCommand> a, b, clone;
  ComPtr<IExplorerCommand> first, actual, second;
  Check(command->EnumSubCommands(&a));
  Require(a->Next(1, &first, nullptr) == S_OK && first, "Missing first modern command");
  Check(command->EnumSubCommands(&b));
  Require(a->Next(1, &second, nullptr) == S_OK && second && second.Get() != first.Get(),
      "A second enumerator reset the first enumerator");
  Require(b->Next(1, &actual, nullptr) == S_OK && actual.Get() == first.Get(),
      "New enumerator did not start at the first command");
  actual.Reset();
  Check(b->Clone(&clone));
  Check(b->Reset());
  Require(clone->Next(1, &actual, nullptr) == S_OK && actual.Get() == second.Get(),
      "Clone did not keep its own cursor");
  actual.Reset();
  Require(b->Skip(1) == S_OK && b->Next(1, &actual, nullptr) == S_OK && actual.Get() == second.Get(),
      "Reset or Skip moved to the wrong command");
  actual.Reset();
  Require(b->Skip(ULONG_MAX) == S_FALSE && b->Next(1, &actual, nullptr) == S_FALSE,
      "Skipping past the end did not exhaust the enumerator");
}

static ComPtr<IShellItemArray> MakeSelection(const wchar_t *path)
{
  PIDLIST_ABSOLUTE pidl = nullptr;
  Check(SHParseDisplayName(path, nullptr, &pidl, 0, nullptr));
  ComPtr<IShellItemArray> selection;
  Check(SHCreateShellItemArrayFromIDLists(1, (PCIDLIST_ABSOLUTE *)&pidl, &selection));
  CoTaskMemFree(pidl);
  return selection;
}

static void VerifyClassicMenu(IContextMenu *classic, IDataObject *data, bool checkBitmap,
    const std::wstring &folder = {}, const char *invoke = nullptr)
{
  ComPtr<IShellExtInit> init;
  Check(classic->QueryInterface(IID_PPV_ARGS(&init)));
  Check(init->Initialize(nullptr, data, nullptr));
  HMENU root = CreatePopupMenu();
  Check(classic->QueryContextMenu(root, 0, 1, 1000, CMF_NORMAL));
  Require(GetMenuItemCount(root) == 1 && Title(root, 0) == L"7-Zip",
      "Classic root must contain exactly one native 7-Zip submenu");

  if (checkBitmap)
  {
    MENUITEMINFOW mii = {};
    mii.cbSize = sizeof(mii);
    mii.fMask = MIIM_BITMAP | MIIM_CHECKMARKS;
    Require(GetMenuItemInfoW(root, 0, TRUE, &mii) != FALSE, "GetMenuItemInfoW failed");
    Require(mii.hbmpUnchecked && !mii.hbmpItem, "Expected the upstream unchecked bitmap");
    BITMAP bitmap = {};
    Require(GetObjectW(mii.hbmpUnchecked, sizeof(bitmap), &bitmap) == sizeof(bitmap) &&
        bitmap.bmWidth > 0 && bitmap.bmHeight > 0, "Invalid native menu bitmap");
  }

  HMENU zip = GetSubMenu(root, 0);
  Require(zip && GetMenuItemCount(zip) > 1, "Native archive commands are missing");
  bool foundHash = false;
  bool foundFolder = false;
  for (int i = 0; i < GetMenuItemCount(zip); ++i)
  {
    if (!folder.empty() && Title(zip, i).find(folder) != std::wstring::npos)
    {
      char verb[128] = {};
      Check(classic->GetCommandString(GetMenuItemID(zip, i) - 1, GCS_VERBA, nullptr, verb, sizeof(verb)));
      Require(!foundFolder && strcmp(verb, "SevenZipExtractTo") == 0, "传统菜单的解压命令不正确");
      foundFolder = true;
    }
    if (Title(zip, i) != L"CRC SHA") continue;
    HMENU hashes = GetSubMenu(zip, i);
    Require(hashes != nullptr, "CRC SHA must be a submenu inside 7-Zip");
    for (int j = 0; j < GetMenuItemCount(hashes); ++j)
      if (Title(hashes, j) == L"SHA-256") foundHash = true;
  }
  Require(folder.empty() || foundFolder, "传统菜单的解压目录不正确");
  Require(foundHash, "Nested native SHA-256 command missing");
  if (invoke)
  {
    CMINVOKECOMMANDINFO info = {};
    info.cbSize = sizeof(info);
    info.lpVerb = invoke;
    info.nShow = SW_SHOWNORMAL;
    Check(classic->InvokeCommand(&info));
  }
  DestroyMenu(root);
}

#include "MenuSelectionContract.h"

static int RunTests(int argc, wchar_t **argv)
{
  const wchar_t *targetPath = nullptr;
  const wchar_t *inprocDllPath = nullptr;
  std::wstring folder, action;
  const bool batch = argc == 4 && (!wcscmp(argv[1], L"--batch-modern") || !wcscmp(argv[1], L"--batch-classic"));
  const bool bench = argc == 4 && wcscmp(argv[1], L"--bench") == 0;
  const bool matrix = argc == 4 && wcscmp(argv[1], L"--matrix") == 0;
  const bool operations = argc == 4 && wcscmp(argv[1], L"--operations") == 0;
  if (argc == 2)
  {
    targetPath = argv[1];
  }
  else if (batch || bench || matrix || operations || (argc >= 4 && argc <= 6 && wcscmp(argv[1], L"--dll") == 0))
  {
    inprocDllPath = argv[2];
    targetPath = argv[3];
    if (argc >= 5) folder = std::wstring(argv[4]) + L"\\";
    if (argc == 6)
    {
      action = argv[5];
      Require(action == L"classic" || action == L"here" || action == L"modern", "未知的菜单测试操作");
    }
  }
  else
  {
    std::fprintf(stderr, "用法: MenuContract.exe [--dll <7-zip.dll>] <目标> [目录名 [classic|here|modern]]\n"
        "      MenuContract.exe --matrix|--operations <7-zip.dll> <测试目录>\n");
    return 1;
  }

  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  Check(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));

  auto selection = MakeSelection(targetPath);
  ComPtr<IDataObject> data;
  Check(selection->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data)));

  CLSID classicId, modernId;
  Check(CLSIDFromString(L"{B0BA487E-4110-4BEA-AF78-F77BCBDA2CF2}", &classicId));
  Check(CLSIDFromString(L"{41DF78C1-DBAB-470D-AD23-D80B9903EFAC}", &modernId));

  IsolatedSettings settings;
  HMODULE dll = nullptr;
  using DllGetClassObjectFn = HRESULT(WINAPI *)(REFCLSID, REFIID, void **);
  DllGetClassObjectFn getClass = nullptr;
  if (inprocDllPath) {
    settings.Open();
    dll = LoadLibraryW(inprocDllPath);
    Require(dll != nullptr, "LoadLibraryW failed on --dll");
    getClass = reinterpret_cast<DllGetClassObjectFn>(GetProcAddress(dll, "DllGetClassObject"));
    Require(getClass != nullptr, "DllGetClassObject not found");
    std::printf("Testing explicit DLL for BOTH classic and modern menus (isolated settings)\n");
    if (batch || bench || matrix || operations)
    {
      ComPtr<IClassFactory> native, explorer;
      Check(getClass(classicId, IID_PPV_ARGS(&native)));
      Check(getClass(modernId, IID_PPV_ARGS(&explorer)));
      if (batch)
      {
        const std::wstring dir(targetPath);
        auto files = SelectItems({dir + L"\\project.tgz", dir + L"\\plain.gz", dir + L"\\nested.zip"});
        SetOption(L"ContextMenu", NContextMenuFlags::kExtractTo);
        if (!wcscmp(argv[1], L"--batch-modern"))
        {
          ComPtr<IExplorerCommand> root, child;
          Check(explorer->CreateInstance(nullptr, IID_PPV_ARGS(&root)));
          Require(Refresh(root.Get(), files.Get()) == ECS_ENABLED, "Hidden mixed batch");
          Require(Children(root.Get(), &child).size() == 1, "Unexpected batch actions");
          Check(child->Invoke(files.Get(), nullptr));
        }
        else
        {
          ComPtr<IContextMenu> menu;
          Check(native->CreateInstance(nullptr, IID_PPV_ARGS(&menu)));
          auto selectionData = DataFor(files.Get());
          MenuSnapshot snapshot(menu.Get(), selectionData.Get());
          Require(snapshot.verbs.count("SevenZipExtractTo"), "Missing batch extraction");
          CMINVOKECOMMANDINFO info = {};
          info.cbSize = sizeof(info);
          info.nShow = SW_SHOWNORMAL;
          info.lpVerb = "SevenZipExtractTo";
          Check(menu->InvokeCommand(&info));
        }
      }
      else if (bench)
      {
        Names paths;
        LARGE_INTEGER freq;
        QueryPerformanceFrequency(&freq);
        for (unsigned count : {1u, 100u, 1000u})
        {
          while (paths.size() < count)
            paths.push_back(std::wstring(targetPath) + L"\\" + std::to_wstring(paths.size()) + L".zip");
          auto selectionBench = SelectItems(paths);
          ComPtr<IExplorerCommand> handler;
          Check(explorer->CreateInstance(nullptr, IID_PPV_ARGS(&handler)));
          for (int run = 0; run < 8; ++run)
          {
            LARGE_INTEGER a, b, c, d;
            EXPCMDSTATE state;
            QueryPerformanceCounter(&a);
            Require(handler->GetState(selectionBench.Get(), FALSE, &state) == E_PENDING, "fast state");
            QueryPerformanceCounter(&b);
            Check(handler->GetState(selectionBench.Get(), TRUE, &state));
            Require(state == ECS_ENABLED, "slow state");
            QueryPerformanceCounter(&c);
            ComPtr<IEnumExplorerCommand> items;
            Check(handler->EnumSubCommands(&items));
            ComPtr<IExplorerCommand> child;
            Require(items->Next(1, &child, nullptr) == S_OK, "empty menu");
            QueryPerformanceCounter(&d);
            const double ms = 1000.0 / static_cast<double>(freq.QuadPart);
            if (run) std::printf("BENCH %u %.5f %.5f %.5f\n", count, (b.QuadPart-a.QuadPart)*ms,
                (c.QuadPart-b.QuadPart)*ms, (d.QuadPart-c.QuadPart)*ms);
          }
        }
      }
      else if (matrix)
      {
        CLSID original;
        Check(CLSIDFromString(L"{23170F69-40C1-278A-1000-000100020000}", &original));
        ComPtr<IClassFactory> legacy;
        ComPtr<IContextMenu> originalMenu;
        ComPtr<IExplorerCommand> originalCommand;
        Check(getClass(original, IID_PPV_ARGS(&legacy)));
        Check(legacy->CreateInstance(nullptr, IID_PPV_ARGS(&originalMenu)));
        Check(originalMenu.As(&originalCommand));
        CheckSelectionContract(native.Get(), explorer.Get(), originalMenu.Get(), targetPath);
      }
      else
        InvokeFileOperations(native.Get(), explorer.Get(), targetPath);
      return 0;
    }
  } else {
    std::printf("Testing registered package; existing menu settings must enable cascading/CRC and Auto host mode\n");
  }

  // 1. Classic IContextMenu contract
  if (inprocDllPath)
  {
    ComPtr<IClassFactory> cf;
    Check(getClass(classicId, IID_PPV_ARGS(&cf)));
    ComPtr<IContextMenu> classic;
    Check(cf->CreateInstance(nullptr, IID_PPV_ARGS(&classic)));
    ComPtr<IObjectWithSite> ows;
    Check(classic.As(&ows));
    Require(ows->GetSite(IID_IUnknown, nullptr) == E_POINTER, "In-proc GetSite(nullptr) must return E_POINTER");
    const std::wstring path(targetPath);
    const size_t start = path.find_last_of(L'\\') + 1;
    const std::wstring nativeFolder = folder.empty() ? folder :
        path.substr(start, path.find_last_of(L'.') - start) + L"\\";
    VerifyClassicMenu(classic.Get(), data.Get(), true, nativeFolder,
        action == L"classic" ? "SevenZipExtractTo" : action == L"here" ? "SevenZipExtractHere" : nullptr);
  }
  else
  {
    ComPtr<IContextMenu> classic;
    Check(CoCreateInstance(classicId, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&classic)));
    VerifyClassicMenu(classic.Get(), data.Get(), false);
  }

  // 2. Modern tests must exercise the same DLL/generation as the classic tests.
  ComPtr<IExplorerCommand> modern;
  if (getClass) {
    ComPtr<IClassFactory> cf;
    Check(getClass(modernId, IID_PPV_ARGS(&cf)));
    Check(cf->CreateInstance(nullptr, IID_PPV_ARGS(&modern)));
  } else {
    Check(CoCreateInstance(modernId, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&modern)));
  }

  auto virtSelection = MakeSelection(L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}");
  EXPCMDSTATE state = ECS_ENABLED;
  Check(modern->GetState(virtSelection.Get(), FALSE, &state));
  Require(state == ECS_HIDDEN, "Virtual shell item must return ECS_HIDDEN");

  state = ECS_HIDDEN;
  Check(modern->GetState(selection.Get(), TRUE, &state));
  Require(state == ECS_ENABLED, "Real filesystem target must return ECS_ENABLED");

  PWSTR title = nullptr;
  Check(modern->GetTitle(selection.Get(), &title));
  Require(title && wcscmp(title, L"7-Zip") == 0, "Modern root title changed");
  CoTaskMemFree(title);

  CheckIndependentEnumerators(modern.Get());
  const int firstCount = CheckModern(modern.Get(), folder, action == L"modern" ? selection.Get() : nullptr);
  const int secondCount = CheckModern(modern.Get());
  Require(firstCount > 0 && firstCount == secondCount, "Modern EnumSubCommands must be repeatable");

  ComPtr<IObjectWithSite> modernOws;
  Check(modern.As(&modernOws));
  auto mockSite = Microsoft::WRL::Make<MockClassicSite>();
  Check(modernOws->SetSite(mockSite.Get()));
  state = ECS_ENABLED;
  Check(modern->GetState(selection.Get(), TRUE, &state));
  Require(state == ECS_HIDDEN, "Classic host IOleWindow site must suppress modern root");
  if (inprocDllPath) {
    Check(HRESULT_FROM_WIN32(SevenZipMenu::WriteHostMode(SevenZipMenu::ShowModern)));
    Check(modern->GetState(selection.Get(), TRUE, &state));
    Require(state == ECS_ENABLED, "Recovery mode must show modern root even when the host exposes IOleWindow");
    Check(HRESULT_FROM_WIN32(SevenZipMenu::WriteHostMode(SevenZipMenu::ClassicOnly)));
    Check(modernOws->SetSite(nullptr));
    Check(modern->GetState(selection.Get(), TRUE, &state));
    Require(state == ECS_HIDDEN, "Classic-only mode must suppress modern root without a site");
    ComPtr<IClassFactory> cf;
    Check(getClass(classicId, IID_PPV_ARGS(&cf)));
    ComPtr<IContextMenu> native;
    Check(cf->CreateInstance(nullptr, IID_PPV_ARGS(&native)));
    VerifyClassicMenu(native.Get(), data.Get(), true);
    Check(HRESULT_FROM_WIN32(SevenZipMenu::WriteHostMode(SevenZipMenu::Auto)));
  }
  Check(modernOws->SetSite(nullptr));
  Require(FAILED(modernOws->GetSite(IID_IUnknown, nullptr)), "GetSite(nullptr) must fail");

  std::printf("PASS: classic 7-Zip/CRC SHA hierarchy + modern double-enum (%d/%d), virtual/classic-host hidden\n",
      firstCount, secondCount);
  return 0;
}

int wmain(int argc, wchar_t **argv)
{
  try { return RunTests(argc, argv); }
  catch (const std::exception& error) { std::fprintf(stderr, "FAIL: %s\n", error.what()); return 1; }
}
