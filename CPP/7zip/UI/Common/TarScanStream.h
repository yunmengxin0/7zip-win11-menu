#ifndef ZIP7_INC_TAR_SCAN_STREAM_H
#define ZIP7_INC_TAR_SCAN_STREAM_H

// Cache only bytes consumed during the optional layout scan. If the first
// nonmatching item comes late, replay the prefix and continue the same pipe.
Z7_CLASS_IMP_COM_1(CScanStream, ISequentialInStream)
  static const UInt32 kBlock = 1 << 18;
  static const UInt32 kBlocks = 128;
  IProgress *_progress;
  UInt64 _packSize;
  Byte *_blocks[kBlocks];
  UInt32 _limit;
  UInt32 _size;
  UInt32 _pos;
  bool _record;
public:
  CMyComPtr<ISequentialInStream> Source;
  static const UInt32 kLimit = kBlock * kBlocks;
  CScanStream(): _progress(NULL), _packSize(0), _limit(kLimit), _size(0), _pos(0), _record(true) {}
  ~CScanStream() { Discard(); }
  bool Enable(const CArc &outer, UInt64 packSize)
  {
    MEMORYSTATUSEX memory = {};
    memory.dwLength = sizeof(memory);
    if (!GlobalMemoryStatusEx(&memory))
      return false;
    const UInt64 available = memory.ullAvailPhys < memory.ullAvailPageFile ?
        memory.ullAvailPhys : memory.ullAvailPageFile;
    if (available / 64 < kLimit)
      _limit = (UInt32)(available / 64 / kBlock) * kBlock;
    if (!_limit || packSize > _limit)
      return false;
    // The outer size may wrap for gzip or describe only the final member.
    // Use it as a hint only. Read() always checks the real byte count.
    UInt64 size = 0;
    bool known = false;
    return outer.GetItem_Size(0, size, known) != S_OK || !known || size <= _limit;
  }
  bool Available() const { return _record; }
  void Rewind(IProgress *progress, UInt64 packSize)
  {
    _record = false;
    _progress = progress;
    _packSize = packSize;
  }
  void Discard()
  {
    _record = false;
    for (UInt32 i = 0; i * kBlock < _size; ++i)
      MyFree(_blocks[i]);
    _size = _pos = 0;
  }
};

Z7_COM7F_IMF(CScanStream::Read(void *data, UInt32 size, UInt32 *processed))
{
  if (processed)
    *processed = 0;
  if (!size)
    return S_OK;
  if (!_record && _pos < _size)
  {
    const UInt32 offset = _pos % kBlock;
    if (size > _size - _pos) size = _size - _pos;
    if (size > kBlock - offset) size = kBlock - offset;
    memcpy(data, _blocks[_pos / kBlock] + offset, size);
    _pos += size;
    if (processed) *processed = size;
    // Only a completed scan owns the second half of the progress range.
    // During a partial replay the live decoder still reports progress.
    if (_progress && (_pos == _size || _pos % kBlock == 0))
    {
      const UInt64 half = _packSize >> 1;
      const UInt64 done = half + (_packSize - half) * _pos / _size;
      RINOK(_progress->SetCompleted(&done))
    }
    if (_pos == _size) Discard();
    return S_OK;
  }
  if (!Source)
    return S_OK;
  UInt32 count = 0;
  const HRESULT res = Source->Read(data, size, &count);
  if (processed) *processed = count;
  if (_record && count)
  {
    if (count > _limit - _size)
      Discard();
    else
    {
      const Byte *src = (const Byte *)data;
      while (count)
      {
        const UInt32 index = _size / kBlock;
        const UInt32 offset = _size % kBlock;
        if (!offset)
        {
          _blocks[index] = (Byte *)MyAlloc(kBlock);
          if (!_blocks[index])
          {
            Discard();
            break;
          }
        }
        const UInt32 part = count < kBlock - offset ? count : kBlock - offset;
        memcpy(_blocks[index] + offset, src, part);
        _size += part;
        src += part;
        count -= part;
      }
    }
  }
  return res;
}

#endif
