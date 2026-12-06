/** Lightweight in-memory FAT open trace used by the elish bring-up build. */
#ifndef ELISH_FS_TRACE_H_
#define ELISH_FS_TRACE_H_

#define ELISH_FS_TRACE_SIGNATURE  SIGNATURE_64 ('E','L','F','S','T','R','C','E')
#define ELISH_FS_TRACE_VERSION    1
#define ELISH_FS_TRACE_RECORDS    64
#define ELISH_FS_TRACE_NAME_CHARS 80
#define ELISH_FS_PERSIST_ADDRESS  0xB0400000UL
#define ELISH_FS_PERSIST_SIGNATURE SIGNATURE_64 ('E','L','F','S','P','E','R','S')

typedef struct {
  UINT64      Sequence;
  EFI_STATUS  Status;
  CHAR16      Name[ELISH_FS_TRACE_NAME_CHARS];
} ELISH_FS_TRACE_RECORD;

typedef struct {
  UINT64                 Signature;
  UINT32                 Version;
  UINT32                 Next;
  UINT32                 Count;
  UINT32                 Reserved;
  UINT64                 Sequence;
  ELISH_FS_TRACE_RECORD  Records[ELISH_FS_TRACE_RECORDS];
} ELISH_FS_TRACE;

typedef struct {
  UINT64          Signature;
  UINT32          Version;
  UINT32          Reserved;
  ELISH_FS_TRACE  Previous;
  ELISH_FS_TRACE  Current;
} ELISH_FS_PERSIST;

extern EFI_GUID        gElishFsTraceGuid;
extern ELISH_FS_TRACE  *gElishFsTrace;

#endif
