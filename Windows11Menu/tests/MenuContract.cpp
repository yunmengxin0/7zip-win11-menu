#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <cstdio>
#include <cstdlib>
#include <string>

using Microsoft::WRL::ComPtr;

static void Require(bool condition, const char *message)
{
  if (!condition) { std::fprintf(stderr, "%s\n", message); std::exit(1); }
}

static void Check(HRESULT result)
{
  if (FAILED(result)) { std::fprintf(stderr, "HRESULT %08lx\n", result); std::exit(1); }
}

static std::wstring Title(HMENU menu, int index)
{
  wchar_t text[1024] = {};
  GetMenuStringW(menu, index, text, 1024, MF_BYPOSITION);
  return text;
}

static void CheckModern(IExplorerCommand *command)
{
  ComPtr<IEnumExplorerCommand> items;
  Check(command->EnumSubCommands(&items));
  ULONG fetched = 0;
  ComPtr<IExplorerCommand> child;
  while (items->Next(1, &child, &fetched) == S_OK)
  {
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
}

int wmain(int argc, wchar_t **argv)
{
  Require(argc == 2, "Usage: MenuContract.exe <existing file or folder>");
  Check(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
  PIDLIST_ABSOLUTE pidl = nullptr;
  Check(SHParseDisplayName(argv[1], nullptr, &pidl, 0, nullptr));
  ComPtr<IShellItemArray> selection;
  Check(SHCreateShellItemArrayFromIDLists(1, (PCIDLIST_ABSOLUTE *)&pidl, &selection));
  CoTaskMemFree(pidl);
  ComPtr<IDataObject> data;
  Check(selection->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data)));

  CLSID classicId, modernId;
  Check(CLSIDFromString(L"{B0BA487E-4110-4BEA-AF78-F77BCBDA2CF2}", &classicId));
  Check(CLSIDFromString(L"{41DF78C1-DBAB-470D-AD23-D80B9903EFAC}", &modernId));
  ComPtr<IContextMenu> classic;
  Check(CoCreateInstance(classicId, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&classic)));
  ComPtr<IShellExtInit> init;
  Check(classic.As(&init));
  Check(init->Initialize(nullptr, data.Get(), nullptr));
  HMENU root = CreatePopupMenu();
  Check(classic->QueryContextMenu(root, 0, 1, 1000, CMF_NORMAL));
  Require(GetMenuItemCount(root) == 1 && Title(root, 0) == L"7-Zip",
      "Classic root must contain exactly one native 7-Zip submenu");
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

  ComPtr<IExplorerCommand> modern;
  Check(CoCreateInstance(modernId, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&modern)));
  PWSTR title = nullptr;
  Check(modern->GetTitle(selection.Get(), &title));
  Require(title && wcscmp(title, L"7-Zip") == 0, "Modern root title changed");
  CoTaskMemFree(title);
  CheckModern(modern.Get());
  std::puts("PASS: full native 7-Zip / CRC SHA hierarchy; no modern checksum commands");
  return 0;
}
