#ifndef ZIP7_MENU_HOST_POLICY_H
#define ZIP7_MENU_HOST_POLICY_H

#include <windows.h>

namespace SevenZipMenu {
enum HostMode { Auto = 0, ShowModern = 1, ClassicOnly = 2 };
static const wchar_t kSettingsKey[] = L"Software\\7-Zip\\Windows11Menu";

inline DWORD ReadHostMode()
{
  HKEY key = NULL;
  DWORD value = Auto, type = 0, size = sizeof(value);
  if (RegOpenKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS)
  {
    LONG result = RegQueryValueExW(key, L"HostMode", NULL, &type, reinterpret_cast<BYTE *>(&value), &size);
    RegCloseKey(key);
    if (result != ERROR_SUCCESS || type != REG_DWORD || size != sizeof(value) || value > ClassicOnly)
      value = Auto;
  }
  return value;
}

inline LONG WriteHostMode(DWORD mode)
{
  if (mode > ClassicOnly) return ERROR_INVALID_PARAMETER;
  HKEY key = NULL;
  LONG result = RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, NULL, 0, KEY_SET_VALUE, NULL, &key, NULL);
  if (result == ERROR_SUCCESS)
  {
    result = RegSetValueExW(key, L"HostMode", 0, REG_DWORD, reinterpret_cast<const BYTE *>(&mode), sizeof(mode));
    RegCloseKey(key);
  }
  return result;
}
}
#endif
