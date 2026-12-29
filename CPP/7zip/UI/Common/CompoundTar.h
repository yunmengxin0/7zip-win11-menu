// CompoundTar.h

#ifndef ZIP7_INC_COMPOUND_TAR_H
#define ZIP7_INC_COMPOUND_TAR_H

#include "../../../Common/MyString.h"

inline unsigned SkipTarDots(const UStringVector &parts)
{
  unsigned i = 0;
  while (i < parts.Size() && parts[i] == L".")
    ++i;
  return i;
}

// 菜单和解压程序共用同一组后缀。普通单层压缩文件不能按 TAR 解包。
inline const char *GetCompoundTarName(const UString &path, UString &base)
{
  static const struct { const char *Suffix; const char *Format; } formats[] =
  {
    { ".tar.gz",   "gzip"  }, { ".tgz",  "gzip"  },
    { ".tar.xz",   "xz"    }, { ".txz",  "xz"    },
    { ".tar.bz2",  "bzip2" }, { ".tbz2", "bzip2" },
    { ".tar.zst",  "zstd"  }, { ".tzst", "zstd"  },
    { ".tar.lzma", "lzma"  },
    { ".tbz",      "bzip2" }, { ".tb2",  "bzip2" },
    { ".tlz",      "lzma"  }, { ".tar.gzip", "gzip" },
    { ".tar.bzip2", "bzip2" }, { ".tar.zstd", "zstd" }
  };
  const unsigned start = (unsigned)(path.ReverseFind_PathSepar() + 1);
  for (unsigned i = 0; i < Z7_ARRAY_SIZE(formats); ++i)
  {
    const unsigned len = MyStringLen(formats[i].Suffix);
    if (path.Len() - start <= len)
      continue;
    const unsigned pos = path.Len() - len;
    if (!StringsAreEqualNoCase_Ascii(path.Ptr(pos), formats[i].Suffix))
      continue;
    base = path.Mid(start, pos - start);
    base.TrimRight();
    if (!base.IsEmpty())
      return formats[i].Format;
  }
  return NULL;
}

#endif
