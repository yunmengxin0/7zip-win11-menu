// MenuCommands.cpp

#include "StdAfx.h"

#include <map>
#include <string>
#include "../../../Windows/DLL.h"
#include "../../../Windows/FileDir.h"
#include "../../../Windows/FileName.h"
#include "../../../Windows/ProcessUtils.h"

#include "../Common/ArchiveName.h"
#include "../Common/CompoundTar.h"
#include "../Common/CompressCall.h"
#include "../Common/ExtractingFilePath.h"
#include "../FileManager/FormatUtils.h"
#include "../FileManager/LangUtils.h"

#include "ContextMenuFlags.h"
#include "MenuCommands.h"
#include "resource.h"

using namespace NWindows;
using namespace NFile;

// The native menu owns the original naming and extension helpers.
UString GetSubFolderNameForExtract(const UString &arcName);
bool FindExt(const char *p, const UString &name, CStringFinder &finder);

static void ReduceString(UString &s)
{
  const unsigned kMaxSize = 64;
  if (s.Len() <= kMaxSize)
    return;
  unsigned left = kMaxSize / 2;
  unsigned right = s.Len() - kMaxSize / 2;
  if (IS_HIGH_SURROGATE(s[left - 1])) left--;
  if (IS_LOW_SURROGATE(s[right])) right++;
  s.Delete(left, right - left);
  s.Insert(left, L" ... ");
}

static UString GetQuotedReducedString(const UString &s)
{
  UString s2 = s;
  ReduceString(s2);
  return GetQuotedString(s2);
}

static const char * const kExtractExcludeExtensions =
  " 3gp"
  " aac ans ape asc asm asp aspx avi awk"
  " bas bat bmp"
  " c cs cls clw cmd cpp csproj css ctl cxx"
  " def dep dlg dsp dsw"
  " eps"
  " f f77 f90 f95 fla flac frm"
  " gif"
  " h hpp hta htm html hxx"
  " ico idl inc ini inl"
  " java jpeg jpg js"
  " la lnk log"
  " mak manifest wmv mov mp3 mp4 mpe mpeg mpg m4a"
  " ofr ogg"
  " pac pas pdf php php3 php4 php5 phptml pl pm png ps py pyo"
  " ra rb rc reg rka rm rtf"
  " sed sh shn shtml sln sql srt swa"
  " tcl tex tiff tta txt"
  " vb vcproj vbs"
  " mkv wav webm wma wv"
  " xml xsd xsl xslt"
  " ";

/* returns false, if extraction of that file extension is not expected */
static bool DoNeedExtract(const UString &name, CStringFinder &finder)
{
  return !FindExt(kExtractExcludeExtensions, name, finder);
}

// Read metadata without locking files against moves or opening their contents.
bool CZipMenu::CIdentity::Read(const FString &path)
{
  const DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
  const DWORD flags = FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT;
  HANDLE file = CreateFileW(path, 0, share, NULL, OPEN_EXISTING, flags, NULL);
  if (file == INVALID_HANDLE_VALUE)
  {
    UString extended;
    if (!NName::GetSuperPath(path, extended, true))
      return false;
    file = CreateFileW(extended, 0, share, NULL, OPEN_EXISTING, flags, NULL);
    if (file == INVALID_HANDLE_VALUE)
      return false;
  }
  BY_HANDLE_FILE_INFORMATION data;
  const BOOL ok = GetFileInformationByHandle(file, &data);
  CloseHandle(file);
  if (!ok)
    return false;
  Volume = data.dwVolumeSerialNumber;
  IndexHigh = data.nFileIndexHigh;
  IndexLow = data.nFileIndexLow;
  Created = data.ftCreationTime;
  IsDirectory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
  return true;
}

bool CZipMenu::CIdentity::SameAs(const CIdentity &other) const
{
  return Volume == other.Volume && IndexHigh == other.IndexHigh && IndexLow == other.IndexLow &&
      IsDirectory == other.IsDirectory && CompareFileTime(&Created, &other.Created) == 0;
}

// Bound the directory walk. If a lookup is ambiguous, remote, incomplete
// or expensive, fall back to individual no-follow handle checks.
bool CZipMenu::ReadDirectory(CRecordVector<CIdentity> &ids) const
{
  const unsigned count = _fileNames.Size();
  if (count < 64 || _fileNames[0].Len() < 4 || _fileNames[0][1] != L':')
    return false;
  const unsigned start = (unsigned)(_fileNames[0].ReverseFind_PathSepar() + 1);
  const UString dir = _fileNames[0].Left(start);
  if (start < 3 || GetDriveTypeW(dir.Left(3)) != DRIVE_FIXED)
    return false;
  std::map<std::wstring, unsigned> names;
  FOR_VECTOR (i, _fileNames)
  {
    const UString &path = _fileNames[i];
    if (path.Len() <= start || !path.IsPrefixedBy(dir) || NName::IsDevicePath(us2fs(path)) ||
        !names.emplace(path.Ptr(start), i).second)
      return false;
  }
  struct CDir
  {
    HANDLE Handle;
    ~CDir() { if (Handle != INVALID_HANDLE_VALUE) CloseHandle(Handle); }
  } handle = { CreateFileW(dir, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE |
      FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL) };
  BY_HANDLE_FILE_INFORMATION parent;
  if (handle.Handle == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(handle.Handle, &parent))
    return false;
  ids.ClearAndSetSize(count);
  UInt64 budget = (UInt64)count * 3 + 1024;
  alignas(8) Byte buf[16384];
  while (GetFileInformationByHandleEx(handle.Handle, FileIdBothDirectoryInfo, buf, sizeof(buf)))
  {
    const Byte *pos = buf;
    for (;;)
    {
      if (!budget--)
        return false;
      const FILE_ID_BOTH_DIR_INFO &ent = *(const FILE_ID_BOTH_DIR_INFO *)pos;
      const auto it = names.find(std::wstring(ent.FileName, ent.FileNameLength / sizeof(WCHAR)));
      if (it != names.end())
      {
        if ((ent.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || !ent.FileId.QuadPart)
          return false;
        CIdentity &id = ids[it->second];
        id.Volume = parent.dwVolumeSerialNumber;
        id.IndexHigh = (DWORD)ent.FileId.HighPart;
        id.IndexLow = ent.FileId.LowPart;
        id.Created.dwHighDateTime = (DWORD)ent.CreationTime.HighPart;
        id.Created.dwLowDateTime = ent.CreationTime.LowPart;
        id.IsDirectory = (ent.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        names.erase(it);
        if (names.empty())
          return true;
      }
      if (!ent.NextEntryOffset)
        break;
      pos += ent.NextEntryOffset;
    }
  }
  return false;
}

bool CZipMenu::Matches(const UStringVector &paths) const
{
  if (paths.Size() != _identities.Size())
    return false;
  if (&paths != &_fileNames)
    FOR_VECTOR (j, paths)
      if (paths[j] != _fileNames[j])
        return false;
  CRecordVector<CIdentity> ids;
  if (&paths == &_fileNames && ReadDirectory(ids))
  {
    FOR_VECTOR (j, ids)
      if (!ids[j].SameAs(_identities[j]))
        return false;
    return true;
  }
  FOR_VECTOR (i, paths)
  {
    CIdentity current;
    if (!current.Read(us2fs(paths[i])) || !current.SameAs(_identities[i]))
      return false;
  }
  return true;
}

bool CZipMenu::CanExtract() const
{
  CStringFinder finder;
  FOR_VECTOR (i, _fileNames)
  {
    const UString &path = _fileNames[i];
    if (_identities[i].IsDirectory || !DoNeedExtract(path.Ptr(path.ReverseFind_PathSepar() + 1), finder))
      return false;
  }
  return true;
}

CZipMenu::CCommand &CZipMenu::Add(EAction action, const UString &title)
{
  CCommand &item = Commands.AddNew();
  item.Action = action;
  item.Title = title;
  return item;
}

HRESULT CZipMenu::Build()
{
  Commands.Clear();
  if (_fileNames.IsEmpty())
    return S_OK;

  // Shell previews can be partial or stale. Validate the entire selection.
  NFind::CFileInfo first;
  if (ReadDirectory(_identities))
  {
    if (!first.Find(us2fs(_fileNames[0])) || first.IsDir() != _identities[0].IsDirectory)
      return S_OK;
  }
  else
  {
    _identities.ClearAndReserve(_fileNames.Size());
    FOR_VECTOR (i, _fileNames)
    {
      CIdentity identity;
      const FString &path = us2fs(_fileNames[i]);
      if (NName::IsDevicePath(path) || !identity.Read(path))
        return S_OK;
      if (i == 0 && (!first.Find(path) || first.IsDir() != identity.IsDirectory))
        return S_OK;
      _identities.AddInReserved(identity);
    }
  }
  FString prefix;
  NDir::GetOnlyDirPrefix(us2fs(_fileNames.Front()), prefix);

  #ifdef Z7_LANG
  LoadLangOneTime();
  #endif
  Settings.Load();
  const UInt32 flags = Settings.Flags;
  const bool single = _fileNames.Size() == 1;
  const UString folder = fs2us(prefix);

  CStringFinder finder;
  const bool canOpen = single && !first.IsDir() && DoNeedExtract(fs2us(first.Name), finder);
  const bool hasOpen = canOpen && (flags & NContextMenuFlags::kOpen) != 0;
  if (hasOpen)
    Add(kOpen, LangString(IDS_CONTEXT_OPEN));

  const UInt32 extractFlags = NContextMenuFlags::kExtract | NContextMenuFlags::kExtractHere |
      NContextMenuFlags::kExtractTo | NContextMenuFlags::kTest;
  if ((flags & extractFlags) && CanExtract())
  {
    UString subFolder ('*');
    if (single)
    {
      const UString name = fs2us(first.Name);
      UString tarName;
      subFolder = GetCompoundTarName(name, tarName) ?
          Get_Correct_FsFile_Name(tarName) : GetSubFolderNameForExtract(name);
    }
    subFolder.Add_PathSepar();
    if (flags & NContextMenuFlags::kExtract)
      Add(kExtract, LangString(IDS_CONTEXT_EXTRACT)).Folder = folder + subFolder;
    if (flags & NContextMenuFlags::kExtractHere)
      Add(kExtractHere, LangString(IDS_CONTEXT_EXTRACT_HERE)).Folder = folder;
    if (flags & NContextMenuFlags::kExtractTo)
    {
      const UString title = MyFormatNew(LangString(IDS_CONTEXT_EXTRACT_TO), GetQuotedReducedString(subFolder));
      Add(kExtractTo, title).Folder = folder + subFolder;
    }
    if (flags & NContextMenuFlags::kTest)
      Add(kTest, LangString(IDS_CONTEXT_TEST));
  }

  static const struct
  {
    UInt32 Flag;
    const char *Type;
    bool Email;
    UINT Resource;
  } compress[] =
  {
    { NContextMenuFlags::kCompress, "", false, IDS_CONTEXT_COMPRESS },
    { NContextMenuFlags::kCompressEmail, "", true, IDS_CONTEXT_COMPRESS_EMAIL },
    { NContextMenuFlags::kCompressTo7z, "7z", false, IDS_CONTEXT_COMPRESS_TO },
    { NContextMenuFlags::kCompressTo7zEmail, "7z", true, IDS_CONTEXT_COMPRESS_TO_EMAIL },
    { NContextMenuFlags::kCompressToZip, "zip", false, IDS_CONTEXT_COMPRESS_TO },
    { NContextMenuFlags::kCompressToZipEmail, "zip", true, IDS_CONTEXT_COMPRESS_TO_EMAIL }
  };

  UString baseName, archive;
  for (unsigned i = 0; i < Z7_ARRAY_SIZE(compress); i++)
  {
    const auto &type = compress[i];
    if (!(flags & type.Flag))
      continue;
    if (archive.IsEmpty())
      archive = CreateArchiveName(_fileNames, false, single ? &first : NULL, baseName);
    UString name = archive;
    UString title = LangString(type.Resource);
    if (*type.Type)
    {
      UString ext (".");
      ext += type.Type;
      name += ext;
      if (!type.Email && name.IsEqualTo_NoCase(fs2us(first.Name)))
        continue;
      title = MyFormatNew(title, GetQuotedReducedString(archive + ext));
    }
    CCommand &cmd = Add(kCompress, title);
    cmd.ArcName = name;
    cmd.ArcType = type.Type;
    cmd.Email = type.Email;
    if (!cmd.Email)
      cmd.Folder = folder;
  }

  return S_OK;
}

HRESULT CZipMenu::InvokeItem(unsigned index) const
{
  if (index >= Commands.Size() || _fileNames.IsEmpty())
    return E_INVALIDARG;
  const CCommand &cmd = Commands[index];
  switch (cmd.Action)
  {
    case kOpen:
    {
      UString params = GetQuotedString(_fileNames.Front());
      const UString exe = fs2us(NDLL::GetModuleDirPrefix()) + L"7zFM.exe";
      const WRes res = MyCreateProcess(exe, params);
      return HRESULT_FROM_WIN32(res);
    }
    case kExtract:
    case kExtractHere:
    case kExtractTo:
      ExtractArchives(_fileNames, cmd.Folder, cmd.Action == kExtract,
          cmd.Action == kExtractTo && Settings.ElimDup.Val, Settings.WriteZone);
      break;
    case kTest:
      TestArchives(_fileNames, false);
      break;
    case kCompress:
    {
      const bool dialog = cmd.ArcType.IsEmpty();
      return CompressFiles(cmd.Folder, cmd.ArcName, cmd.ArcType, dialog,
          _fileNames, cmd.Email, dialog, false);
    }
  }
  return S_OK;
}
