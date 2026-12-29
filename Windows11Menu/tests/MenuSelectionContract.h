// Additional in-process cases. The caller redirects HKCU before opening either class.
#pragma once

#include "../../C/7zTypes.h"
#include "../../CPP/7zip/UI/Explorer/ContextMenuFlags.h"

using Names = std::vector<std::wstring>;

static void SetOption(const wchar_t *name, DWORD value)
{
  Check(HRESULT_FROM_WIN32(RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\7-Zip\\Options",
      name, REG_DWORD, &value, sizeof(value))));
}

static ComPtr<IShellItemArray> SelectItems(const Names &paths)
{
  std::vector<PCIDLIST_ABSOLUTE> ids;
  for (const auto &path : paths)
  {
    PIDLIST_ABSOLUTE id = nullptr;
    Check(SHParseDisplayName(path.c_str(), nullptr, &id, 0, nullptr));
    ids.push_back(id);
  }
  ComPtr<IShellItemArray> array;
  const HRESULT hr = SHCreateShellItemArrayFromIDLists((UINT)ids.size(), ids.data(), &array);
  for (auto id : ids) CoTaskMemFree((void *)id);
  Check(hr);
  return array;
}

static ComPtr<IDataObject> DataFor(IShellItemArray *selection)
{
  ComPtr<IDataObject> data;
  Check(selection->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data)));
  return data;
}

// Some shell hosts only provide CF_HDROP. Never infer "files only" from a missing attribute array.
class FilesOnlyData : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IDataObject>
{
public:
  ComPtr<IDataObject> source;
  ComPtr<IDataObject> attributes;
  STDMETHODIMP GetData(FORMATETC *format, STGMEDIUM *medium) override
  {
    if (attributes && format->cfFormat == RegisterClipboardFormatW(L"File Attributes Array"))
      return attributes->GetData(format, medium);
    return format->cfFormat == CF_HDROP ? source->GetData(format, medium) : DV_E_FORMATETC;
  }
  STDMETHODIMP QueryGetData(FORMATETC *format) override
    { return format->cfFormat == CF_HDROP ? source->QueryGetData(format) : DV_E_FORMATETC; }
  STDMETHODIMP GetDataHere(FORMATETC *, STGMEDIUM *) override { return E_NOTIMPL; }
  STDMETHODIMP GetCanonicalFormatEtc(FORMATETC *, FORMATETC *) override { return E_NOTIMPL; }
  STDMETHODIMP SetData(FORMATETC *, STGMEDIUM *, BOOL) override { return E_NOTIMPL; }
  STDMETHODIMP EnumFormatEtc(DWORD, IEnumFORMATETC **) override { return E_NOTIMPL; }
  STDMETHODIMP DAdvise(FORMATETC *, DWORD, IAdviseSink *, DWORD *) override { return E_NOTIMPL; }
  STDMETHODIMP DUnadvise(DWORD) override { return E_NOTIMPL; }
  STDMETHODIMP EnumDAdvise(IEnumSTATDATA **) override { return E_NOTIMPL; }
};

// Simulate a reused array and a nested state query during shell enumeration.
class ChangingSelection : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IShellItemArray>
{
public:
  ComPtr<IShellItemArray> source;
  IExplorerCommand *root = nullptr;
  IShellItemArray *replacement = nullptr;
  STDMETHODIMP GetCount(DWORD *count) override { return source->GetCount(count); }
  STDMETHODIMP GetItemAt(DWORD index, IShellItem **item) override
  {
    if (root)
    {
      auto handler = root;
      root = nullptr;
      EXPCMDSTATE state;
      handler->GetState(replacement, FALSE, &state);
      *item = nullptr;
      return E_FAIL;
    }
    return source->GetItemAt(index, item);
  }
  STDMETHODIMP BindToHandler(IBindCtx *ctx, REFGUID id, REFIID iid, void **obj) override
    { return source->BindToHandler(ctx, id, iid, obj); }
  STDMETHODIMP GetAttributes(SIATTRIBFLAGS flags, SFGAOF mask, SFGAOF *result) override
    { return source->GetAttributes(flags, mask, result); }
  STDMETHODIMP GetPropertyStore(GETPROPERTYSTOREFLAGS, REFIID, void **) override { return E_NOTIMPL; }
  STDMETHODIMP GetPropertyDescriptionList(REFPROPERTYKEY, REFIID, void **) override { return E_NOTIMPL; }
  STDMETHODIMP EnumItems(IEnumShellItems **) override { return E_NOTIMPL; }
};

struct MenuSnapshot
{
  Names labels, tree;
  std::set<std::string> verbs;
  std::set<UINT> ids;
  std::vector<std::string> byId;
  static constexpr UINT base = 73;

  void Read(IContextMenu *handler, HMENU menu, UINT capacity, unsigned depth = 0)
  {
    for (int i = 0; i < GetMenuItemCount(menu); ++i)
    {
      MENUITEMINFOW item = {};
      item.cbSize = sizeof(item);
      item.fMask = MIIM_FTYPE | MIIM_SUBMENU | MIIM_ID | MIIM_CHECKMARKS | MIIM_BITMAP | MIIM_STATE;
      Require(GetMenuItemInfoW(menu, i, TRUE, &item) != FALSE, "Cannot read native menu");
      tree.push_back(std::to_wstring(depth) + L"|" + std::to_wstring(item.fType) +
          L"|" + std::to_wstring(item.fState) + (item.hSubMenu ? L"|popup" : L"|leaf") +
          (item.hbmpUnchecked ? L"|check" : L"") + (item.hbmpItem ? L"|bitmap" : L"") +
          L"|" + Title(menu, i));
      if (item.fType & MFT_SEPARATOR) continue;
      const UINT offset = item.wID - base;
      Require(offset < capacity && ids.insert(offset).second, "Duplicate or out-of-range classic ID");
      char verb[128] = {};
      Check(handler->GetCommandString(offset, GCS_VERBA, nullptr, verb, sizeof(verb)));
      Require(*verb && verbs.insert(verb).second, "Duplicate or empty classic verb");
      tree.back() += L"|" + std::to_wstring(offset);
      byId.at(offset) = verb;
      if (item.hSubMenu)
      {
        Read(handler, item.hSubMenu, capacity, depth + 1);
      }
      else
      {
        // Compare the rendered label, accounting for Win32 mnemonic escaping.
        std::wstring text = Title(menu, i);
        for (size_t pos = 0; (pos = text.find(L"&&", pos)) != std::wstring::npos; ++pos)
          text.erase(pos, 1);
        labels.push_back(text);
      }
    }
  }

  MenuSnapshot(IContextMenu *handler, IDataObject *data, UINT capacity = 1000,
      UINT flags = CMF_NORMAL, LPCITEMIDLIST destination = nullptr)
  {
    ComPtr<IShellExtInit> init;
    Check(handler->QueryInterface(IID_PPV_ARGS(&init)));
    Check(init->Initialize(destination, data, nullptr));
    HMENU root = CreatePopupMenu();
    Require(root != nullptr, "Cannot create native menu");
    try {
      const HRESULT hr = handler->QueryContextMenu(root, 0, base, base + capacity - 1, flags);
      Check(hr);
      byId.resize(HRESULT_CODE(hr));
      Read(handler, root, capacity);
      Require(ids.size() == byId.size(), "Native command range mismatch");
    } catch (...) { DestroyMenu(root); throw; }
    DestroyMenu(root);
  }
};

static Names Children(IExplorerCommand *root, ComPtr<IExplorerCommand> *first = nullptr)
{
  ComPtr<IEnumExplorerCommand> items;
  HRESULT hr = root->EnumSubCommands(&items);
  if (hr == E_NOTIMPL && !items) return {};
  Check(hr);
  Require(items != nullptr, "Successful enumeration returned no enumerator");
  Names names;
  ComPtr<IExplorerCommand> child;
  ULONG fetched;
  while ((hr = items->Next(1, &child, &fetched)) == S_OK)
  {
    Require(fetched == 1 && child, "Missing child");
    if (first && names.empty()) *first = child;
    PWSTR text = nullptr;
    Check(child->GetTitle(nullptr, &text));
    Require(text && *text, "Empty modern title");
    names.emplace_back(text);
    CoTaskMemFree(text);
    EXPCMDFLAGS flags;
    Check(child->GetFlags(&flags));
    Require(flags == ECF_DEFAULT, "Modern commands must be directly invokable");
    child.Reset();
  }
  Require(hr == S_FALSE && !fetched, "Enumerator failed");
  return names;
}

static EXPCMDSTATE Refresh(IExplorerCommand *root, IShellItemArray *array)
{
  EXPCMDSTATE result = ECS_DISABLED;
  Require(root->GetState(array, TRUE, &result) == S_OK, "Slow state query failed");
  return result;
}

static void CheckSelectionContract(IClassFactory *classicFactory, IClassFactory *modernFactory,
    IContextMenu *original, const std::wstring &dir)
{
  using namespace NContextMenuFlags;
  const std::wstring zip = dir + L"\\SHA & CRC.zip";
  const std::wstring txt = dir + L"\\普通 文件.txt";
  const std::wstring folder = dir + L"\\目录.zip";
  const std::wstring virt = L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}";
  auto a = MakeSelection(zip.c_str()), b = MakeSelection(txt.c_str());
  auto virtualItem = MakeSelection(virt.c_str());
  auto mixed = SelectItems({zip, virt});
  ComPtr<IContextMenu> classic;
  ComPtr<IExplorerCommand> modern;
  Check(classicFactory->CreateInstance(nullptr, IID_PPV_ARGS(&classic)));
  Check(modernFactory->CreateInstance(nullptr, IID_PPV_ARGS(&modern)));
  ComPtr<IContextMenu> wrongNative;
  ComPtr<IExplorerCommand> wrongModern;
  Require(modern.As(&wrongNative) == E_NOINTERFACE && classic.As(&wrongModern) == E_NOINTERFACE,
      "Packaged COM classes expose one another's menu interfaces");

  MenuSnapshot full(classic.Get(), DataFor(a.Get()).Get());
  Require(full.verbs.size() == 34 && full.labels.size() == 31 &&
      full.verbs.count("SevenZipOpen") && full.verbs.count("SevenZip.Open.zip") &&
      full.verbs.count("SevenZip.Checksum.Calc.SHA256") && full.verbs.count("SevenZipExtractTo"),
      "Missing original native commands");
  const auto compareNative = [&](IDataObject *data, UINT capacity = 1000, UINT flags = CMF_NORMAL,
      LPCITEMIDLIST dest = nullptr) {
    MenuSnapshot expected(original, data, capacity, flags, dest);
    MenuSnapshot actual(classic.Get(), data, capacity, flags, dest);
    Require(actual.tree == expected.tree && actual.byId == expected.byId,
        "Packaged menu differs from original 7-Zip hierarchy, labels, icons, IDs or verbs");
  };
  auto zipData = DataFor(a.Get());
  for (UINT count = 1; count <= 36; ++count)
    compareNative(zipData.Get(), count);
  for (UINT flags : {CMF_DEFAULTONLY, CMF_DEFAULTONLY | CMF_EXPLORE, CMF_NOVERBS | CMF_EXPLORE,
      CMF_EXTENDEDVERBS, CMF_VERBSONLY})
    compareNative(zipData.Get(), 1000, flags);
  PIDLIST_ABSOLUTE target = nullptr;
  Check(SHParseDisplayName(folder.c_str(), nullptr, &target, 0, nullptr));
  compareNative(zipData.Get(), 1000, CMF_NORMAL, target);
  MenuSnapshot drop(classic.Get(), DataFor(a.Get()).Get(), 1000, CMF_NORMAL, target);
  CoTaskMemFree(target);
  Require(!drop.verbs.count("SevenZipCompressEmail") && drop.verbs.count("SevenZipExtractHere"),
      "Right-drag menu changed");

  EXPCMDSTATE state;
  HRESULT hr = modern->GetState(a.Get(), FALSE, &state);
  Require(hr == E_PENDING, "Fast state assumed ZIP exists");
  ComPtr<IExplorerCommand> oldChild;
  const auto zipNames = Children(modern.Get(), &oldChild);
  Require(zipNames.size() == 11, "Modern menu depends on GetTitle call order");
  Require(std::any_of(zipNames.begin(), zipNames.end(), [](const std::wstring &title) {
    return title.find(L"SHA & CRC\\") != std::wstring::npos;
  }), "Modern title contains a native mnemonic escape");
  CheckModern(modern.Get());
  ComPtr<IEnumExplorerCommand> oldItems;
  Check(modern->EnumSubCommands(&oldItems));
  hr = modern->GetState(b.Get(), FALSE, &state);
  Require(hr == E_PENDING, "Fast selection change failed");
  Require(Children(modern.Get()).size() == 6, "Old ZIP commands survived selection change");
  ComPtr<IExplorerCommand> saved;
  Require(oldItems->Next(1, &saved, nullptr) == S_OK && saved.Get() == oldChild.Get(),
      "Refreshing the root invalidated an existing enumerator");
  Require(oldChild->Invoke(nullptr, nullptr) == E_INVALIDARG &&
      oldChild->Invoke(b.Get(), nullptr) == E_INVALIDARG, "Old command accepted a different selection");
  auto pair = SelectItems({txt, zip});
  ComPtr<IExplorerCommand> pairChild;
  Require(Refresh(modern.Get(), pair.Get()) == ECS_ENABLED &&
      !Children(modern.Get(), &pairChild).empty(), "Missing mixed commands");
  const auto moved = zip + L".moved";
  Require(Refresh(oldChild.Get(), nullptr) == ECS_ENABLED, "Host omitted child selection");
  Require(MoveFileW(zip.c_str(), moved.c_str()) != 0, "Cannot move fixture");
  Require(Children(modern.Get()).empty(), "Repeated enumeration retained a missing member");
  for (auto *items : {a.Get(), pair.Get()})
  {
    auto *child = items == a.Get() ? oldChild.Get() : pairChild.Get();
    Require(modern->GetState(items, FALSE, &state) == E_PENDING &&
        Children(modern.Get()).empty(), "Fast query kept missing input");
    Require(Refresh(modern.Get(), items) == ECS_HIDDEN && Children(modern.Get()).empty(),
        "Missing member enabled menu");
    Require(Refresh(child, nullptr) == ECS_HIDDEN && Refresh(child, items) == ECS_HIDDEN && child->Invoke(items, nullptr) == E_INVALIDARG,
        "Stale command accepted missing input");
  }
  // Identical contents, size and timestamps still describe a different file.
  Require(CopyFileW(moved.c_str(), zip.c_str(), TRUE) != 0, "Cannot substitute ZIP");
  Require(Refresh(oldChild.Get(), a.Get()) == ECS_HIDDEN &&
      oldChild->Invoke(a.Get(), nullptr) == E_INVALIDARG &&
      Refresh(pairChild.Get(), pair.Get()) == ECS_HIDDEN &&
      pairChild->Invoke(pair.Get(), nullptr) == E_INVALIDARG, "Replaced ZIP accepted by stale command");
  Require(Refresh(modern.Get(), a.Get()) == ECS_ENABLED && Children(modern.Get()) == zipNames,
      "Fresh selection did not accept replacement");
  Require(DeleteFileW(zip.c_str()) != 0, "Cannot remove substitute");
  Require(CreateDirectoryW(zip.c_str(), nullptr) && Refresh(oldChild.Get(), a.Get()) == ECS_HIDDEN &&
      oldChild->Invoke(a.Get(), nullptr) == E_INVALIDARG, "Directory replaced a file");
  Require(RemoveDirectoryW(zip.c_str()) && MoveFileW(moved.c_str(), zip.c_str()) &&
      Refresh(modern.Get(), a.Get()) == ECS_ENABLED && Children(modern.Get()) == zipNames &&
      Refresh(pairChild.Get(), pair.Get()) == ECS_ENABLED, "Restored inputs stayed hidden");
  Require(Refresh(modern.Get(), virtualItem.Get()) == ECS_HIDDEN && Children(modern.Get()).empty(),
      "Virtual item retained stale commands");
  Require(modern->GetState(mixed.Get(), FALSE, &state) == S_OK && state == ECS_HIDDEN &&
      Children(modern.Get()).empty(), "Fast state enabled a partially virtual selection");
  Require(Refresh(modern.Get(), mixed.Get()) == ECS_HIDDEN && Children(modern.Get()).empty(),
      "Partially representable selection silently dropped items");
  Require(Refresh(modern.Get(), nullptr) == ECS_HIDDEN, "Missing selection must be hidden");

  Names batch;
  for (unsigned i = 0; i < 100; ++i)
  {
    batch.push_back(dir + L"\\large" + std::to_wstring(i) + L".zip");
    Require(CopyFileW(zip.c_str(), batch.back().c_str(), TRUE) != 0, "Cannot create large selection");
  }
  auto large = SelectItems(batch);
  ComPtr<IExplorerCommand> largeChild;
  Require(Refresh(modern.Get(), large.Get()) == ECS_ENABLED &&
      !Children(modern.Get(), &largeChild).empty(), "Large selection hidden");
  Require(DeleteFileW(batch.back().c_str()) && Children(modern.Get()).empty() &&
      largeChild->Invoke(large.Get(), nullptr) == E_INVALIDARG, "Missing tail in large selection");
  for (size_t i = 0; i + 1 < batch.size(); ++i) DeleteFileW(batch[i].c_str());
  Names longMixed(64, zip);
  longMixed.push_back(virt);
  auto deferred = SelectItems(longMixed);
  Require(modern->GetState(deferred.Get(), FALSE, &state) == E_PENDING && state == ECS_HIDDEN &&
      Children(modern.Get()).empty() && Refresh(modern.Get(), deferred.Get()) == ECS_HIDDEN,
      "Deferred check accepted a virtual tail");
  auto changing = Microsoft::WRL::Make<ChangingSelection>();
  changing->source = a;
  Require(Refresh(modern.Get(), changing.Get()) == ECS_ENABLED, "Initial array was hidden");
  changing->source = b;
  PWSTR label = nullptr;
  Check(modern->GetTitle(changing.Get(), &label));
  CoTaskMemFree(label);
  Require(Children(modern.Get()).size() == 6, "Reused array retained ZIP commands after title query");
  changing->source = a;
  Refresh(modern.Get(), changing.Get());
  changing->source = b;
  PWSTR image = nullptr;
  Check(modern->GetIcon(changing.Get(), &image));
  CoTaskMemFree(image);
  Require(Children(modern.Get()).size() == 6, "Reused array retained ZIP commands after icon query");
  changing->root = modern.Get();
  changing->replacement = a.Get();
  hr = modern->GetState(changing.Get(), TRUE, &state);
  Require((hr == E_PENDING || hr == S_OK) && Children(modern.Get()) == zipNames,
      "Failed outer callback discarded the newer fast selection");
  Refresh(modern.Get(), a.Get());
  ComPtr<IObjectWithSite> site;
  Check(modern.As(&site));
  auto host = Microsoft::WRL::Make<ChangingSelection>();
  Check(site->SetSite(host.Get()));
  Require(Children(modern.Get()).empty(), "A new site inherited commands from the old host");
  Check(site->SetSite(nullptr));

  Require(Refresh(modern.Get(), a.Get()) == ECS_ENABLED, "ZIP should be visible");
  SetOption(L"ContextMenu", kCompress);
  Require(Refresh(modern.Get(), a.Get()) == ECS_ENABLED && Children(modern.Get()).size() == 1,
      "Changed settings were ignored for the same path");
  SetOption(L"ContextMenu", kExtractHere | kTest);
  Require(modern->GetState(b.Get(), FALSE, &state) == E_PENDING &&
      Refresh(modern.Get(), b.Get()) == ECS_HIDDEN && Children(modern.Get()).empty(),
      "Fast state must defer file-dependent decisions without returning previous commands");
  PWSTR title = nullptr;
  Check(modern->GetTitle(a.Get(), &title));
  CoTaskMemFree(title);
  Require(Children(modern.Get()).size() == 2, "Title-only request reused old settings");
  SetOption(L"ContextMenu", kCompress);
  PWSTR initialIcon = nullptr;
  Check(modern->GetIcon(b.Get(), &initialIcon));
  Require(initialIcon && *initialIcon, "Missing modern icon");
  CoTaskMemFree(initialIcon);
  Require(Children(modern.Get()).size() == 1, "Icon-only request reused ZIP commands");
  SetOption(L"MenuIcons", 0);
  compareNative(zipData.Get());
  PWSTR icon = nullptr;
  Require(modern->GetIcon(a.Get(), &icon) == E_NOTIMPL && !icon, "Modern icon ignored explicit opt-out");
  SetOption(L"MenuIcons", 1);

  for (DWORD flags : {0ul, (DWORD)kExtract, (DWORD)kCRC, (DWORD)kCRC_Cascaded})
  {
    SetOption(L"ContextMenu", flags);
    auto textData = DataFor(b.Get());
    for (UINT capacity = 1; capacity <= 4; ++capacity)
      compareNative(textData.Get(), capacity);
    compareNative(textData.Get());
    Require(Refresh(modern.Get(), b.Get()) == ECS_HIDDEN && Children(modern.Get()).empty(),
        "Modern root visible without any available command");
  }
  SetOption(L"CascadedMenu", 0);
  SetOption(L"ContextMenu", 0);
  compareNative(DataFor(b.Get()).Get());
  SetOption(L"ContextMenu", kCompress | kCRC);
  MenuSnapshot flat(classic.Get(), DataFor(b.Get()).Get());
  Require(!flat.verbs.count("SevenZip") && flat.verbs.count("SevenZipCompress") &&
      flat.verbs.count("SevenZip.Checksum"), "Flat classic menu lost commands");
  SetOption(L"CascadedMenu", 1);

  SetOption(L"ContextMenu", kOpenAs);
  MenuSnapshot typed(classic.Get(), DataFor(a.Get()).Get());
  Require(typed.verbs.count("SevenZipOpen") && typed.verbs.count("SevenZip.Open.7z") &&
      Refresh(modern.Get(), a.Get()) == ECS_HIDDEN, "Open-as only setting changed");
  SetOption(L"ContextMenu", kExtractTo | kTest | kCompress);
  const auto compare = [&](const Names &paths, bool extract) {
    auto array = SelectItems(paths);
    MenuSnapshot menu(classic.Get(), DataFor(array.Get()).Get());
    Require((menu.verbs.count("SevenZipExtractTo") != 0) == extract &&
        (menu.verbs.count("SevenZipTest") != 0) == extract, "Classic mixed selection mismatch");
    Require(Refresh(modern.Get(), array.Get()) == ECS_ENABLED && Children(modern.Get()) == menu.labels,
        "Modern and native actions differ for the same selection");
  };
  compare({zip}, true);
  compare({zip, txt}, false);
  compare({txt, zip}, false);
  compare({zip, folder}, false);
  compare({folder, zip}, false);
  auto limited = Microsoft::WRL::Make<FilesOnlyData>();
  limited->source = DataFor(SelectItems({zip, folder}).Get());
  compareNative(limited.Get());
  limited->attributes = DataFor(a.Get());
  compareNative(limited.Get());
  Names paths;
  for (int i = 0; i < 17; ++i) paths.push_back(dir + L"\\batch" + std::to_wstring(i) + L".zip");
  compare(paths, true);
  for (auto last : {folder, txt})
  {
    paths.back() = last;
    auto array = SelectItems(paths);
    auto data = DataFor(array.Get());
    SetOption(L"ContextMenu", kExtractTo | kTest | kCompress);
    Require(MenuSnapshot(classic.Get(), data.Get()).verbs.count("SevenZipExtractTo"),
        "Native 16-item preview changed");
    Require(Refresh(modern.Get(), array.Get()) == ECS_ENABLED && Children(modern.Get()).size() == 1,
        "Modern menu must inspect all 17 items");
    SetOption(L"ContextMenu", 0xFFFFFFFF);
    for (DWORD cascade : {0ul, 1ul})
    {
      SetOption(L"CascadedMenu", cascade);
      for (UINT cap = 1; cap <= 28; ++cap)
        compareNative(data.Get(), cap);
    }
  }
  SetOption(L"ContextMenu", kExtractHere);
  Require(MenuSnapshot(classic.Get(), DataFor(b.Get()).Get(), 1000, CMF_EXTENDEDVERBS)
      .verbs.count("SevenZipExtractHere"), "Shift menu lost the upstream extraction override");
  compareNative(DataFor(SelectItems({zip, folder}).Get()).Get(), 1000, CMF_EXTENDEDVERBS);
  SetOption(L"ContextMenu", 0xFFFFFFFF);
  std::printf("PASS: shell identities, upstream classic parity, cache invalidation, mixed selections and drag/drop\n");
}

// Exercise the real packaged 7zG.exe only in the runner's fresh fixture directory.
// Select exactly one action where possible, independent of the UI language.
static void InvokeFileOperations(IClassFactory *native, IClassFactory *explorer, const std::wstring &dir)
{
  using namespace NContextMenuFlags;
  const std::wstring zip = dir + L"\\SHA & CRC.zip";
  const std::wstring txt = dir + L"\\普通 文件.txt";
  const std::wstring destination = dir + L"\\目录.zip";
  ComPtr<IContextMenu> classic;
  ComPtr<IExplorerCommand> modern;
  Check(native->CreateInstance(nullptr, IID_PPV_ARGS(&classic)));
  Check(explorer->CreateInstance(nullptr, IID_PPV_ARGS(&modern)));

  const auto invokeModern = [&](DWORD flags, const Names &paths) {
    SetOption(L"ContextMenu", flags);
    auto selection = SelectItems(paths);
    Require(Refresh(modern.Get(), selection.Get()) == ECS_ENABLED, "Required modern action is hidden");
    ComPtr<IExplorerCommand> child;
    Require(Children(modern.Get(), &child).size() == 1, "Unexpected modern action count");
    Check(child->Invoke(selection.Get(), nullptr));
  };
  Names inputs;
  for (int i = 0; i < 16; ++i) inputs.push_back(dir + L"\\batch" + std::to_wstring(i) + L".zip");
  inputs.push_back(dir + L"\\菜单 选择.zip");  // Only the 17th file conflicts with the suggested name.
  invokeModern(kCompressToZip, inputs);
  invokeModern(kExtractTo, {zip});

  auto text = MakeSelection(txt.c_str());
  auto data = DataFor(text.Get());
  SetOption(L"ContextMenu", kCompressTo7z);
  MenuSnapshot single(classic.Get(), data.Get());
  char verb[64] = {};
  Check(classic->GetCommandString(0, GCS_VERBA, nullptr, verb, sizeof(verb)));
  Require(!strcmp(verb, "SevenZipCompressTo7z"), "First ID must address the sole leaf");
  CMINVOKECOMMANDINFO info = {};
  info.cbSize = sizeof(info);
  info.nShow = SW_SHOWNORMAL;
  info.lpVerb = MAKEINTRESOURCEA(0);
  Check(classic->InvokeCommand(&info));

  SetOption(L"ContextMenu", kCRC_Cascaded);
  MenuSnapshot hashes(classic.Get(), data.Get());
  CMINVOKECOMMANDINFOEX unicode = {};
  unicode.cbSize = sizeof(unicode);
  unicode.fMask = CMIC_MASK_UNICODE;
  unicode.nShow = SW_SHOWNORMAL;
  unicode.lpVerbW = L"SevenZip.Checksum.Generate.SHA256";
  Check(classic->InvokeCommand(reinterpret_cast<CMINVOKECOMMANDINFO *>(&unicode)));

  SetOption(L"ContextMenu", kExtractHere);
  PIDLIST_ABSOLUTE dest = nullptr;
  Check(SHParseDisplayName(destination.c_str(), nullptr, &dest, 0, nullptr));
  MenuSnapshot drop(classic.Get(), DataFor(MakeSelection(zip.c_str()).Get()).Get(), 1000, CMF_NORMAL, dest);
  CoTaskMemFree(dest);
  info.lpVerb = "SevenZipExtractHere";
  Check(classic->InvokeCommand(&info));
}
