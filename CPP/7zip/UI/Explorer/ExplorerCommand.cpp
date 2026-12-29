// ExplorerCommand.cpp

#include "StdAfx.h"

#include <memory>

#include "../../../Common/ComTry.h"
#include "../../../Windows/DLL.h"

#include "../FileManager/MyCom2.h"
#include "MyExplorerCommand.h"
#include "MenuCommands.h"
#include "MenuHostPolicy.h"

extern LONG g_DllRefCount;

namespace {

static HRESULT CopyString(LPCWSTR src, LPWSTR *dest)
{
  if (!dest)
    return E_POINTER;
  const size_t size = (wcslen(src) + 1) * sizeof(WCHAR);
  *dest = (LPWSTR)CoTaskMemAlloc(size);
  if (!*dest)
    return E_OUTOFMEMORY;
  memcpy(*dest, src, size);
  return S_OK;
}

static HRESULT MenuIcon(LPWSTR *icon, const CContextMenuInfo &settings)
{
  if (!icon)
    return E_POINTER;
  *icon = NULL;
  if (settings.MenuIcons.Def && !settings.MenuIcons.Val)
    return E_NOTIMPL;
  FString path;
  if (!NWindows::NDLL::MyGetModuleFileName(path))
    return E_FAIL;
  return CopyString(fs2us(path), icon);
}

static HRESULT NoTip(LPWSTR *tip)
{
  if (!tip)
    return E_POINTER;
  *tip = NULL;
  return E_NOTIMPL;
}

static HRESULT NoCanonicalName(GUID *name)
{
  if (!name)
    return E_POINTER;
  *name = GUID_NULL;
  return E_NOTIMPL;
}

// Never silently drop a virtual or unavailable member of a multi-selection.
static HRESULT LoadPaths(IShellItemArray *selection, UStringVector &paths)
{
  if (!selection)
    return S_FALSE;
  DWORD count = 0;
  RINOK(selection->GetCount(&count))
  if (!count)
    return S_FALSE;
  paths.ClearAndReserve(count);
  for (DWORD i = 0; i < count; i++)
  {
    CMyComPtr<IShellItem> item;
    RINOK(selection->GetItemAt(i, &item))
    if (!item)
      return S_FALSE;
    struct CPath
    {
      LPWSTR Value;
      CPath(): Value(NULL) {}
      ~CPath() { CoTaskMemFree(Value); }
    } path;
    if (item->GetDisplayName(SIGDN_FILESYSPATH, &path.Value) != S_OK ||
        !path.Value || !*path.Value)
      return S_FALSE;
    paths.AddNew() = path.Value;
  }
  return S_OK;
}

// Children share an immutable selection and command table. An enumerator may
// outlive the root or be cloned while the root moves on to another selection.
class CZipSubCommand Z7_final:
  public IExplorerCommand,
  public CMyUnknownImp
{
  Z7_COM_UNKNOWN_IMP_1_MT(IExplorerCommand)

  const std::shared_ptr<const CZipMenu> _menu;
  const unsigned _index;

  STDMETHOD(GetTitle)(IShellItemArray *, LPWSTR *title) Z7_override
    { return CopyString(_menu->Commands[_index].Title, title); }

  STDMETHOD(GetIcon)(IShellItemArray *, LPWSTR *icon) Z7_override
  {
    COM_TRY_BEGIN
    return MenuIcon(icon, _menu->Settings);
    COM_TRY_END
  }

  STDMETHOD(GetToolTip)(IShellItemArray *, LPWSTR *tip) Z7_override
    { return NoTip(tip); }

  STDMETHOD(GetCanonicalName)(GUID *name) Z7_override
    { return NoCanonicalName(name); }

  bool IsCurrent(IShellItemArray *selection) const
  {
    UStringVector paths;
    return LoadPaths(selection, paths) == S_OK && _menu->Matches(paths);
  }

  STDMETHOD(GetState)(IShellItemArray *selection, BOOL slow, EXPCMDSTATE *state) Z7_override
  {
    if (!state)
      return E_POINTER;
    COM_TRY_BEGIN
    *state = ECS_HIDDEN;
    if (!slow)
      return E_PENDING;
    // Some hosts omit the selection when asking about an enumerated child.
    if (selection ? IsCurrent(selection) : _menu->Matches(_menu->_fileNames))
      *state = ECS_ENABLED;
    return S_OK;
    COM_TRY_END
  }

  STDMETHOD(Invoke)(IShellItemArray *selection, IBindCtx *) Z7_override
  {
    COM_TRY_BEGIN
    if (!IsCurrent(selection))
      return E_INVALIDARG;
    return _menu->InvokeItem(_index);
    COM_TRY_END
  }

  STDMETHOD(GetFlags)(EXPCMDFLAGS *flags) Z7_override
  {
    if (!flags)
      return E_POINTER;
    *flags = ECF_DEFAULT;
    return S_OK;
  }

  STDMETHOD(EnumSubCommands)(IEnumExplorerCommand **items) Z7_override
  {
    if (!items)
      return E_POINTER;
    *items = NULL;
    return E_NOTIMPL;
  }

public:
  CZipSubCommand(const std::shared_ptr<const CZipMenu> &menu, unsigned index):
      _menu(menu), _index(index)
    { InterlockedIncrement(&g_DllRefCount); }
  ~CZipSubCommand() { InterlockedDecrement(&g_DllRefCount); }
};

class CZipCommandEnumerator Z7_final:
  public IEnumExplorerCommand,
  public CMyUnknownImp
{
  Z7_COM_UNKNOWN_IMP_1_MT(IEnumExplorerCommand)

  CObjectVector< CMyComPtr<IExplorerCommand> > _commands;
  unsigned _position;

  CZipCommandEnumerator(const CObjectVector< CMyComPtr<IExplorerCommand> > &commands,
      unsigned position): _position(position)
  {
    _commands = commands;
    InterlockedIncrement(&g_DllRefCount);
  }

  ~CZipCommandEnumerator()
  {
    _commands.Clear();
    InterlockedDecrement(&g_DllRefCount);
  }

  STDMETHOD (Next)(ULONG count, IExplorerCommand **commands, ULONG *fetched) Z7_override
  {
    if (fetched)
      *fetched = 0;
    if (!commands || (!fetched && count != 1))
      return E_POINTER;
    const ULONG available = _commands.Size() - _position;
    const ULONG size = count < available ? count : available;
    for (ULONG i = 0; i < size; i++)
    {
      commands[i] = _commands[_position++];
      commands[i]->AddRef();
    }
    for (ULONG i = size; i < count; i++)
      commands[i] = NULL;
    if (fetched)
      *fetched = size;
    return size == count ? S_OK : S_FALSE;
  }

  STDMETHOD (Skip)(ULONG count) Z7_override
  {
    const ULONG available = _commands.Size() - _position;
    const ULONG size = count < available ? count : available;
    _position += (unsigned)size;
    return size == count ? S_OK : S_FALSE;
  }

  STDMETHOD (Reset)() Z7_override
  {
    _position = 0;
    return S_OK;
  }

  STDMETHOD (Clone)(IEnumExplorerCommand **enumerator) Z7_override
  {
    return Create(_commands, _position, enumerator);
  }

public:
  static HRESULT Create(const CObjectVector< CMyComPtr<IExplorerCommand> > &commands,
      unsigned position, IEnumExplorerCommand **enumerator)
  {
    if (!enumerator)
      return E_POINTER;
    *enumerator = NULL;
    COM_TRY_BEGIN
    CZipCommandEnumerator *object = new CZipCommandEnumerator(commands, position);
    object->AddRef();
    *enumerator = object;
    return S_OK;
    COM_TRY_END
  }
};


}

class CModernMenu Z7_final:
  public IExplorerCommand,
  public IObjectWithSite,
  public CMyUnknownImp
{
  Z7_COM_UNKNOWN_IMP_2_MT(IExplorerCommand, IObjectWithSite)
  CMyComPtr<IUnknown> _site;
  unsigned _selectionVersion;
  std::shared_ptr<const CZipMenu> _snapshot;
  CMyComPtr<IShellItemArray> _selection;
  CObjectVector< CMyComPtr<IExplorerCommand> > _children;
  bool HideModernMenu() const;
  void SetSelection(IShellItemArray *selection);
  HRESULT PrepareCommands();

  STDMETHOD(SetSite)(IUnknown *site) Z7_override
  {
    if (!site || site != _site.Interface())
      SetSelection(NULL);
    _site = site;
    return S_OK;
  }

  STDMETHOD(GetSite)(REFIID iid, void **site) Z7_override
  {
    if (!site)
      return E_POINTER;
    *site = NULL;
    return _site ? _site->QueryInterface(iid, site) : E_FAIL;
  }

  STDMETHOD(GetTitle)(IShellItemArray *, LPWSTR *) Z7_override;
  STDMETHOD(GetIcon)(IShellItemArray *, LPWSTR *) Z7_override;
  STDMETHOD(GetToolTip)(IShellItemArray *, LPWSTR *) Z7_override;
  STDMETHOD(GetCanonicalName)(GUID *) Z7_override;
  STDMETHOD(GetState)(IShellItemArray *, BOOL, EXPCMDSTATE *) Z7_override;
  STDMETHOD(Invoke)(IShellItemArray *, IBindCtx *) Z7_override;
  STDMETHOD(GetFlags)(EXPCMDFLAGS *) Z7_override;
  STDMETHOD(EnumSubCommands)(IEnumExplorerCommand **) Z7_override;

public:
  CModernMenu(): _selectionVersion(0) { InterlockedIncrement(&g_DllRefCount); }
  ~CModernMenu() { InterlockedDecrement(&g_DllRefCount); }
};

HRESULT CreateModernMenu(REFIID iid, void **object);
HRESULT CreateModernMenu(REFIID iid, void **object)
{
  const CMyComPtr<IExplorerCommand> menu = new CModernMenu;
  return menu->QueryInterface(iid, object);
}

bool CModernMenu::HideModernMenu() const
{
  // IOleWindow distinguishes the classic host on the tested Explorer build.
  // It is a heuristic, so keep both explicit compatibility overrides.
  const DWORD mode = SevenZipMenu::ReadHostMode();
  if (mode != SevenZipMenu::Auto)
    return mode == SevenZipMenu::ClassicOnly;
  CMyComPtr<IOleWindow> window;
  return _site && SUCCEEDED(_site->QueryInterface(IID_PPV_ARGS(&window)));
}

void CModernMenu::SetSelection(IShellItemArray *selection)
{
  ++_selectionVersion;
  _snapshot.reset();
  _children.Clear();
  CMyComPtr<IShellItemArray> previous;
  previous.Attach(_selection.Detach());
  _selection = selection;
}

HRESULT CModernMenu::PrepareCommands()
{
  if (!_children.IsEmpty() || !_selection)
    return S_OK;

  const unsigned version = _selectionVersion;
  const CMyComPtr<IShellItemArray> current = _selection;
  const auto menu = std::make_shared<CZipMenu>();
  const HRESULT pathsResult = LoadPaths(current, menu->_fileNames);
  if (version != _selectionVersion)
    return E_PENDING;
  if (pathsResult != S_OK)
  {
    SetSelection(NULL);
    return pathsResult == E_OUTOFMEMORY ? pathsResult : S_OK;
  }

  RINOK(menu->Build())
  if (version != _selectionVersion)
    return E_PENDING;
  CObjectVector< CMyComPtr<IExplorerCommand> > children;
  children.ClearAndReserve(menu->Commands.Size());
  FOR_VECTOR (i, menu->Commands)
  {
    const CMyComPtr<IExplorerCommand> child = new CZipSubCommand(menu, i);
    children.AddInReserved(child);
  }
  _snapshot = menu;
  _children = children;
  return S_OK;
}

Z7_COMWF_B CModernMenu::GetTitle(IShellItemArray *selection, LPWSTR *title)
{
  if (!title)
    return E_POINTER;
  if (selection)
    SetSelection(selection);
  return CopyString(L"7-Zip", title);
}

Z7_COMWF_B CModernMenu::GetIcon(IShellItemArray *selection, LPWSTR *icon)
{
  if (!icon)
    return E_POINTER;
  COM_TRY_BEGIN
  if (selection)
    SetSelection(selection);
  CContextMenuInfo settings;
  settings.Load();
  return MenuIcon(icon, settings);
  COM_TRY_END
}

Z7_COMWF_B CModernMenu::GetToolTip(IShellItemArray *, LPWSTR *tip)
  { return NoTip(tip); }

Z7_COMWF_B CModernMenu::GetCanonicalName(GUID *name)
  { return NoCanonicalName(name); }

Z7_COMWF_B CModernMenu::GetState(IShellItemArray *selection, BOOL slow, EXPCMDSTATE *state)
{
  if (!state)
    return E_POINTER;
  COM_TRY_BEGIN
  *state = ECS_HIDDEN;
  SetSelection(NULL);
  const unsigned version = _selectionVersion;
  if (!selection || HideModernMenu())
    return S_OK;
  if (version != _selectionVersion)
    return E_PENDING;

  if (!slow)
  {
    // Do not walk the selection or stat network paths on the UI thread.
    DWORD count = 0;
    if (selection->GetCount(&count) != S_OK || !count)
      return S_OK;
    // Asking the shell to intersect attributes may walk every item. For
    // large arrays defer the complete filesystem check to PrepareCommands.
    if (count > 16)
    {
      if (version != _selectionVersion)
        return E_PENDING;
      SetSelection(selection);
      return E_PENDING;
    }
    SFGAOF attributes = 0;
    const HRESULT hr = selection->GetAttributes(SIATTRIBFLAGS_AND, SFGAO_FILESYSTEM, &attributes);
    if (version != _selectionVersion)
      return E_PENDING;
    if (SUCCEEDED(hr) && !(attributes & SFGAO_FILESYSTEM))
      return S_OK;
    SetSelection(selection);
    // Path existence and type require a slow query even with default flags.
    return E_PENDING;
  }

  SetSelection(selection);
  RINOK(PrepareCommands())
  if (!_children.IsEmpty())
    *state = ECS_ENABLED;
  return S_OK;
  COM_TRY_END
}

Z7_COMWF_B CModernMenu::Invoke(IShellItemArray *, IBindCtx *)
  { return E_INVALIDARG; }

Z7_COMWF_B CModernMenu::GetFlags(EXPCMDFLAGS *flags)
{
  if (!flags)
    return E_POINTER;
  *flags = ECF_HASSUBCOMMANDS;
  return S_OK;
}

Z7_COMWF_B CModernMenu::EnumSubCommands(IEnumExplorerCommand **items)
{
  if (!items)
    return E_POINTER;
  *items = NULL;
  COM_TRY_BEGIN
  if (HideModernMenu())
    SetSelection(NULL);
  else if (_snapshot && !_snapshot->Matches(_snapshot->_fileNames))
    SetSelection(NULL);
  RINOK(PrepareCommands())
  // The children own the immutable path list now. Release the shell array so
  // the next GetTitle can start a new menu even if its COM identity is reused.
  const HRESULT hr = CZipCommandEnumerator::Create(_children, 0, items);
  CMyComPtr<IShellItemArray> previous;
  previous.Attach(_selection.Detach());
  return hr;
  COM_TRY_END
}
