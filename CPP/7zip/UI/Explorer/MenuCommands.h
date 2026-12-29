// MenuCommands.h

#ifndef ZIP7_INC_MENU_COMMANDS_H
#define ZIP7_INC_MENU_COMMANDS_H

#include "../../../Windows/Shell.h"
#include "../Common/ZipRegistry.h"

// Immutable after publication to Win11 subcommands. Native menus use ContextMenu.cpp.
class CZipMenu
{
public:
  enum EAction { kOpen, kExtract, kExtractHere, kExtractTo, kTest, kCompress };
  struct CCommand
  {
    EAction Action;
    bool Email;
    UString Title;
    UString Folder;
    UString ArcName;
    UString ArcType;
    CCommand(): Action(kOpen), Email(false) {}
  };

  UStringVector _fileNames;
  CContextMenuInfo Settings;
  CObjectVector<CCommand> Commands;

  bool Matches(const UStringVector &paths) const;
  HRESULT Build();
  HRESULT InvokeItem(unsigned index) const;

private:
  struct CIdentity
  {
    DWORD Volume;
    DWORD IndexHigh;
    DWORD IndexLow;
    FILETIME Created;
    bool IsDirectory;

    bool Read(const FString &path);
    bool SameAs(const CIdentity &other) const;
  };
  CRecordVector<CIdentity> _identities;
  bool ReadDirectory(CRecordVector<CIdentity> &ids) const;
  bool CanExtract() const;
  CCommand &Add(EAction action, const UString &title);
};

#endif
