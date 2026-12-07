#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <cstdio>
#include <cstdlib>
#include <string>

using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

static void Require(bool condition, const char *message)
{
  if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}

static void Check(HRESULT result)
{
  if (FAILED(result)) { std::fprintf(stderr, "FAIL: HRESULT %08lx\n", result); std::exit(1); }
}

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

static int CheckModern(IExplorerCommand *command)
{
  ComPtr<IEnumExplorerCommand> items;
  Check(command->EnumSubCommands(&items));
  ULONG fetched = 0;
  ComPtr<IExplorerCommand> child;
  int count = 0;
  while (items->Next(1, &child, &fetched) == S_OK)
  {
    count++;
    PWSTR title = nullptr;
    Check(child->GetTitle(nullptr, &title));
    Require(!title || (!wcsstr(title, L"CRC") && !wcsstr(title, L"SHA")),
        "Modern menu unexpectedly contains checksum commands");
    CoTaskMemFree(title);
    EXPCMDFLAGS flags;
    Check(child->GetFlags(&flags));
    if (flags & ECF_HASSUBCOMMANDS) CheckModern(child.Get());
    child.Reset();
  }
  return count;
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

static void VerifyClassicMenu(IContextMenu *classic, IDataObject *data, bool checkDIB)
{
  ComPtr<IShellExtInit> init;
  Check(classic->QueryInterface(IID_PPV_ARGS(&init)));
  Check(init->Initialize(nullptr, data, nullptr));
  HMENU root = CreatePopupMenu();
  Check(classic->QueryContextMenu(root, 0, 1, 1000, CMF_NORMAL));
  Require(GetMenuItemCount(root) == 1 && Title(root, 0) == L"7-Zip",
      "Classic root must contain exactly one native 7-Zip submenu");

  if (checkDIB)
  {
    MENUITEMINFOW mii = {};
    mii.cbSize = sizeof(mii);
    mii.fMask = MIIM_BITMAP | MIIM_CHECKMARKS;
    Require(GetMenuItemInfoW(root, 0, TRUE, &mii) != FALSE, "GetMenuItemInfoW failed");
    if (mii.hbmpItem)
    {
      DIBSECTION ds = {};
      Require(GetObjectW(mii.hbmpItem, sizeof(ds), &ds) == sizeof(ds), "hbmpItem must be a DIBSECTION");
      Require(ds.dsBm.bmBitsPixel == 32 && ds.dsBm.bmWidth >= 16 && ds.dsBm.bmHeight >= 16,
          "hbmpItem must be a 32bpp >=16x16 bitmap");
      const DWORD *px = static_cast<const DWORD *>(ds.dsBm.bmBits);
      int opaque = 0, transparent = 0;
      for (int i = 0; i < ds.dsBm.bmWidth * ds.dsBm.bmHeight; ++i)
      {
        const BYTE a = (BYTE)(px[i] >> 24);
        const BYTE r = (BYTE)(px[i] >> 16);
        const BYTE g = (BYTE)(px[i] >> 8);
        const BYTE b = (BYTE)(px[i]);
        Require(r <= a && g <= a && b <= a, "hbmpItem pixel violates premultiplied alpha");
        if (a == 255) opaque++;
        else if (a == 0) transparent++;
      }
      Require(opaque > 0 && transparent > 0, "hbmpItem alpha channel is degenerate");
    }
  }

  HMENU zip = GetSubMenu(root, 0);
  Require(zip && GetMenuItemCount(zip) > 1, "Native archive commands are missing");
  bool foundHash = false;
  for (int i = 0; i < GetMenuItemCount(zip); ++i)
  {
    if (Title(zip, i) != L"CRC SHA") continue;
    HMENU hashes = GetSubMenu(zip, i);
    Require(hashes != nullptr, "CRC SHA must be a submenu inside 7-Zip");
    for (int j = 0; j < GetMenuItemCount(hashes); ++j)
      if (Title(hashes, j) == L"SHA-256") foundHash = true;
  }
  Require(foundHash, "Nested native SHA-256 command missing");
  DestroyMenu(root);
}

int wmain(int argc, wchar_t **argv)
{
  const wchar_t *targetPath = nullptr;
  const wchar_t *inprocDllPath = nullptr;
  if (argc == 2)
  {
    targetPath = argv[1];
  }
  else if (argc == 4 && wcscmp(argv[1], L"--dll") == 0)
  {
    inprocDllPath = argv[2];
    targetPath = argv[3];
  }
  else
  {
    std::fprintf(stderr, "Usage: MenuContract.exe [--dll <7-zip.dll>] <existing file or folder>\n");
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

  // 1. Classic IContextMenu contract
  if (inprocDllPath)
  {
    HMODULE dll = LoadLibraryW(inprocDllPath);
    Require(dll != nullptr, "LoadLibraryW failed on --dll");
    using DllGetClassObjectFn = HRESULT(WINAPI *)(REFCLSID, REFIID, void **);
    auto getClass = reinterpret_cast<DllGetClassObjectFn>(GetProcAddress(dll, "DllGetClassObject"));
    Require(getClass != nullptr, "DllGetClassObject not found");
    ComPtr<IClassFactory> cf;
    Check(getClass(classicId, IID_PPV_ARGS(&cf)));
    ComPtr<IContextMenu> classic;
    Check(cf->CreateInstance(nullptr, IID_PPV_ARGS(&classic)));
    ComPtr<IObjectWithSite> ows;
    Check(classic.As(&ows));
    Require(ows->GetSite(IID_IUnknown, nullptr) == E_POINTER, "In-proc GetSite(nullptr) must return E_POINTER");
    VerifyClassicMenu(classic.Get(), data.Get(), true);
  }
  else
  {
    ComPtr<IContextMenu> classic;
    Check(CoCreateInstance(classicId, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&classic)));
    VerifyClassicMenu(classic.Get(), data.Get(), false);
  }

  // 2. Modern IExplorerCommand contract (always live COM surrogate)
  ComPtr<IExplorerCommand> modern;
  Check(CoCreateInstance(modernId, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&modern)));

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

  const int firstCount = CheckModern(modern.Get());
  const int secondCount = CheckModern(modern.Get());
  Require(firstCount > 0 && firstCount == secondCount, "Modern EnumSubCommands must be repeatable");

  ComPtr<IObjectWithSite> modernOws;
  Check(modern.As(&modernOws));
  auto mockSite = Microsoft::WRL::Make<MockClassicSite>();
  Check(modernOws->SetSite(mockSite.Get()));
  state = ECS_ENABLED;
  Check(modern->GetState(selection.Get(), TRUE, &state));
  Require(state == ECS_HIDDEN, "Classic host IOleWindow site must suppress modern root");
  Check(modernOws->SetSite(nullptr));
  Require(FAILED(modernOws->GetSite(IID_IUnknown, nullptr)), "GetSite(nullptr) must fail");

  std::printf("PASS: classic 7-Zip/CRC SHA hierarchy + modern double-enum (%d/%d), virtual/classic-host hidden\n",
      firstCount, secondCount);
  return 0;
}
