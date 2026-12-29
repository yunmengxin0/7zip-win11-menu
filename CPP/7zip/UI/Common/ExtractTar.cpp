// ExtractTar.cpp

#include "StdAfx.h"

#include "../../../../C/Alloc.h"
#include "../../../Common/MyCom.h"
#include "../../../Windows/Thread.h"
#include "../../Common/StreamBinder.h"
#include "ExtractTar.h"
#include "CompoundTar.h"
#include "TarOutput.h"

namespace {

// 外层只负责解码。管道按读取速度传递数据，文件名、覆盖和链接均由原来的解压回调处理。
Z7_CLASS_IMP_COM_2(CDecoder, IArchiveExtractCallback, ICompressProgressInfo)
  Z7_IFACE_COM7_IMP(IProgress)
public:
  IInArchive *Archive;
  IProgress *Progress;
  ICompressProgressInfo *Ratio;
  CMyComPtr<ISequentialOutStream> Writer;
  HRESULT Result;
  // 需要先核对同名目录时，检查与解包各占一半。首项就不匹配时直接恢复为单次读取。
  UInt64 Offset;
  LONG Shift;
};

Z7_COM7F_IMF(CDecoder::SetTotal(UInt64)) { return S_OK; }

Z7_COM7F_IMF(CDecoder::SetCompleted(const UInt64 *value))
{
  const LONG shift = InterlockedCompareExchange(&Shift, 0, 0);
  const UInt64 pos = Offset + (value ? (*value >> shift) : 0);
  return Progress->SetCompleted(value ? &pos : NULL);
}

Z7_COM7F_IMF(CDecoder::SetRatioInfo(const UInt64 *inSize, const UInt64 *outSize))
  { return Ratio->SetRatioInfo(inSize, outSize); }

Z7_COM7F_IMF(CDecoder::GetStream(UInt32 index, ISequentialOutStream **stream, Int32 mode))
{
  *stream = NULL;
  if (index != 0 || mode != NArchive::NExtract::NAskMode::kExtract)
    return E_UNEXPECTED;
  *stream = Writer;
  (*stream)->AddRef();
  return S_OK;
}

Z7_COM7F_IMF(CDecoder::PrepareOperation(Int32)) { return S_OK; }

Z7_COM7F_IMF(CDecoder::SetOperationResult(Int32 result))
{
  using namespace NArchive::NExtract::NOperationResult;
  switch (result)
  {
    case kOK: return S_OK;
    case kCRCError: return HRESULT_FROM_WIN32(ERROR_CRC);
    case kUnexpectedEnd: return HRESULT_FROM_WIN32(ERROR_HANDLE_EOF);
    case kUnsupportedMethod: return E_NOTIMPL;
    default: return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
  }
}

static THREAD_FUNC_DECL Decode(void *param)
{
  CDecoder *d = static_cast<CDecoder *>(param);
  const UInt32 index = 0;
  d->Result = d->Archive->Extract(&index, 1, 0, d);
  d->Writer.Release();
  return THREAD_FUNC_RET_ZERO;
}

// 顺序 TAR 没有预先可知的总大小。只用外层压缩字节更新进度，内层仍响应暂停和取消。
Z7_CLASS_IMP_COM_1(CTarCallback, IArchiveExtractCallback)
  Z7_IFACE_COM7_IMP(IProgress)
public:
  IArchiveExtractCallback *Target;
  IProgress *Progress;
};

Z7_COM7F_IMF(CTarCallback::SetTotal(UInt64)) { return S_OK; }
Z7_COM7F_IMF(CTarCallback::SetCompleted(const UInt64 *)) { return Progress->SetCompleted(NULL); }
Z7_COM7F_IMF(CTarCallback::GetStream(UInt32 index, ISequentialOutStream **stream, Int32 mode))
{
  *stream = NULL;
  if ((index & 63) == 0)
  {
    RINOK(Progress->SetCompleted(NULL))
  }
  return Target->GetStream(index, stream, mode);
}
Z7_COM7F_IMF(CTarCallback::PrepareOperation(Int32 mode)) { return Target->PrepareOperation(mode); }
Z7_COM7F_IMF(CTarCallback::SetOperationResult(Int32 result))
{
  RINOK(Target->SetOperationResult(result))
  return result == NArchive::NExtract::NOperationResult::kOK ? S_OK : HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
}

#include "TarScanStream.h"

class CTarPipe
{
  CStreamBinder _binder;
  CMyComPtr<ISequentialInStream> _reader;
  CMyComPtr2_Create<IArchiveExtractCallback, CDecoder> _decoder;
  NWindows::CThread _thread;
public:
  CArc Tar;
  CMyComPtr2_Create<ISequentialInStream, CScanStream> Scan;

  HRESULT OpenTar(const COpenOptions &op)
  {
    COpenOptions inner = op;
    inner.seqStream = _reader;
    return Tar.OpenStream(inner);
  }

  HRESULT Replay(const COpenOptions &op, UInt64 packSize)
  {
    if (Tar.Archive)
    {
      RINOK(Tar.Close())
      Tar.Archive.Release();
    }
    Scan->Rewind(Scan->Source ? NULL : _decoder->Progress, packSize);
    _reader = Scan.Interface();
    return OpenTar(op);
  }

  ~CTarPipe() { Stop(); }

  HRESULT Stop()
  {
    // 必须先释放读端，避免取消或内层错误后等待一个正在写入的线程。
    if (Tar.Archive)
    {
      Tar.Close();
      Tar.Archive.Release();
    }
    Scan->Source.Release();
    _reader.Release();
    if (!_thread.IsCreated())
      return S_OK;
    const WRes res = _thread.Wait_Close();
    return res == 0 ? _decoder->Result : HRESULT_FROM_WIN32(res);
  }

  void UseFullProgress() { InterlockedExchange(&_decoder->Shift, 0); }

  void UseSinglePass()
  {
    Scan->Discard();
    UseFullProgress();
  }

  HRESULT Start(const COpenOptions &op, IInArchive *outer, CArchiveExtractCallback *ecs,
      UInt64 offset, LONG shift, bool cache = false)
  {
    RINOK(_binder.Create_ReInit())
    _binder.CreateStreams2(_reader, _decoder->Writer);
    _decoder->Archive = outer;
    _decoder->Progress = static_cast<IArchiveExtractCallback *>(ecs);
    _decoder->Ratio = ecs;
    _decoder->Offset = offset;
    _decoder->Shift = shift;
    if (cache)
    {
      Scan->Source = _reader;
      _reader = Scan.Interface();
    }
    else
      Scan->Discard();
    RINOK(OpenTar(op))
    const WRes res = _thread.Create(Decode, _decoder.ClsPtr());
    return HRESULT_FROM_WIN32(res);
  }

  HRESULT Finish(HRESULT innerResult = S_OK)
  {
    // TAR 解析器可能提前遇到结束块。读完外层以验证校验码，并检查顺序读取时才产生的错误。
    NWindows::NCOM::CPropVariant flags;
    RINOK(Tar.Archive->GetArchiveProperty(kpidErrorFlags, &flags))
    const UInt32 errors = GetOpenArcErrorFlags(flags);
    if (innerResult == S_OK && errors == 0)
    {
      Byte tail[1 << 14];
      UInt32 size;
      do
      {
        RINOK(_reader->Read(tail, sizeof(tail), &size))
      }
      while (size);
    }
    const HRESULT outerResult = Stop();
    // 取消外层解码会使 TAR 先读到短数据。等待写端退出后再区分用户取消和包损坏。
    if (outerResult == E_ABORT || innerResult == E_ABORT)
      return E_ABORT;
    if (FAILED(innerResult))
      return innerResult;
    if (outerResult != S_OK && outerResult != k_My_HRESULT_WritingWasCut)
      return outerResult;
    if (errors & kpv_ErrorFlags_UnexpectedEnd)
      return HRESULT_FROM_WIN32(ERROR_HANDLE_EOF);
    if (errors || innerResult == S_FALSE)
      return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    return outerResult;
  }
};

enum ELayout { kEmpty, kDifferentRoot, kMixedRoots, kSingleRoot };

// 只有整个压缩包都在同一目录下才能移除这层目录。首个条目不匹配时继续使用当前流。
static HRESULT CheckPrefix(const CArc &tar, const UString &prefix, ELayout &layout, IProgress *progress)
{
  CReadArcItem item;
  bool foundRoot = false;
  for (UInt32 i = 0; ; ++i)
  {
    if ((i & 63) == 0)
    {
      RINOK(progress->SetCompleted(NULL))
    }
    const HRESULT res = tar.GetItem(i, item);
    // 顺序 TAR 用 E_INVALIDARG 表示已经没有下一项，具体的格式错误由 Finish 读取。
    if (res == E_INVALIDARG)
    {
      layout = foundRoot ? kSingleRoot : (i ? kMixedRoots : kEmpty);
      return S_OK;
    }
    RINOK(res)
    const UStringVector &parts = item.PathParts;
    const unsigned start = SkipTarDots(parts);
    if (start == parts.Size() && item.IsDir)
      continue;
    if (start == parts.Size() || CompareFileNames(parts[start], prefix) != 0 ||
        (start + 1 == parts.Size() && !item.IsDir))
    {
      layout = i ? kMixedRoots : kDifferentRoot;
      return S_OK;
    }
    foundRoot = true;
  }
}

}

HRESULT ExtractTar(CCodecs *codecs, const CArc &outer, UInt64 packSize,
    const UString &base, const UString &elimPrefix, const FString &destination,
    const CExtractOptions &options, const NWildcard::CCensorNode &censor,
    IFolderArchiveExtractCallback *progress, CArchiveExtractCallback *ecs)
{
  COpenOptions op;
  op.codecs = codecs;
  op.props = &options.Properties;
  op.openType.FormatIndex = codecs->FindFormatForArchiveType(UString("tar"));
  if (op.openType.FormatIndex < 0)
    return E_NOTIMPL;
  op.stdInMode = true;
  CTarOutput output(progress);
  RINOK(output.Begin(destination, elimPrefix, options.PathMode, censor.AreAllAllowed()))
  const FString &outDir = output.Path;
  CTarPipe pipe;
  pipe.Tar.Path = base + L".tar";
  pipe.Tar.MTime = outer.MTime;
  UStringVector removeParts;
  ecs->Init(options.NtOptions, &censor, &pipe.Tar, progress, false, false,
      outDir, removeParts, false, packSize);
  CArchiveExtractCallback_Closer closer(ecs);
  IArchiveExtractCallback *target = ecs;
  RINOK(target->SetTotal(packSize))
  const bool checkPrefix = !output.Staged && !elimPrefix.IsEmpty();
  // Avoid allocating a scan cache when the compressed file alone exceeds it.
  const bool cache = checkPrefix && pipe.Scan->Enable(outer, packSize);
  RINOK(pipe.Start(op, outer.Archive, ecs, 0, checkPrefix ? 1 : 0, cache))
  if (checkPrefix)
  {
    ELayout layout;
    const HRESULT check = CheckPrefix(pipe.Tar, elimPrefix, layout, progress);
    if (check != S_OK)
      return pipe.Finish(check);
    if (layout == kEmpty)
    {
      RINOK(pipe.Finish())
      RINOK(closer.Close())
      RINOK(target->SetCompleted(&packSize))
      return output.Commit();
    }
    if (layout == kDifferentRoot)
      pipe.UseSinglePass();
    else
    {
      if (layout == kSingleRoot)
      {
        RINOK(pipe.Finish())
        removeParts.Add(elimPrefix);
        ecs->Init(options.NtOptions, &censor, &pipe.Tar, progress, false, false,
            outDir, removeParts, false, packSize);
      }
      if (pipe.Scan->Available())
      {
        if (layout == kMixedRoots)
          pipe.UseFullProgress();
        RINOK(pipe.Replay(op, packSize))
      }
      else
      {
        const HRESULT res = pipe.Stop();
        // 已发现多个根目录，主动关闭读端时允许写端返回管道已截断。
        if (res != S_OK && res != k_My_HRESULT_WritingWasCut)
          return res;
        RINOK(pipe.Start(op, outer.Archive, ecs, packSize >> 1, 1))
      }
    }
  }
  pipe.Tar.StripTarDots = !removeParts.IsEmpty();
  ecs->Is_elimPrefix_Mode = !removeParts.IsEmpty();
  CMyComPtr2_Create<IArchiveExtractCallback, CTarCallback> callback;
  callback->Target = target;
  callback->Progress = progress;
  pipe.Tar.TarOutput = &output;
  const HRESULT result = pipe.Tar.Archive->Extract(NULL, (UInt32)(Int32)-1, 0, callback);
  // Resolve deferred links only after both decoders have accepted the stream.
  const HRESULT verified = pipe.Finish(result);
  if (verified != S_OK)
    output.Failed = true;
  const HRESULT closeResult = closer.Close();
  RINOK(verified)
  RINOK(closeResult)
  RINOK(target->SetCompleted(&packSize))
  return output.Commit();
}
