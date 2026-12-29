// TarOutput.h
#ifndef ZIP7_INC_TAR_OUTPUT_H
#define ZIP7_INC_TAR_OUTPUT_H

#include "CompoundTar.h"
#include "OpenArchive.h"
#include "../../../Windows/FileDir.h"
#include "../../../Windows/FileName.h"

// A new destination can be published by one same-volume rename after CRC.
// Existing destinations keep the normal overwrite prompt and a per-file journal.
class CTarOutput
{
  static FString LongPath(const FString &path)
  {
    FString full;
    if (path.Len() >= 248 && NWindows::NFile::NName::GetSuperPath(path, full, false))
      return full;
    return path;
  }
  struct CEntry
  {
    FString Path, Original;
    BY_HANDLE_FILE_INFORMATION Info;
    bool Known, Keep;
    CEntry(): Info(), Known(false), Keep(false) {}
    void Record(HANDLE h)
    {
      Known = GetFileInformationByHandle(h, &Info) != FALSE &&
          (Info.nFileIndexHigh || Info.nFileIndexLow) &&
          !(Info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
    }
    void Capture()
    {
      HANDLE h = CreateFileW(LongPath(Path), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
          NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
      if (h == INVALID_HANDLE_VALUE)
        return;
      Record(h);
      CloseHandle(h);
    }
    static bool Rename(HANDLE h, const FString &to)
    {
      FString full;
      if (!NWindows::NFile::NDir::MyGetFullPathName(to, full))
        return false;
      full = LongPath(full);
      const DWORD bytes = full.Len() * sizeof(wchar_t);
      const DWORD size = sizeof(FILE_RENAME_INFO) + bytes;
      CByteBuffer buf(size);
      FILE_RENAME_INFO *info = (FILE_RENAME_INFO *)(Byte *)buf;
      memset(info, 0, size);
      info->FileNameLength = bytes;
      memcpy(info->FileName, full.Ptr(), bytes);
      return SetFileInformationByHandle(h, FileRenameInfo, info, size) != FALSE;
    }
    // Delete through the checked handle only. Never recurse or follow links.
    bool Remove(bool backup = false, bool restore = false) const
    {
      if (!Known)
        return false;
      HANDLE h = CreateFileW(LongPath(Path), DELETE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ, NULL,
          OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
      if (h == INVALID_HANDLE_VALUE)
        return false;
      struct CCloser
      {
        HANDLE Handle;
        ~CCloser() { CloseHandle(Handle); }
      } closer = { h };
      BY_HANDLE_FILE_INFORMATION now;
      FILE_DISPOSITION_INFO disposition = { TRUE };
      const bool ok = GetFileInformationByHandle(h, &now) &&
          !(now.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
          now.dwVolumeSerialNumber == Info.dwVolumeSerialNumber &&
          now.nFileIndexHigh == Info.nFileIndexHigh && now.nFileIndexLow == Info.nFileIndexLow &&
          CompareFileTime(&now.ftCreationTime, &Info.ftCreationTime) == 0 &&
          ((now.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
           ((backup || now.nNumberOfLinks == 1) && now.nFileSizeHigh == Info.nFileSizeHigh &&
            now.nFileSizeLow == Info.nFileSizeLow &&
            CompareFileTime(&now.ftLastWriteTime, &Info.ftLastWriteTime) == 0)) &&
          (restore ? Rename(h, Original) :
           SetFileInformationByHandle(h, FileDispositionInfo, &disposition, sizeof(disposition)) != FALSE);
      return ok;
    }
  };
  CObjectVector<CEntry> _entries;
  FString _dest;
  UString _prefix;
  UStringVector _parent;
  bool _done, _single, _seen;
  IFolderArchiveExtractCallback *_progress;
  void Report(const CEntry &entry) const
  {
    UString message("Cannot clean up or restore: ");
    message += entry.Path;
    if (!entry.Original.IsEmpty())
    {
      message += L" -> ";
      message += entry.Original;
    }
    _progress->MessageError(message);
  }
  static FString Unique(const FString &parent)
  {
    GUID id;
    if (CoCreateGuid(&id) != S_OK)
      return FString();
    wchar_t name[40];
    StringFromGUID2(id, name, 40);
    return parent + L".7z-" + name;
  }
public:
  FString Path;
  bool Staged, Failed;
  explicit CTarOutput(IFolderArchiveExtractCallback *progress):
      _done(false), _single(false), _seen(false), _progress(progress), Staged(false), Failed(false) {}
  ~CTarOutput()
  {
    if (_done)
      return;
    for (unsigned i = _entries.Size(); i; --i)
    {
      const CEntry &entry = _entries[i - 1];
      try
      {
        const bool backup = !entry.Original.IsEmpty();
        if (!entry.Remove(backup, backup) &&
            (backup || GetFileAttributesW(LongPath(entry.Path)) != INVALID_FILE_ATTRIBUTES))
          Report(entry);
      }
      catch (...) {} // Continue restoring earlier entries even if reporting fails.
    }
  }
  HRESULT Begin(const FString &dest, const UString &prefix, int mode, bool all)
  {
    using namespace NWindows::NFile;
    Path = dest;
    if (all && (mode == NExtract::NPathMode::kFullPaths || mode == NExtract::NPathMode::kCurPaths)
        && NDir::MyGetFullPathName(dest, _dest))
    {
      while (_dest.Len() > 3 && IsPathSepar(_dest.Back()))
        _dest.DeleteBack();
      FString parent;
      if (_dest.Len() > 3 && _dest[1] == L':' &&
          GetFileAttributesW(_dest) == INVALID_FILE_ATTRIBUTES &&
          NDir::GetOnlyDirPrefix(_dest, parent) && NDir::CreateComplexDir(parent))
      {
        const FString stage = Unique(parent);
        if (!stage.IsEmpty() && CreateDirectoryW(stage, NULL))
        {
          Path = stage;
          Directory(stage);
          Staged = true;
          _prefix = prefix;
          _single = !prefix.IsEmpty();
          return S_OK;
        }
      }
    }
    if (!NDir::CreateComplexDir(dest))
      return GetLastError_noZero_HRESULT();
    return S_OK;
  }
  void Observe(const CReadArcItem &item)
  {
    if (!_single)
      return;
    const UStringVector &parts = item.PathParts;
    const unsigned start = SkipTarDots(parts);
    if (start == parts.Size() && item.IsDir)
      return;
    _seen = true;
    if (start == parts.Size() || CompareFileNames(parts[start], _prefix) != 0 ||
        (start + 1 == parts.Size() && !item.IsDir))
      _single = false;
  }
  bool ReuseParent(const CReadArcItem &item)
  {
    const UStringVector &parts = item.PathParts;
    if (!Staged || item.IsDir || parts.Size() < 2)
    {
      _parent.Clear();
      return false;
    }
    unsigned i = 0;
    while (i < _parent.Size() && i + 1 < parts.Size() && parts[i] == _parent[i])
      ++i;
    if (i == _parent.Size() && i + 1 == parts.Size())
      return true;
    _parent = parts;
    _parent.DeleteBack();
    return false;
  }
  void Directory(const FString &path)
  {
    CEntry &entry = _entries.AddNew();
    entry.Path = path;
    entry.Capture();
  }
  void Created(const FString &path, HANDLE h, bool placeholder = false)
  {
    CEntry &entry = _entries.AddNew();
    entry.Path = path;
    if (!Staged || placeholder)
      entry.Record(h);
  }
  void Written(HANDLE h)
  {
    if (!_entries.IsEmpty())
      _entries.Back().Record(h);
  }
  HRESULT Backup(const FString &path, const FString *keepAs = NULL)
  {
    FString parent;
    if (!NWindows::NFile::NDir::GetOnlyDirPrefix(path, parent))
      return E_FAIL;
    CEntry &entry = _entries.AddNew();
    entry.Keep = keepAs != NULL;
    entry.Path = keepAs ? *keepAs : Unique(parent);
    entry.Original = path;
    HANDLE h = CreateFileW(LongPath(path), DELETE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
        NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE)
    {
      const HRESULT hr = GetLastError_noZero_HRESULT();
      _entries.DeleteBack();
      return hr;
    }
    entry.Record(h);
    HRESULT hr = S_OK;
    try
    {
      if (entry.Path.IsEmpty() || !entry.Known ||
          (entry.Info.dwFileAttributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY)))
        hr = HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED);
      else if (!CEntry::Rename(h, entry.Path))
        hr = GetLastError_noZero_HRESULT();
      else
      {
        // NTFS can tunnel the creation time of a recently deleted name.
        // Refresh it through the original handle, never by reopening the path.
        BY_HANDLE_FILE_INFORMATION renamed;
        if (GetFileInformationByHandle(h, &renamed))
          entry.Info.ftCreationTime = renamed.ftCreationTime;
      }
    }
    catch (...)
    {
      CloseHandle(h);
      _entries.DeleteBack();
      throw;
    }
    CloseHandle(h);
    if (hr != S_OK)
    {
      _entries.DeleteBack();
      return hr;
    }
    return S_OK;
  }
  HRESULT Commit()
  {
    if (Failed)
      return E_FAIL;
    // Backups inside the working tree must be removed before its rename.
    if (Staged)
    {
      FOR_VECTOR (i, _entries)
        if (!_entries[i].Keep && !_entries[i].Original.IsEmpty())
        {
          if (!_entries[i].Remove(true))
            return E_FAIL;
          _entries[i].Original.Empty();
          _entries[i].Known = false;
        }
      FString source = Path;
      if (_single && _seen)
      {
        source.Add_PathSepar();
        source += _prefix;
        const DWORD attr = GetFileAttributesW(LongPath(source));
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY) ||
            (attr & FILE_ATTRIBUTE_REPARSE_POINT))
          return E_FAIL;
      }
      if (!MoveFileW(LongPath(source), LongPath(_dest)))
        return GetLastError_noZero_HRESULT();
      if (source != Path && !_entries[0].Remove())
      {
        _done = true;
        Report(_entries[0]);
        return E_FAIL;
      }
    }
    _done = true;
    if (Staged)
      return S_OK;
    FOR_VECTOR (i, _entries)
      if (!_entries[i].Keep && !_entries[i].Original.IsEmpty() && !_entries[i].Remove(true))
      {
        Failed = true;
        Report(_entries[i]);
      }
    return Failed ? E_FAIL : S_OK;
  }
};
#endif
