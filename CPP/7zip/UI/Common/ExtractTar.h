// ExtractTar.h

#ifndef ZIP7_INC_EXTRACT_TAR_H
#define ZIP7_INC_EXTRACT_TAR_H

#include "Extract.h"

HRESULT ExtractTar(CCodecs *codecs, const CArc &outer, UInt64 packSize,
    const UString &base, const UString &elimPrefix, const FString &outDir,
    const CExtractOptions &options, const NWildcard::CCensorNode &censor,
    IFolderArchiveExtractCallback *progress, CArchiveExtractCallback *ecs);

#endif
