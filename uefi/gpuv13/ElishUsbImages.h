// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Protocol/DriverBinding.h>
#include <Protocol/RamDisk.h>
#include <Protocol/AcpiTable.h>
#include <IndustryStandard/Acpi.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/PrintLib.h>
#ifdef ELISH_USBFN_ENUM_TEST
// v164: the KernelErrataPatcher PCIe0 / QCA6390 bring-up, reused here so
// fastboot "getvar:wifi-*" can probe the Wi-Fi endpoint's BAR0 and hand the
// results back with "upload" (no screen photos).  Same accessors as there.
#define ELISH_RD32(Address) (*(volatile UINT32 *)(UINTN)(Address))
#define ELISH_WR32(Address, Value)                                            \
  do {                                                                        \
    *(volatile UINT32 *)(UINTN)(Address) = (UINT32)(Value);                   \
    MemoryFence();                                                            \
  } while (0)
#define ELISH_UDELAY(Microseconds) gBS->Stall(Microseconds)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../../Drivers/KernelErrataPatcher/ElishNt36Spi.h"
#include "../../Drivers/KernelErrataPatcher/ElishPcie.h"
#pragma GCC diagnostic pop
#define ELISH_FS_TRACE_SIGNATURE  SIGNATURE_64 ('E','L','F','S','T','R','C','E')
#define ELISH_FS_TRACE_RECORDS    64
#define ELISH_FS_TRACE_NAME_CHARS 80
#define ELISH_FS_PERSIST_ADDRESS  0xB0400000UL
#define ELISH_FS_PERSIST_SIGNATURE SIGNATURE_64 ('E','L','F','S','P','E','R','S')
typedef struct {
  UINT64 Sequence;
  EFI_STATUS Status;
  CHAR16 Name[ELISH_FS_TRACE_NAME_CHARS];
} ELISH_FS_TRACE_RECORD;
typedef struct {
  UINT64 Signature;
  UINT32 Version;
  UINT32 Next;
  UINT32 Count;
  UINT32 Reserved;
  UINT64 Sequence;
  ELISH_FS_TRACE_RECORD Records[ELISH_FS_TRACE_RECORDS];
} ELISH_FS_TRACE;
typedef struct {
  UINT64 Signature;
  UINT32 Version;
  UINT32 Reserved;
  ELISH_FS_TRACE Previous;
  ELISH_FS_TRACE Current;
} ELISH_FS_PERSIST;
STATIC EFI_GUID mElishFsTraceGuid = {
  0x3d36e1b7, 0xc8c7, 0x4f72, { 0x9a, 0x9b, 0x74, 0x21, 0x65, 0x91, 0x08, 0xe4 }
};
STATIC ELISH_FS_TRACE *ElishGetFsTrace(VOID)
{
  UINTN Index;
  for (Index = 0; Index < gST->NumberOfTableEntries; Index++) {
    if (CompareGuid(&gST->ConfigurationTable[Index].VendorGuid,
                    &mElishFsTraceGuid)) {
      return (ELISH_FS_TRACE *)gST->ConfigurationTable[Index].VendorTable;
    }
  }
  return NULL;
}
STATIC ELISH_FS_TRACE *ElishGetBestFsTrace(VOID)
{
  ELISH_FS_PERSIST *Persist =
    (ELISH_FS_PERSIST *)(UINTN)ELISH_FS_PERSIST_ADDRESS;
  ELISH_FS_TRACE *Trace = ElishGetFsTrace();
  if (Persist->Signature == ELISH_FS_PERSIST_SIGNATURE &&
      Persist->Version == 1 &&
      Persist->Previous.Signature == ELISH_FS_TRACE_SIGNATURE &&
      Persist->Previous.Count != 0) {
    return &Persist->Previous;
  }
  return Trace;
}
STATIC VOID EFIAPI ElishWindowsWatchdog(EFI_EVENT Event, VOID *Context)
{
  ELISH_FS_PERSIST *Persist =
    (ELISH_FS_PERSIST *)(UINTN)ELISH_FS_PERSIST_ADDRESS;
  volatile UINT16 *PayloadMarker = (volatile UINT16 *)(UINTN)0x17FE00000ULL;
  UINTN Index;
  WriteBackInvalidateDataCacheRange(Persist, sizeof(*Persist));
  for (Index = 0; Index < 128; Index++) PayloadMarker[Index] = 0x5241;
  WriteBackInvalidateDataCacheRange((VOID *)(UINTN)PayloadMarker, 256);
  gRT->ResetSystem(EfiResetWarm, EFI_TIMEOUT, 0, NULL);
  CpuDeadLoop();
}
STATIC VOID ElishPrintFsTrace(VOID)
{
  ELISH_FS_TRACE *Trace = ElishGetFsTrace();
  ELISH_FS_TRACE_RECORD *Record;
  UINTN Count, Offset, Slot;
  if (Trace == NULL || Trace->Signature != ELISH_FS_TRACE_SIGNATURE) {
    Print(L"FS trace unavailable\n");
    return;
  }
  Count = MIN((UINTN)Trace->Count, (UINTN)16);
  Print(L"FS trace count=%u sequence=%lu (newest first)\n",
        Trace->Count, Trace->Sequence);
  for (Offset = 0; Offset < Count; Offset++) {
    Slot = (Trace->Next + ELISH_FS_TRACE_RECORDS - 1 - Offset) %
      ELISH_FS_TRACE_RECORDS;
    Record = &Trace->Records[Slot];
    Print(L" FS[%u] #%lu %r %s\n", Offset, Record->Sequence,
          Record->Status, Record->Name);
  }
}
// v147: unique partition GUID of sda35 "esp" in the 2026-10-25 LUN0 GPT
// (outputs/windows-port/STEP6-DUALBOOT-PLAN.md), which bcdboot filled.
STATIC EFI_GUID mElishEspPartGuid = {
  0x4e2e28f4, 0x0b18, 0x4fae, { 0x90, 0xf0, 0x9c, 0x02, 0x17, 0x58, 0x1b, 0x5c }
};
// Connect every controller (if Connect), list the GPT filesystems UEFI can see
// and return the one on the esp partition.  Used by "fastboot getvar boot-esp"
// and, without connecting, by "fastboot upload" (v163).
STATIC EFI_STATUS ElishFindEspFsEx(EFI_HANDLE *FsHandle, BOOLEAN Connect)
{
  EFI_HANDLE *Handles = NULL;
  EFI_DEVICE_PATH_PROTOCOL *Node;
  HARDDRIVE_DEVICE_PATH Hd;
  EFI_GUID PartGuid;
  UINTN Count = 0, Index, Gpt = 0;
  EFI_STATUS Status;

  *FsHandle = NULL;
  if (Connect) EfiBootManagerConnectAll();
  Status = gBS->LocateHandleBuffer(ByProtocol, &gEfiSimpleFileSystemProtocolGuid,
    NULL, &Count, &Handles);
  Print(L"ESP boot: connect-all done, filesystems=%r count=%u\n", Status, Count);
  if (EFI_ERROR(Status)) return Status;
  for (Index = 0; Index < Count; Index++) {
    for (Node = DevicePathFromHandle(Handles[Index]);
         Node != NULL && !IsDevicePathEnd(Node); Node = NextDevicePathNode(Node)) {
      if (DevicePathType(Node) != MEDIA_DEVICE_PATH ||
          DevicePathSubType(Node) != MEDIA_HARDDRIVE_DP ||
          DevicePathNodeLength(Node) < sizeof(Hd)) continue;
      CopyMem(&Hd, Node, sizeof(Hd));
      if (Hd.SignatureType != SIGNATURE_TYPE_GUID) continue;
      CopyMem(&PartGuid, Hd.Signature, sizeof(PartGuid));
      Gpt++;
      Print(L" FS[%u] GPT part %u start=%lu %g\n", Index, Hd.PartitionNumber,
        Hd.PartitionStart, &PartGuid);
      if (*FsHandle == NULL && CompareGuid(&PartGuid, &mElishEspPartGuid))
        *FsHandle = Handles[Index];
    }
  }
  FreePool(Handles);
  Print(L"ESP boot: GPT filesystems=%u, esp %s\n", Gpt,
    *FsHandle != NULL ? L"FOUND" : L"NOT FOUND");
  return *FsHandle != NULL ? EFI_SUCCESS : EFI_NOT_FOUND;
}
STATIC EFI_STATUS ElishFindEspFs(EFI_HANDLE *FsHandle)
{
  return ElishFindEspFsEx(FsHandle, TRUE);
}
// v163: WinPE diagnostics write their results to \elish\result.txt on the esp
// so the PC can read them back with "fastboot get_staged" (fastboot "upload")
// instead of the user photographing the screen.  Reads up to Max bytes.
#define ELISH_RESULT_MAX  (64U * 1024U)          // probe text / one USB chunk
#define ELISH_ESP_FILE_MAX (32U * 1024U * 1024U)  // v166: e.g. an ETW .etl
// gpuv3: "fastboot getvar pick:<name>" makes the next upload read
// \elish\<name> instead of result.txt (e.g. a crash dump the agent copied).
STATIC CHAR16 mElishUploadName[40] = L"\\elish\\result.txt";
STATIC EFI_STATUS ElishReadEspResult(UINT8 *Buffer, UINTN Max, UINTN *Size)
{
  EFI_HANDLE FsHandle = NULL;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs = NULL;
  EFI_FILE_PROTOCOL *Root = NULL, *File = NULL;
  EFI_STATUS Status;

  *Size = 0;
  // The UFS partitions are normally connected already; connect everything
  // only if the esp is not visible yet.
  Status = ElishFindEspFsEx(&FsHandle, FALSE);
  if (EFI_ERROR(Status)) Status = ElishFindEspFsEx(&FsHandle, TRUE);
  if (!EFI_ERROR(Status))
    Status = gBS->HandleProtocol(FsHandle, &gEfiSimpleFileSystemProtocolGuid,
      (VOID **)&Fs);
  if (!EFI_ERROR(Status)) Status = Fs->OpenVolume(Fs, &Root);
  if (!EFI_ERROR(Status))
    Status = Root->Open(Root, &File, mElishUploadName, EFI_FILE_MODE_READ, 0);
  if (!EFI_ERROR(Status)) {
    *Size = Max;
    Status = File->Read(File, Size, Buffer);
  }
  if (File != NULL) File->Close(File);
  if (Root != NULL) Root->Close(Root);
  Print(L"ESP %s read=%r bytes=%u\n", mElishUploadName, Status, *Size);
  StrCpyS(mElishUploadName, ARRAY_SIZE(mElishUploadName), L"\\elish\\result.txt");
  return Status;
}
// v170: "fastboot getvar arg:<text>" publishes <text> (up to 56 characters)
// as an ACPI table "ELAR", which WinPE reads with GetSystemFirmwareTable.  The
// one-click installer passes its choices (Android size, round) this way, so a
// brand-new tablet needs no esp for it.  A second arg replaces the first.
STATIC UINTN mElishArgTableKey = 0;
STATIC EFI_STATUS ElishPublishArg(CONST UINT8 *Text, UINTN Len)
{
  EFI_ACPI_TABLE_PROTOCOL *Acpi;
  struct {
    EFI_ACPI_DESCRIPTION_HEADER Header;
    UINT8 Text[64];
  } Table;
  EFI_STATUS Status;
  UINTN Index;
  UINT8 Sum = 0;

  Status = gBS->LocateProtocol(&gEfiAcpiTableProtocolGuid, NULL, (VOID **)&Acpi);
  if (EFI_ERROR(Status)) return Status;
  if (mElishArgTableKey != 0) {
    Acpi->UninstallAcpiTable(Acpi, mElishArgTableKey);
    mElishArgTableKey = 0;
  }
  ZeroMem(&Table, sizeof(Table));
  Table.Header.Signature = SIGNATURE_32('E', 'L', 'A', 'R');
  Table.Header.Length = sizeof(Table);
  Table.Header.Revision = 1;
  CopyMem(Table.Header.OemId, "ELISH ", 6);
  Table.Header.OemTableId = SIGNATURE_64('E', 'L', 'I', 'S', 'H', 'A', 'R', 'G');
  Table.Header.OemRevision = 170;
  CopyMem(Table.Text, Text, MIN(Len, sizeof(Table.Text) - 1));
  for (Index = 0; Index < sizeof(Table); Index++) Sum = (UINT8)(Sum + ((UINT8 *)&Table)[Index]);
  Table.Header.Checksum = (UINT8)(0 - Sum);
  return Acpi->InstallAcpiTable(Acpi, &Table, sizeof(Table), &mElishArgTableKey);
}
// gpuv2: put the SMEM SoC-info address into the DSDT name SOSI (and the chip
// id/version into SOID/SIDV) right before Windows or WinPE starts.  The
// Qualcomm PEP (qcpep8250) maps SOSI and bugchecks 0x1A/0x11609 on the
// 0xdeadbeef placeholder.  This build has no Qualcomm ChipInfo/SMEM DXE, so
// SMEM is parsed here as Linux drivers/soc/qcom/smem.c does, and the DSDT is
// found through the ACPI 2.0 configuration table (RSDP -> XSDT -> FADT).
#define ELISH_SMEM_BASE     0x80900000UL   // "SMEM" in the memory map
#define ELISH_SMEM_SIZE     0x00200000UL
#define ELISH_SMEM_SOCINFO  137
STATIC CHAR8 mElishSosiText[100] = "not run";
STATIC EFI_GUID mElishAcpi20Guid = {
  0x8868e871, 0xe4f1, 0x11d3, { 0xbc, 0x22, 0x00, 0x80, 0xc7, 0x3c, 0x88, 0x81 }
};
STATIC UINT32 ElishRd32(CONST UINT8 *P) { UINT32 V; CopyMem(&V, P, 4); return V; }
STATIC UINT16 ElishRd16(CONST UINT8 *P) { UINT16 V; CopyMem(&V, P, 2); return V; }
STATIC UINT64 ElishRd64(CONST UINT8 *P) { UINT64 V; CopyMem(&V, P, 8); return V; }

STATIC UINT8 *ElishSmemFind(UINT32 Item, UINT32 *Size, UINT32 *Version)
{
  UINT8 *Base = (UINT8 *)ELISH_SMEM_BASE;
  UINT32 Index;

  *Version = ElishRd32(Base + 64 + 7 * 4) >> 16;   // version[SMEM_MASTER_SBL]
  if (*Version == 12) {
    // Global partition: the partition table is the last 4 KB of SMEM.
    UINT8 *Toc = Base + ELISH_SMEM_SIZE - SIZE_4KB;
    if (CompareMem(Toc, "$TOC", 4) != 0) return NULL;
    for (Index = 0; Index < ElishRd32(Toc + 8) && Index < 64; Index++) {
      UINT8 *Ent = Toc + 32 + Index * 48;
      UINT32 Off = ElishRd32(Ent);
      UINT8 *Part, *Cur, *End;
      if (ElishRd16(Ent + 12) != 0xFFFE || ElishRd16(Ent + 14) != 0xFFFE ||
          Off == 0 || Off >= ELISH_SMEM_SIZE) {
        continue;
      }
      Part = Base + Off;
      if (CompareMem(Part, "$PRT", 4) != 0) return NULL;
      Cur = Part + 32;
      End = Part + ElishRd32(Part + 12);              // offset_free_uncached
      while (Cur + 16 <= End && ElishRd16(Cur) == 0xA5A5) {
        UINT32 ESize = ElishRd32(Cur + 4);
        UINT16 PadData = ElishRd16(Cur + 8), PadHdr = ElishRd16(Cur + 10);
        if (ElishRd16(Cur + 2) == Item) {
          *Size = ESize - PadData;
          return Cur + 16 + PadHdr;
        }
        Cur += 16 + PadHdr + ESize;
      }
      return NULL;
    }
    return NULL;
  }
  if (*Version == 11) {
    // Legacy global heap: TOC of {allocated, offset, size, aux} after the
    // 0xD0-byte header.
    UINT8 *Ent = Base + 0xD0 + Item * 16;
    if (ElishRd32(Ent) == 0) return NULL;
    *Size = ElishRd32(Ent + 8);
    return Base + ElishRd32(Ent + 4);
  }
  return NULL;
}

// Overwrite the value of "Name (<Name>, <QWord/DWord constant>)" in place.
STATIC BOOLEAN ElishAmlSetName(UINT8 *Aml, UINT32 Len, CONST CHAR8 *Name, UINT64 Value)
{
  UINT32 Index;
  for (Index = 36; Index + 14 < Len; Index++) {
    if (Aml[Index] != 0x08 || CompareMem(Aml + Index + 1, Name, 4) != 0) continue;
    if (Aml[Index + 5] == 0x0E) { CopyMem(Aml + Index + 6, &Value, 8); return TRUE; }
    if (Aml[Index + 5] == 0x0C) { UINT32 V = (UINT32)Value; CopyMem(Aml + Index + 6, &V, 4); return TRUE; }
    return FALSE;
  }
  return FALSE;
}

STATIC EFI_STATUS ElishPatchDsdtSosi(VOID)
{
  UINT8 *Rsdp = NULL, *Xsdt, *Fadt = NULL, *Dsdt, *Info;
  UINT32 Size = 0, Version = 0, Count, Index, Len, SocId, SocVer;
  UINT8 Sum = 0;
  BOOLEAN Ok;

  for (Index = 0; Index < gST->NumberOfTableEntries; Index++) {
    if (CompareGuid(&gST->ConfigurationTable[Index].VendorGuid, &mElishAcpi20Guid)) {
      Rsdp = gST->ConfigurationTable[Index].VendorTable;
    }
  }
  Info = ElishSmemFind(ELISH_SMEM_SOCINFO, &Size, &Version);
  if (Rsdp == NULL || Info == NULL || Size < 12) {
    AsciiSPrint(mElishSosiText, sizeof(mElishSosiText),
      "FAIL rsdp=%p smem v%u socinfo=%p size=%u", Rsdp, Version, Info, Size);
    return EFI_NOT_FOUND;
  }
  Xsdt = (UINT8 *)(UINTN)ElishRd64(Rsdp + 24);
  Count = (ElishRd32(Xsdt + 4) - 36) / 8;
  for (Index = 0; Index < Count; Index++) {
    UINT8 *T = (UINT8 *)(UINTN)ElishRd64(Xsdt + 36 + Index * 8);
    if (CompareMem(T, "FACP", 4) == 0) Fadt = T;
  }
  if (Fadt == NULL) {
    AsciiSPrint(mElishSosiText, sizeof(mElishSosiText), "FAIL no FADT");
    return EFI_NOT_FOUND;
  }
  Dsdt = (UINT8 *)(UINTN)(ElishRd32(Fadt + 4) >= 148 && ElishRd64(Fadt + 140) != 0 ?
    ElishRd64(Fadt + 140) : ElishRd32(Fadt + 40));
  Len = ElishRd32(Dsdt + 4);
  SocId = ElishRd32(Info + 4);                  // struct socinfo { format; id; version; ... }
  SocVer = ElishRd32(Info + 8);
  Ok = ElishAmlSetName(Dsdt, Len, "SOSI", (UINT64)(UINTN)Info);
  ElishAmlSetName(Dsdt, Len, "SOID", SocId);
  ElishAmlSetName(Dsdt, Len, "SIDV", SocVer);
  Dsdt[9] = 0;
  for (Index = 0; Index < Len; Index++) Sum = (UINT8)(Sum + Dsdt[Index]);
  Dsdt[9] = (UINT8)(0 - Sum);
  WriteBackDataCacheRange(Dsdt, Len);
  AsciiSPrint(mElishSosiText, sizeof(mElishSosiText),
    "%a sosi=%p id=%u ver=%x smem v%u", Ok ? "OK" : "FAIL-name", Info, SocId, SocVer, Version);
  return Ok ? EFI_SUCCESS : EFI_NOT_FOUND;
}
// v169: "fastboot stage run.cmd" + "fastboot getvar put-run" stores the
// downloaded file as \elish\run.cmd on the esp; the agent WinPE runs it.
STATIC EFI_STATUS ElishWriteEspFile(CONST CHAR16 *Name, UINT8 *Buffer, UINTN Size)
{
  EFI_HANDLE FsHandle = NULL;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs = NULL;
  EFI_FILE_PROTOCOL *Root = NULL, *File = NULL;
  EFI_STATUS Status;
  UINTN Written = Size;

  Status = ElishFindEspFsEx(&FsHandle, FALSE);
  if (EFI_ERROR(Status)) Status = ElishFindEspFsEx(&FsHandle, TRUE);
  if (!EFI_ERROR(Status))
    Status = gBS->HandleProtocol(FsHandle, &gEfiSimpleFileSystemProtocolGuid,
      (VOID **)&Fs);
  if (!EFI_ERROR(Status)) Status = Fs->OpenVolume(Fs, &Root);
  // Delete any old copy first so a shorter file leaves no tail behind.
  if (!EFI_ERROR(Status) &&
      !EFI_ERROR(Root->Open(Root, &File, (CHAR16 *)Name,
        EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0))) {
    File->Delete(File);
    File = NULL;
  }
  if (!EFI_ERROR(Status))
    Status = Root->Open(Root, &File, (CHAR16 *)Name,
      EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0);
  if (!EFI_ERROR(Status)) Status = File->Write(File, &Written, Buffer);
  if (!EFI_ERROR(Status) && Written != Size) Status = EFI_DEVICE_ERROR;
  if (File != NULL) File->Close(File);
  if (Root != NULL) Root->Close(Root);
  Print(L"ESP %s write=%r bytes=%u\n", Name, Status, Written);
  return Status;
}
STATIC EFI_STATUS ElishWriteEspRun(UINT8 *Buffer, UINTN Size)
{
  return ElishWriteEspFile(L"\\elish\\run.cmd", Buffer, Size);
}
// gpuv13: open \elish\pe.img; *Pages != NULL also loads it into new pages.
STATIC EFI_STATUS ElishEspPeImage(UINT8 **Pages, UINTN *Size)
{
  EFI_HANDLE FsHandle = NULL;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs = NULL;
  EFI_FILE_PROTOCOL *Root = NULL, *File = NULL;
  EFI_PHYSICAL_ADDRESS Address = 0;
  EFI_STATUS Status;
  UINT64 Length = 0;
  UINTN Read = 0;

  *Size = 0;
  Status = ElishFindEspFsEx(&FsHandle, FALSE);
  if (EFI_ERROR(Status)) Status = ElishFindEspFsEx(&FsHandle, TRUE);
  if (!EFI_ERROR(Status))
    Status = gBS->HandleProtocol(FsHandle, &gEfiSimpleFileSystemProtocolGuid,
      (VOID **)&Fs);
  if (!EFI_ERROR(Status)) Status = Fs->OpenVolume(Fs, &Root);
  if (!EFI_ERROR(Status))
    Status = Root->Open(Root, &File, L"\\elish\\pe.img", EFI_FILE_MODE_READ, 0);
  if (!EFI_ERROR(Status)) Status = File->SetPosition(File, MAX_UINT64);
  if (!EFI_ERROR(Status)) Status = File->GetPosition(File, &Length);
  if (!EFI_ERROR(Status)) Status = File->SetPosition(File, 0);
  if (!EFI_ERROR(Status) && Pages != NULL) {
    Status = gBS->AllocatePages(AllocateAnyPages, EfiBootServicesData,
      EFI_SIZE_TO_PAGES((UINTN)Length), &Address);
    if (!EFI_ERROR(Status)) {
      Read = (UINTN)Length;
      Status = File->Read(File, &Read, (VOID *)(UINTN)Address);
      if (!EFI_ERROR(Status) && Read != (UINTN)Length) Status = EFI_DEVICE_ERROR;
      if (!EFI_ERROR(Status)) *Pages = (UINT8 *)(UINTN)Address;
      else gBS->FreePages(Address, EFI_SIZE_TO_PAGES((UINTN)Length));
    }
  }
  if (!EFI_ERROR(Status)) *Size = (UINTN)Length;
  if (File != NULL) File->Close(File);
  if (Root != NULL) Root->Close(Root);
  Print(L"ESP pe.img=%r bytes=%u\n", Status, *Size);
  return Status;
}
STATIC EFI_USB_DEVICE_DESCRIPTOR mElishUsbDeviceDescriptor = {
  sizeof(EFI_USB_DEVICE_DESCRIPTOR), USB_DESC_TYPE_DEVICE, 0x0200,
  0, 0, 0, 64, 0x18d1, 0xd00d, 0x0100, 0, 0, 0, 1
};
STATIC EFI_USB_CONFIG_DESCRIPTOR mElishUsbConfigDescriptor = {
  sizeof(EFI_USB_CONFIG_DESCRIPTOR), USB_DESC_TYPE_CONFIG,
  sizeof(EFI_USB_CONFIG_DESCRIPTOR) + sizeof(EFI_USB_INTERFACE_DESCRIPTOR) +
    2 * sizeof(EFI_USB_ENDPOINT_DESCRIPTOR),
  1, 1, 0, 0x80, 0x32
};
STATIC EFI_USB_INTERFACE_DESCRIPTOR mElishUsbInterfaceDescriptor = {
  sizeof(EFI_USB_INTERFACE_DESCRIPTOR), USB_DESC_TYPE_INTERFACE,
  0, 0, 2, 0xff, 0x42, 0x03, 0
};
STATIC EFI_USB_ENDPOINT_DESCRIPTOR mElishUsbEndpointIn = {
  sizeof(EFI_USB_ENDPOINT_DESCRIPTOR), USB_DESC_TYPE_ENDPOINT,
  0x81, USB_ENDPOINT_BULK, 512, 0
};
STATIC EFI_USB_ENDPOINT_DESCRIPTOR mElishUsbEndpointOut = {
  sizeof(EFI_USB_ENDPOINT_DESCRIPTOR), USB_DESC_TYPE_ENDPOINT,
  0x01, USB_ENDPOINT_BULK, 512, 0
};
STATIC EFI_USB_ENDPOINT_DESCRIPTOR *mElishUsbEndpoints[] = {
  &mElishUsbEndpointIn, &mElishUsbEndpointOut
};
STATIC EFI_USB_INTERFACE_INFO mElishUsbInterfaceInfo = {
  &mElishUsbInterfaceDescriptor, mElishUsbEndpoints
};
STATIC EFI_USB_INTERFACE_INFO *mElishUsbInterfaces[] = { &mElishUsbInterfaceInfo };
STATIC EFI_USB_CONFIG_INFO mElishUsbConfigInfo = {
  &mElishUsbConfigDescriptor, mElishUsbInterfaces
};
STATIC EFI_USB_CONFIG_INFO *mElishUsbConfigs[] = { &mElishUsbConfigInfo };
STATIC EFI_USB_DEVICE_INFO mElishUsbDeviceInfo = {
  &mElishUsbDeviceDescriptor, mElishUsbConfigs
};

STATIC VOID ElishUsbFunctionEnumerate(EFI_USBFN_IO_PROTOCOL *Usbfn)
{
  STATIC CONST CHAR8 Response[] = "OKAYelish-usb-gpuv3";
  STATIC CONST CHAR8 Hex[] = "0123456789abcdef";
  EFI_USBFN_MESSAGE Message;
  EFI_USBFN_MESSAGE_PAYLOAD Payload;
  EFI_USBFN_PORT_TYPE PortType = EfiUsbUnknownPort;
  EFI_STATUS Status;
  EFI_HANDLE ChildImage = NULL;
  EFI_HANDLE RamDiskFsHandle = NULL;
  EFI_HANDLE *FsHandles = NULL;
  EFI_DEVICE_PATH_PROTOCOL *RamDiskDevicePath = NULL;
  EFI_DEVICE_PATH_PROTOCOL *FsDevicePath = NULL;
  EFI_DEVICE_PATH_PROTOCOL *PayloadFilePath = NULL;
  EFI_RAM_DISK_PROTOCOL *RamDisk = NULL;
  EFI_PHYSICAL_ADDRESS DownloadAddress = 0;
  UINTN PayloadSize, Iteration, EventCount = 0;
  UINTN MaxTransferSize = 0, RxTransferSize = 65536;
  UINTN FsHandleCount = 0, FsIndex, RamDiskPathPrefixSize;
  UINTN RxSize, TxSize, CtrlSize, Received, Index;
  UINTN DownloadExpected = 0, DownloadRemaining = 0, DownloadReceived = 0;
  UINTN DownloadPages = 0, DownloadNextReport = 0;
  UINT16 PacketSize = 0;
  UINT8 CtrlPhase = 0; // 0=idle, 1=IN data, 2=OUT status, 3=IN status
  UINT8 *RxBuffer = NULL, *TxBuffer = NULL, *CtrlBuffer = NULL;
  UINT8 *DownloadBuffer = NULL;
  UINT8 *UploadBuffer = NULL;  // v163: fastboot upload of \elish\result.txt
  UINTN UploadSize = 0;
  UINT8 UploadPhase = 0;       // 0=idle, 1=DATA header, 2=payload, 3=OKAY
  UINT8 *UploadSrc = NULL;     // v166: payload source, sent in 64 KB chunks
  UINT8 *EspFileBuffer = NULL; // v166: \elish\result.txt, up to 32 MB
  UINTN UploadSent = 0, UploadChunk = 0;
  UINTN ProbeLen = 0;          // v164: wifi-* text in UploadBuffer, sent first
  ELISH_PCIE_PROBE WifiProbe;
  UINT32 BarDump[256];
  BOOLEAN DeviceConfigured = FALSE;
  BOOLEAN DownloadPending = FALSE, DownloadValid, ExecutePending = FALSE;
  BOOLEAN RamDiskPending = FALSE, EspBootPending = FALSE, FromEsp;
  BOOLEAN PePutPending = FALSE, PeBootPending = FALSE;
  UINTN PeSize = 0;
  BOOLEAN StartReturned = FALSE, RebootPending = FALSE;
  EFI_STATUS LastStartStatus = EFI_NOT_READY;
  EFI_EVENT WindowsWatchdog = NULL;
#ifdef ELISH_STANDARD_BDS_TEST
  EFI_BOOT_MANAGER_LOAD_OPTION WinBootOption;
#endif
  BOOLEAN CtrlQueued = FALSE, ConfigurePending = FALSE;
  BOOLEAN RxQueued = FALSE, TxQueued = FALSE, ArmErrorPrinted = FALSE;

  if (Usbfn == NULL || Usbfn->Revision < EFI_USBFN_IO_PROTOCOL_REVISION ||
      Usbfn->DetectPort == NULL || Usbfn->GetEndpointMaxPacketSize == NULL ||
      Usbfn->StartController == NULL || Usbfn->StopController == NULL ||
      Usbfn->ConfigureEnableEndpoints == NULL || Usbfn->EventHandler == NULL ||
      Usbfn->Transfer == NULL || Usbfn->GetMaxTransferSize == NULL ||
      Usbfn->AllocateTransferBuffer == NULL) {
    Print(L"UsbFn enumeration rejected: invalid protocol\n");
    return;
  }
  Status = Usbfn->DetectPort(Usbfn, &PortType);
  Print(L"UsbFn DetectPort=%r type=%u\n", Status, (UINT32)PortType);
  Status = Usbfn->GetEndpointMaxPacketSize(Usbfn, UsbEndpointBulk,
    UsbBusSpeedHigh, &PacketSize);
  Print(L"UsbFn bulk high-speed packet=%r size=%u\n", Status, PacketSize);
  Status = Usbfn->GetMaxTransferSize(Usbfn, &MaxTransferSize);
  if (!EFI_ERROR(Status) && MaxTransferSize >= 65536) {
    RxTransferSize = MIN(MaxTransferSize, 1024U * 1024U);
  }
  Print(L"UsbFn max transfer=%r reported=%u using=%u\n", Status,
    MaxTransferSize, RxTransferSize);
  // The proprietary SM8250 implementation faults while querying its optional
  // firmware VID/PID state.  The descriptors below provide the IDs directly.
  Status = Usbfn->StartController(Usbfn);
  Print(L"UsbFn StartController=%r raw=%lx\n", Status, (UINT64)Status);
  if (EFI_ERROR(Status) && Status != EFI_ALREADY_STARTED) return;

  Status = Usbfn->ConfigureEnableEndpoints(Usbfn, &mElishUsbDeviceInfo);
  Print(L"UsbFn ConfigureEnableEndpoints=%r raw=%lx VID=18d1 PID=d00d\n",
    Status, (UINT64)Status);
  if (EFI_ERROR(Status)) return;

  Status = Usbfn->AllocateTransferBuffer(Usbfn, RxTransferSize,
    (VOID **)&RxBuffer);
  Print(L"UsbFn allocate RX=%r ptr=%p\n", Status, RxBuffer);
  if (EFI_ERROR(Status) || RxBuffer == NULL) return;
  Status = Usbfn->AllocateTransferBuffer(Usbfn, 4096, (VOID **)&TxBuffer);
  Print(L"UsbFn allocate TX=%r ptr=%p\n", Status, TxBuffer);
  if (EFI_ERROR(Status) || TxBuffer == NULL) return;
  Status = Usbfn->AllocateTransferBuffer(Usbfn, 4096, (VOID **)&CtrlBuffer);
  Print(L"UsbFn allocate CTRL=%r ptr=%p\n", Status, CtrlBuffer);
  if (EFI_ERROR(Status) || CtrlBuffer == NULL) return;
  Status = Usbfn->AllocateTransferBuffer(Usbfn, ELISH_RESULT_MAX,
    (VOID **)&UploadBuffer);
  Print(L"UsbFn allocate UPLOAD=%r ptr=%p\n", Status, UploadBuffer);
  if (EFI_ERROR(Status)) UploadBuffer = NULL;
  WifiProbe.Result = 0xff;     // nothing probed yet

  Print(L"UsbFn bulk test: waiting up to 30 minutes for fastboot\n");
  for (Iteration = 0; Iteration < 1800000; Iteration++) {
    if (DeviceConfigured && !RxQueued && !TxQueued) {
      RxSize = DownloadPending ? MIN(DownloadRemaining, RxTransferSize) : 64;
      ZeroMem(RxBuffer, RxSize);
      Status = Usbfn->Transfer(Usbfn, 1, EfiUsbEndpointDirectionDeviceRx,
        &RxSize, RxBuffer);
      if (!EFI_ERROR(Status)) {
        RxQueued = TRUE;
        if (!DownloadPending || DownloadReceived == 0 ||
            DownloadRemaining <= RxTransferSize) {
          Print(L"UsbFn bulk OUT armed size=%u\n", RxSize);
        }
      } else if (!ArmErrorPrinted) {
        Print(L"UsbFn arm OUT=%r raw=%lx\n", Status, (UINT64)Status);
        ArmErrorPrinted = TRUE;
      }
    }
    PayloadSize = sizeof(Payload);
    ZeroMem(&Payload, sizeof(Payload));
    Message = EfiUsbMsgNone;
    Status = Usbfn->EventHandler(Usbfn, &Message, &PayloadSize, &Payload);
    // EventCount limits diagnostics only; it must never stop protocol work.
    // Windows reaches SET_CONFIGURATION near event 40 on this controller.
    if (!EFI_ERROR(Status) && Message != EfiUsbMsgNone) {
      Print(L"UsbFn event=%u bytes=%u\n", (UINT32)Message, PayloadSize);
      if (Message == EfiUsbMsgSetupPacket) {
        Print(L" setup type=%02x req=%02x value=%04x index=%04x len=%u\n",
          Payload.udr.RequestType, Payload.udr.Request, Payload.udr.Value,
          Payload.udr.Index, Payload.udr.Length);
        if (!CtrlQueued &&
            Payload.udr.RequestType == USB_DEV_GET_DESCRIPTOR_REQ_TYPE &&
            Payload.udr.Request == USB_DEV_GET_DESCRIPTOR) {
          CtrlSize = 0;
          if ((Payload.udr.Value >> 8) == USB_DESC_TYPE_DEVICE) {
            CtrlSize = sizeof(mElishUsbDeviceDescriptor);
            CopyMem(CtrlBuffer, &mElishUsbDeviceDescriptor, CtrlSize);
          } else if ((Payload.udr.Value >> 8) == USB_DESC_TYPE_CONFIG) {
            CtrlSize = 0;
            CopyMem(CtrlBuffer + CtrlSize, &mElishUsbConfigDescriptor,
              sizeof(mElishUsbConfigDescriptor));
            CtrlSize += sizeof(mElishUsbConfigDescriptor);
            CopyMem(CtrlBuffer + CtrlSize, &mElishUsbInterfaceDescriptor,
              sizeof(mElishUsbInterfaceDescriptor));
            CtrlSize += sizeof(mElishUsbInterfaceDescriptor);
            CopyMem(CtrlBuffer + CtrlSize, &mElishUsbEndpointIn,
              sizeof(mElishUsbEndpointIn));
            CtrlSize += sizeof(mElishUsbEndpointIn);
            CopyMem(CtrlBuffer + CtrlSize, &mElishUsbEndpointOut,
              sizeof(mElishUsbEndpointOut));
            CtrlSize += sizeof(mElishUsbEndpointOut);
          }
          if (CtrlSize != 0) {
            if (CtrlSize > Payload.udr.Length) CtrlSize = Payload.udr.Length;
            Status = Usbfn->Transfer(Usbfn, 0,
              EfiUsbEndpointDirectionDeviceTx, &CtrlSize, CtrlBuffer);
            Print(L" ctrl descriptor type=%u tx=%r bytes=%u\n",
              Payload.udr.Value >> 8, Status, CtrlSize);
            CtrlQueued = !EFI_ERROR(Status);
            if (CtrlQueued) CtrlPhase = 1;
          }
        } else if (!CtrlQueued &&
                   Payload.udr.RequestType == USB_DEV_GET_STATUS_REQ_TYPE_D &&
                   Payload.udr.Request == USB_DEV_GET_STATUS) {
          ZeroMem(CtrlBuffer, 2); CtrlSize = 2;
          Status = Usbfn->Transfer(Usbfn, 0,
            EfiUsbEndpointDirectionDeviceTx, &CtrlSize, CtrlBuffer);
          CtrlQueued = !EFI_ERROR(Status);
          if (CtrlQueued) CtrlPhase = 1;
        } else if (!CtrlQueued &&
                   Payload.udr.RequestType == USB_DEV_GET_CONFIGURATION_REQ_TYPE &&
                   Payload.udr.Request == USB_DEV_GET_CONFIGURATION) {
          CtrlBuffer[0] = DeviceConfigured ? 1 : 0; CtrlSize = 1;
          Status = Usbfn->Transfer(Usbfn, 0,
            EfiUsbEndpointDirectionDeviceTx, &CtrlSize, CtrlBuffer);
          CtrlQueued = !EFI_ERROR(Status);
          if (CtrlQueued) CtrlPhase = 1;
        } else if (!CtrlQueued &&
                   Payload.udr.RequestType == USB_DEV_GET_INTERFACE_REQ_TYPE &&
                   Payload.udr.Request == USB_DEV_GET_INTERFACE) {
          CtrlBuffer[0] = 0; CtrlSize = 1;
          Status = Usbfn->Transfer(Usbfn, 0,
            EfiUsbEndpointDirectionDeviceTx, &CtrlSize, CtrlBuffer);
          CtrlQueued = !EFI_ERROR(Status);
          if (CtrlQueued) CtrlPhase = 1;
        } else if (!CtrlQueued &&
                   (Payload.udr.Request == USB_DEV_SET_ADDRESS ||
                    Payload.udr.Request == USB_DEV_SET_CONFIGURATION ||
                    Payload.udr.Request == USB_DEV_SET_INTERFACE)) {
          ConfigurePending =
            (Payload.udr.Request == USB_DEV_SET_CONFIGURATION &&
             Payload.udr.Value != 0);
          CtrlSize = 0;
          Status = Usbfn->Transfer(Usbfn, 0,
            EfiUsbEndpointDirectionDeviceTx, &CtrlSize, CtrlBuffer);
          Print(L" ctrl status req=%02x tx=%r\n", Payload.udr.Request, Status);
          CtrlQueued = !EFI_ERROR(Status);
          if (CtrlQueued) CtrlPhase = 3;
        }
      } else if (Message == EfiUsbMsgBusEventSpeed) {
        Print(L" speed=%u\n", (UINT32)Payload.ubs);
      } else if (Message == EfiUsbMsgBusEventReset ||
                 Message == EfiUsbMsgBusEventDetach) {
        DeviceConfigured = FALSE;
        CtrlQueued = FALSE;
        CtrlPhase = 0;
        ConfigurePending = FALSE;
        if (DownloadPending) {
          DownloadPending = FALSE;
          DownloadExpected = 0;
          DownloadRemaining = 0;
          DownloadReceived = 0;
          if (DownloadBuffer != NULL && DownloadPages != 0) {
            gBS->FreePages(DownloadAddress, DownloadPages);
            DownloadBuffer = NULL;
            DownloadAddress = 0;
            DownloadPages = 0;
          }
        }
        RxQueued = FALSE;
        TxQueued = FALSE;
      } else if ((Message == EfiUsbMsgEndpointStatusChangedRx ||
                  Message == EfiUsbMsgEndpointStatusChangedTx) &&
                 Payload.utr.EndpointIndex == 0 &&
                 Payload.utr.Buffer == CtrlBuffer) {
        Print(L" ctrl complete event=%u status=%u bytes=%u\n",
          (UINT32)Message, (UINT32)Payload.utr.TransferStatus,
          Payload.utr.BytesTransferred);
        if (CtrlPhase == 1) {
          CtrlSize = 0;
          Status = Usbfn->Transfer(Usbfn, 0,
            EfiUsbEndpointDirectionDeviceRx, &CtrlSize, CtrlBuffer);
          Print(L" ctrl OUT status queue=%r\n", Status);
          CtrlQueued = !EFI_ERROR(Status);
          CtrlPhase = CtrlQueued ? 2 : 0;
        } else {
          CtrlQueued = FALSE;
          CtrlPhase = 0;
          if (ConfigurePending) {
            DeviceConfigured = TRUE;
            ConfigurePending = FALSE;
            Print(L" device configured=1\n");
          }
        }
      } else if (Message == EfiUsbMsgEndpointStatusChangedRx &&
                 Payload.utr.EndpointIndex == 1 &&
                 Payload.utr.Buffer == RxBuffer) {
        Received = Payload.utr.BytesTransferred;
        RxQueued = FALSE;
        if (DownloadPending) {
          if (Received > 0 && Received <= DownloadRemaining) {
            CopyMem(DownloadBuffer + DownloadReceived, RxBuffer, Received);
            DownloadRemaining -= Received;
            DownloadReceived += Received;
          } else {
            DownloadRemaining = MAX_UINTN;
          }
          if (DownloadReceived >= DownloadNextReport ||
              DownloadRemaining == 0 || DownloadRemaining == MAX_UINTN) {
            Print(L" bulk DATA status=%u received=%u remaining=%u\n",
              (UINT32)Payload.utr.TransferStatus, DownloadReceived,
              DownloadRemaining);
            DownloadNextReport = DownloadReceived + 16U * 1024U * 1024U;
          }
          if (DownloadRemaining == 0) {
            DownloadPending = FALSE;
            CopyMem(TxBuffer, Response, sizeof(Response) - 1);
            TxSize = sizeof(Response) - 1;
          } else if (DownloadRemaining == MAX_UINTN) {
            DownloadPending = FALSE;
            CopyMem(TxBuffer, "FAILshort download", 18);
            TxSize = 18;
          } else {
            TxSize = 0;
          }
        } else {
          if (Received > 63) Received = 63;
          RxBuffer[Received] = 0;
          Print(L" bulk OUT status=%u bytes=%u command=%a\n",
            (UINT32)Payload.utr.TransferStatus,
            Payload.utr.BytesTransferred, RxBuffer);
          DownloadValid = (Received == 17 &&
            CompareMem(RxBuffer, "download:", 9) == 0);
          if (DownloadValid) DownloadExpected = 0;
          for (Index = 9; DownloadValid && Index < 17; Index++) {
            if (RxBuffer[Index] >= '0' && RxBuffer[Index] <= '9') {
              DownloadExpected = (DownloadExpected << 4) | (RxBuffer[Index] - '0');
            } else if (RxBuffer[Index] >= 'a' && RxBuffer[Index] <= 'f') {
              DownloadExpected = (DownloadExpected << 4) | (RxBuffer[Index] - 'a' + 10);
            } else if (RxBuffer[Index] >= 'A' && RxBuffer[Index] <= 'F') {
              DownloadExpected = (DownloadExpected << 4) | (RxBuffer[Index] - 'A' + 10);
            } else {
              DownloadValid = FALSE;
            }
          }
          if (DownloadValid && DownloadExpected > 0 &&
              DownloadExpected <= 0x80000000U) {  // v146: 2 GiB for WinPE ramdisks that carry install-image chunks
            if (DownloadBuffer != NULL && DownloadPages != 0) {
              gBS->FreePages(DownloadAddress, DownloadPages);
              DownloadBuffer = NULL;
              DownloadAddress = 0;
              DownloadPages = 0;
            }
            DownloadPages = EFI_SIZE_TO_PAGES(DownloadExpected);
            Status = gBS->AllocatePages(AllocateAnyPages, EfiBootServicesData,
              DownloadPages, &DownloadAddress);
            if (EFI_ERROR(Status)) {
              DownloadPages = 0;
              DownloadAddress = 0;
              DownloadValid = FALSE;
            } else {
              DownloadBuffer = (UINT8 *)(UINTN)DownloadAddress;
            }
          }
          if (DownloadValid && DownloadBuffer != NULL) {
            CopyMem(TxBuffer, "DATA00000000", 12);
            for (Index = 0; Index < 8; Index++) {
              TxBuffer[11 - Index] = Hex[(DownloadExpected >> (Index * 4)) & 0xf];
            }
            TxSize = 12;
            DownloadPending = TRUE;
            DownloadRemaining = DownloadExpected;
            DownloadReceived = 0;
            DownloadNextReport = 16U * 1024U * 1024U;
          } else if (Received == 24 &&
                     CompareMem(RxBuffer, "getvar:max-download-size", 24) == 0) {
            CopyMem(TxBuffer, "OKAY80000000", 12);
            TxSize = 12;
          } else if (Received >= 9 && CompareMem(RxBuffer, "download:", 9) == 0) {
            CopyMem(TxBuffer, "FAILdownload capped at 2048 MiB",
              sizeof("FAILdownload capped at 2048 MiB") - 1);
            TxSize = sizeof("FAILdownload capped at 2048 MiB") - 1;
          } else if (Received == 5 &&
                     CompareMem(RxBuffer, "stage", 5) == 0 &&
                     DownloadBuffer != NULL && DownloadRemaining == 0 &&
                     DownloadReceived == DownloadExpected) {
            CopyMem(TxBuffer, "OKAY", 4);
            TxSize = 4;
            RamDiskPending = TRUE;
          } else if (Received >= 14 &&
                     CompareMem(RxBuffer, "getvar:execute", 14) == 0 &&
                     DownloadBuffer != NULL && DownloadRemaining == 0 &&
                     DownloadReceived == DownloadExpected) {
            CopyMem(TxBuffer, "OKAY", 4);
            TxSize = 4;
            ExecutePending = TRUE;
          } else if (Received == sizeof("getvar:start-status") - 1 &&
                     CompareMem(RxBuffer, "getvar:start-status",
                       sizeof("getvar:start-status") - 1) == 0) {
            CopyMem(TxBuffer, "OKAY0000000000000000", 20);
            for (Index = 0; Index < 16; Index++) {
              TxBuffer[19 - Index] =
                Hex[((UINT64)LastStartStatus >> (Index * 4)) & 0xf];
            }
            TxSize = 20;
          } else if (Received == sizeof("getvar:start-returned") - 1 &&
                     CompareMem(RxBuffer, "getvar:start-returned",
                       sizeof("getvar:start-returned") - 1) == 0) {
            if (StartReturned) {
              CopyMem(TxBuffer, "OKAYyes", 7);
              TxSize = 7;
            } else {
              CopyMem(TxBuffer, "OKAYno", 6);
              TxSize = 6;
            }
          } else if (Received == sizeof("getvar:fs-count") - 1 &&
                     CompareMem(RxBuffer, "getvar:fs-count",
                       sizeof("getvar:fs-count") - 1) == 0) {
            ELISH_FS_TRACE *Trace = ElishGetBestFsTrace();
            UINT32 TraceCount = (Trace != NULL &&
              Trace->Signature == ELISH_FS_TRACE_SIGNATURE) ? Trace->Count : 0;
            CopyMem(TxBuffer, "OKAY00", 6);
            TxBuffer[4] = Hex[(TraceCount >> 4) & 0xf];
            TxBuffer[5] = Hex[TraceCount & 0xf];
            TxSize = 6;
          } else if (Received == sizeof("getvar:fs-00") - 1 &&
                     CompareMem(RxBuffer, "getvar:fs-", 10) == 0) {
            ELISH_FS_TRACE *Trace = ElishGetBestFsTrace();
            ELISH_FS_TRACE_RECORD *Record;
            UINTN TraceOffset = 0, TraceSlot, NameIndex;
            BOOLEAN TraceIndexValid = TRUE;
            for (Index = 10; Index < 12; Index++) {
              TraceOffset <<= 4;
              if (RxBuffer[Index] >= '0' && RxBuffer[Index] <= '9')
                TraceOffset |= RxBuffer[Index] - '0';
              else if (RxBuffer[Index] >= 'a' && RxBuffer[Index] <= 'f')
                TraceOffset |= RxBuffer[Index] - 'a' + 10;
              else if (RxBuffer[Index] >= 'A' && RxBuffer[Index] <= 'F')
                TraceOffset |= RxBuffer[Index] - 'A' + 10;
              else TraceIndexValid = FALSE;
            }
            if (!TraceIndexValid || Trace == NULL ||
                Trace->Signature != ELISH_FS_TRACE_SIGNATURE ||
                TraceOffset >= Trace->Count) {
              CopyMem(TxBuffer, "FAILno trace record", 19);
              TxSize = 19;
            } else {
              TraceSlot = (Trace->Next + ELISH_FS_TRACE_RECORDS - 1 -
                TraceOffset) % ELISH_FS_TRACE_RECORDS;
              Record = &Trace->Records[TraceSlot];
              CopyMem(TxBuffer, "OKAY0000000000000000,", 21);
              for (Index = 0; Index < 16; Index++)
                TxBuffer[19 - Index] = Hex[((UINT64)Record->Status >>
                  (Index * 4)) & 0xf];
              TxSize = 21;
              for (NameIndex = 0; NameIndex < ELISH_FS_TRACE_NAME_CHARS &&
                   Record->Name[NameIndex] != L'\0' && TxSize < 63;
                   NameIndex++) {
                TxBuffer[TxSize++] = (Record->Name[NameIndex] >= 0x20 &&
                  Record->Name[NameIndex] <= 0x7e) ?
                  (UINT8)Record->Name[NameIndex] : '?';
              }
            }
          } else if (Received >= 14 &&
                     CompareMem(RxBuffer, "getvar:ramdisk", 14) == 0 &&
                     DownloadBuffer != NULL && DownloadRemaining == 0 &&
                     DownloadReceived == DownloadExpected) {
            CopyMem(TxBuffer, "OKAY", 4);
            TxSize = 4;
            RamDiskPending = TRUE;
          } else if (Received == sizeof("getvar:boot-esp") - 1 &&
                     CompareMem(RxBuffer, "getvar:boot-esp",
                       sizeof("getvar:boot-esp") - 1) == 0) {
            CopyMem(TxBuffer, "OKAY", 4);
            TxSize = 4;
            EspBootPending = TRUE;
          } else if (Received == sizeof("getvar:put-pe") - 1 &&
                     CompareMem(RxBuffer, "getvar:put-pe",
                       sizeof("getvar:put-pe") - 1) == 0 &&
                     DownloadBuffer != NULL && DownloadRemaining == 0 &&
                     DownloadReceived == DownloadExpected) {
            // Answer first: the write takes longer than a host timeout.
            CopyMem(TxBuffer, "OKAY", 4);
            TxSize = 4;
            PePutPending = TRUE;
          } else if (Received == sizeof("getvar:boot-pe") - 1 &&
                     CompareMem(RxBuffer, "getvar:boot-pe",
                       sizeof("getvar:boot-pe") - 1) == 0) {
            CopyMem(TxBuffer, "OKAY", 4);
            TxSize = 4;
            PeBootPending = TRUE;
          } else if (Received == sizeof("getvar:pe-size") - 1 &&
                     CompareMem(RxBuffer, "getvar:pe-size",
                       sizeof("getvar:pe-size") - 1) == 0) {
            ElishEspPeImage(NULL, &PeSize);
            TxSize = AsciiSPrint((CHAR8 *)TxBuffer, 60, "OKAY%lu", (UINT64)PeSize);
          } else if (Received == sizeof("getvar:put-run") - 1 &&
                     CompareMem(RxBuffer, "getvar:put-run",
                       sizeof("getvar:put-run") - 1) == 0) {
            if (DownloadBuffer != NULL && DownloadRemaining == 0 &&
                DownloadReceived == DownloadExpected &&
                DownloadExpected <= 1024U * 1024U &&
                !EFI_ERROR(ElishWriteEspRun(DownloadBuffer, DownloadExpected))) {
              CopyMem(TxBuffer, "OKAY", 4);
              TxSize = 4;
            } else {
              CopyMem(TxBuffer, "FAILput-run", 11);
              TxSize = 11;
            }
          } else if (Received > 11 && Received < 11 + 24 &&
                     CompareMem(RxBuffer, "getvar:pick:", 12) == 0) {
            // gpuv3: next upload reads \elish\<name> (letters, digits, '.', '-').
            UINTN N;
            BOOLEAN NameOk = TRUE;
            StrCpyS(mElishUploadName, ARRAY_SIZE(mElishUploadName), L"\\elish\\");
            for (N = 12; N < Received; N++) {
              CHAR8 Ch = (CHAR8)RxBuffer[N];
              CHAR16 Wide[2] = { (CHAR16)Ch, 0 };
              if (!((Ch >= 'a' && Ch <= 'z') || (Ch >= 'A' && Ch <= 'Z') ||
                    (Ch >= '0' && Ch <= '9') || Ch == '.' || Ch == '-')) NameOk = FALSE;
              StrCatS(mElishUploadName, ARRAY_SIZE(mElishUploadName), Wide);
            }
            if (NameOk && Received > 12) {
              CopyMem(TxBuffer, "OKAY", 4);
              TxSize = 4;
            } else {
              StrCpyS(mElishUploadName, ARRAY_SIZE(mElishUploadName), L"\\elish\\result.txt");
              CopyMem(TxBuffer, "FAILpick", 8);
              TxSize = 8;
            }
          } else if (Received == sizeof("getvar:sosi") - 1 &&
                     CompareMem(RxBuffer, "getvar:sosi", sizeof("getvar:sosi") - 1) == 0) {
            // gpuv2: patch SOSI now and report what was found.
            ElishPatchDsdtSosi();
            AsciiSPrint((CHAR8 *)TxBuffer, 64, "OKAY%a", mElishSosiText);
            TxSize = AsciiStrLen((CHAR8 *)TxBuffer);
          } else if (Received > 11 &&
                     CompareMem(RxBuffer, "getvar:arg:", 11) == 0) {
            if (!EFI_ERROR(ElishPublishArg(RxBuffer + 11, Received - 11))) {
              CopyMem(TxBuffer, "OKAY", 4);
              TxSize = 4;
            } else {
              CopyMem(TxBuffer, "FAILarg", 7);
              TxSize = 7;
            }
          } else if (Received == sizeof("reboot") - 1 &&
                     CompareMem(RxBuffer, "reboot", sizeof("reboot") - 1) == 0) {
            // v169: "fastboot reboot" -> cold reset, i.e. back to Android.
            CopyMem(TxBuffer, "OKAY", 4);
            TxSize = 4;
            RebootPending = TRUE;
          } else if (Received == sizeof("upload") - 1 &&
                     CompareMem(RxBuffer, "upload", sizeof("upload") - 1) == 0) {
            // v163: "fastboot get_staged <file>" = DATA header, payload, OKAY.
            // v164: wifi-* probe text, when there is some, goes first.
            if (UploadBuffer != NULL && ProbeLen != 0) {
              UploadSize = ProbeLen;
              UploadSrc = UploadBuffer;
            } else {
              if (EspFileBuffer == NULL) {
                EFI_PHYSICAL_ADDRESS EspFileAddress;
                if (!EFI_ERROR(gBS->AllocatePages(AllocateAnyPages,
                      EfiBootServicesData, EFI_SIZE_TO_PAGES(ELISH_ESP_FILE_MAX),
                      &EspFileAddress)))
                  EspFileBuffer = (UINT8 *)(UINTN)EspFileAddress;
              }
              UploadSrc = EspFileBuffer;
              if (UploadBuffer == NULL || EspFileBuffer == NULL ||
                  EFI_ERROR(ElishReadEspResult(EspFileBuffer, ELISH_ESP_FILE_MAX,
                    &UploadSize))) {
                UploadSize = 0;
              }
            }
            UploadSent = 0;
            if (UploadSize != 0) {
              CopyMem(TxBuffer, "DATA00000000", 12);
              for (Index = 0; Index < 8; Index++) {
                TxBuffer[11 - Index] = Hex[(UploadSize >> (Index * 4)) & 0xf];
              }
              TxSize = 12;
              UploadPhase = 1;
            } else {
              CopyMem(TxBuffer, "FAILno \\elish\\result.txt on esp",
                sizeof("FAILno \\elish\\result.txt on esp") - 1);
              TxSize = sizeof("FAILno \\elish\\result.txt on esp") - 1;
            }
          } else if (Received > 13 && UploadBuffer != NULL &&
                     CompareMem(RxBuffer, "getvar:wifi-", 12) == 0) {
            // v164: Wi-Fi BAR0 probe, results appended to UploadBuffer.
            //   wifi-init   power + train PCIe0 (as at ExitBootServices), map
            //               BAR0 at Windows' address, enable decode
            //   wifi-bar    read BAR0 0x000-0x3FC, 0x3008, 0x310C
            //   wifi-atu    add the explicit iATU MEM region (1:1 window)
            //   wifi-clear  drop the text so "upload" reads the esp again
            if (RxBuffer[12] == 'i') {
              ElishPcieProbe(ELISH_GCC_BASE, ELISH_TLMM_NORTH_BASE, &WifiProbe);
              if (WifiProbe.Result == 0) ElishPcieBarMap();
              ProbeLen += AsciiSPrint((CHAR8 *)UploadBuffer + ProbeLen,
                ELISH_RESULT_MAX - ProbeLen,
                "== wifi-init res=%u gdsc=%x clkoff=%x phy=%x elbi=%x ltssm=%x link=%ums\n"
                "   rc=%x lnk=%x ep=%x cls=%x sub=%x bar0(before)=%x rccls=%x sys=%x\n"
                "   smmu cr0=%x smr=%x byp=%x idx=%u cb=%u smr=%x s2cr=%x\n"
                "   after map: rcmem=%x rccmd=%x epcmd=%x epbar0=%x epbar1=%x\n",
                WifiProbe.Result, WifiProbe.Gdsc, WifiProbe.ClkOff,
                WifiProbe.PhyStatus, WifiProbe.Elbi, WifiProbe.Ltssm,
                WifiProbe.LinkWaitMs, WifiProbe.RcId, WifiProbe.LinkStatus,
                WifiProbe.EpId, WifiProbe.EpClassRev, WifiProbe.EpSubsys,
                WifiProbe.EpBar0, WifiProbe.RcClass, WifiProbe.SysCtrl,
                WifiProbe.SmmuCr0, WifiProbe.SmmuMatch, WifiProbe.BypMode,
                WifiProbe.BypIdx, WifiProbe.BypCb, WifiProbe.BypSmr,
                WifiProbe.BypS2cr,
                ELISH_RD32(ELISH_PCIE0_DBI + 0x20), ELISH_RD32(ELISH_PCIE0_DBI + 0x04),
                WifiProbe.Result == 0 ? ELISH_RD32(ELISH_PCIE0_CONF + 0x04) : 0,
                WifiProbe.Result == 0 ? ELISH_RD32(ELISH_PCIE0_CONF + 0x10) : 0,
                WifiProbe.Result == 0 ? ELISH_RD32(ELISH_PCIE0_CONF + 0x14) : 0);
              AsciiSPrint((CHAR8 *)TxBuffer, 64, "OKAYres=%u ep=%x",
                WifiProbe.Result, WifiProbe.EpId);
            } else if (RxBuffer[12] == 'b' && WifiProbe.Result == 0 &&
                       WifiProbe.EpId == 0x110117cbu) {
              ElishPcieBarRead(0, BarDump, 256);
              ProbeLen += AsciiSPrint((CHAR8 *)UploadBuffer + ProbeLen,
                ELISH_RESULT_MAX - ProbeLen,
                "== wifi-bar at %x: 3008=%x 310c=%x\n", ELISH_PCIE0_BAR0,
                ELISH_RD32((UINT64)ELISH_PCIE0_BAR0 + 0x3008),
                ELISH_RD32((UINT64)ELISH_PCIE0_BAR0 + 0x310c));
              for (Index = 0; Index < 256 &&
                   ProbeLen + 96 < ELISH_RESULT_MAX; Index += 8) {
                ProbeLen += AsciiSPrint((CHAR8 *)UploadBuffer + ProbeLen,
                  ELISH_RESULT_MAX - ProbeLen,
                  "%03x: %08x %08x %08x %08x %08x %08x %08x %08x\n", (UINT32)(Index * 4),
                  BarDump[Index], BarDump[Index + 1], BarDump[Index + 2],
                  BarDump[Index + 3], BarDump[Index + 4], BarDump[Index + 5],
                  BarDump[Index + 6], BarDump[Index + 7]);
              }
              AsciiSPrint((CHAR8 *)TxBuffer, 64, "OKAY0=%x 8=%x 224=%x",
                BarDump[0], BarDump[2], BarDump[0x224 / 4]);
            } else if (RxBuffer[12] == 'a' && WifiProbe.Result == 0) {
              ElishPcieAtuMem();
              ProbeLen += AsciiSPrint((CHAR8 *)UploadBuffer + ProbeLen,
                ELISH_RESULT_MAX - ProbeLen,
                "== wifi-atu region1 ctrl1=%x ctrl2=%x base=%x limit=%x\n",
                ELISH_RD32(ELISH_PCIE0_IATU + 0x200), ELISH_RD32(ELISH_PCIE0_IATU + 0x204),
                ELISH_RD32(ELISH_PCIE0_IATU + 0x208), ELISH_RD32(ELISH_PCIE0_IATU + 0x210));
              AsciiSPrint((CHAR8 *)TxBuffer, 64, "OKAYatu");
            } else if (RxBuffer[12] == 'c') {
              ProbeLen = 0;
              AsciiSPrint((CHAR8 *)TxBuffer, 64, "OKAYcleared");
            } else if ((RxBuffer[12] == 'r' || RxBuffer[12] == 'w') &&
                       RxBuffer[13] == ':' && WifiProbe.Result == 0) {
              // v165: BAR0 peek/poke, offsets/values in hex, offset < 1 MB:
              //   getvar:wifi-r:<off>        -> OKAY<value>
              //   getvar:wifi-w:<off>:<val>  -> OKAY<value read back>
              // Each access is also logged to the upload text.
              UINT32 Off = 0, Val = 0;
              UINTN Pos = 14;
              BOOLEAN Ok = TRUE, Write = (RxBuffer[12] == 'w');
              for (; Pos < Received && RxBuffer[Pos] != ':'; Pos++) {
                UINT8 C = RxBuffer[Pos];
                Off = (Off << 4) | (C >= '0' && C <= '9' ? C - '0' :
                  C >= 'a' && C <= 'f' ? C - 'a' + 10 :
                  C >= 'A' && C <= 'F' ? C - 'A' + 10 : (Ok = FALSE, 0));
              }
              if (Write) {
                if (Pos >= Received) Ok = FALSE;
                for (Pos++; Pos < Received; Pos++) {
                  UINT8 C = RxBuffer[Pos];
                  Val = (Val << 4) | (C >= '0' && C <= '9' ? C - '0' :
                    C >= 'a' && C <= 'f' ? C - 'a' + 10 :
                    C >= 'A' && C <= 'F' ? C - 'A' + 10 : (Ok = FALSE, 0));
                }
              }
              if (!Ok || Off >= 0x100000 || (Off & 3) != 0) {
                AsciiSPrint((CHAR8 *)TxBuffer, 64, "FAILbad offset/value");
              } else {
                if (Write) ELISH_WR32((UINT64)ELISH_PCIE0_BAR0 + Off, Val);
                Val = ELISH_RD32((UINT64)ELISH_PCIE0_BAR0 + Off);
                ProbeLen += AsciiSPrint((CHAR8 *)UploadBuffer + ProbeLen,
                  ELISH_RESULT_MAX - ProbeLen, "== wifi-%c %05x = %08x\n",
                  Write ? 'w' : 'r', Off, Val);
                AsciiSPrint((CHAR8 *)TxBuffer, 64, "OKAY%08x", Val);
              }
            } else if (RxBuffer[12] == 'd' && WifiProbe.Result == 0) {
              // v165: getvar:wifi-delay -> 10 ms pause between pokes.
              gBS->Stall(10000);
              AsciiSPrint((CHAR8 *)TxBuffer, 64, "OKAYdelay");
            } else {
              AsciiSPrint((CHAR8 *)TxBuffer, 64, "FAILrun getvar:wifi-init first");
            }
            TxSize = AsciiStrLen((CHAR8 *)TxBuffer);
          } else {
            CopyMem(TxBuffer, Response, sizeof(Response) - 1);
            TxSize = sizeof(Response) - 1;
          }
        }
        if (TxSize != 0) {
          Status = Usbfn->Transfer(Usbfn, 1, EfiUsbEndpointDirectionDeviceTx,
            &TxSize, TxBuffer);
          Print(L" bulk IN queue=%r bytes=%u\n", Status, TxSize);
          if (!EFI_ERROR(Status)) TxQueued = TRUE;
        }
      } else if (Message == EfiUsbMsgEndpointStatusChangedTx &&
                 Payload.utr.EndpointIndex == 1 &&
                 UploadBuffer != NULL && Payload.utr.Buffer == UploadBuffer) {
        // v163: upload payload chunk done; v166: send the next 64 KB chunk,
        // or finish with OKAY.
        TxQueued = FALSE;
        UploadSent += UploadChunk;
        if (UploadSent < UploadSize) {
          UploadChunk = MIN(UploadSize - UploadSent, ELISH_RESULT_MAX);
          if (UploadSrc != UploadBuffer)
            CopyMem(UploadBuffer, UploadSrc + UploadSent, UploadChunk);
          TxSize = UploadChunk;
          Status = Usbfn->Transfer(Usbfn, 1, EfiUsbEndpointDirectionDeviceTx,
            &TxSize, UploadBuffer);
          if (!EFI_ERROR(Status)) TxQueued = TRUE; else UploadPhase = 0;
        } else {
          Print(L" upload payload complete bytes=%u\n", UploadSent);
          CopyMem(TxBuffer, "OKAY", 4);
          TxSize = 4;
          UploadPhase = 3;
          Status = Usbfn->Transfer(Usbfn, 1, EfiUsbEndpointDirectionDeviceTx,
            &TxSize, TxBuffer);
          if (!EFI_ERROR(Status)) TxQueued = TRUE; else UploadPhase = 0;
        }
      } else if (Message == EfiUsbMsgEndpointStatusChangedTx &&
                 Payload.utr.EndpointIndex == 1 &&
                 Payload.utr.Buffer == TxBuffer) {
        Print(L" bulk IN complete status=%u bytes=%u\n",
          (UINT32)Payload.utr.TransferStatus, Payload.utr.BytesTransferred);
        TxQueued = FALSE;
        if (UploadPhase == 1) {
          // DATA header went out: send the first payload chunk.
          UploadChunk = MIN(UploadSize, ELISH_RESULT_MAX);
          if (UploadSrc != UploadBuffer)
            CopyMem(UploadBuffer, UploadSrc, UploadChunk);
          TxSize = UploadChunk;
          Status = Usbfn->Transfer(Usbfn, 1, EfiUsbEndpointDirectionDeviceTx,
            &TxSize, UploadBuffer);
          Print(L" upload payload queue=%r bytes=%u\n", Status, TxSize);
          if (!EFI_ERROR(Status)) {
            TxQueued = TRUE;
            UploadPhase = 2;
          } else {
            UploadPhase = 0;
          }
        } else if (UploadPhase == 3) {
          UploadPhase = 0;
        }
        if (RebootPending) {
          gBS->Stall(100000);
          gRT->ResetSystem(EfiResetCold, EFI_SUCCESS, 0, NULL);
          CpuDeadLoop();
        }
        if (PePutPending) {
          PePutPending = FALSE;
          ElishWriteEspFile(L"\\elish\\pe.img", DownloadBuffer, DownloadExpected);
        }
        if (PeBootPending) {
          UINT8 *PeImage = NULL;
          PeBootPending = FALSE;
          if (!EFI_ERROR(ElishEspPeImage(&PeImage, &PeSize))) {
            DownloadBuffer = PeImage;
            DownloadExpected = PeSize;
            DownloadReceived = PeSize;
            DownloadRemaining = 0;
            RamDiskPending = TRUE;
          }
        }
        if (RamDiskPending || EspBootPending) {
          FromEsp = EspBootPending;
          ElishPatchDsdtSosi();
          Print(L"gpuv2 SOSI: %a\n", mElishSosiText);
          RamDiskPending = FALSE;
          EspBootPending = FALSE;
          Status = Usbfn->StopController(Usbfn);
          Print(L"UsbFn StopController before %s=%r\n",
            FromEsp ? L"ESP boot" : L"RAM disk", Status);
          if (FromEsp) {
            Status = ElishFindEspFs(&RamDiskFsHandle);
          } else {
          Status = gBS->LocateProtocol(&gEfiRamDiskProtocolGuid, NULL,
            (VOID **)&RamDisk);
          Print(L"RAM disk protocol=%r ptr=%p\n", Status, RamDisk);
          if (!EFI_ERROR(Status) && RamDisk != NULL) {
            Status = RamDisk->Register((UINT64)(UINTN)DownloadBuffer,
              DownloadExpected, &gEfiVirtualDiskGuid, NULL,
              &RamDiskDevicePath);
            Print(L"RAM disk register=%r path=%p bytes=%u\n", Status,
              RamDiskDevicePath, DownloadExpected);
          }
          if (!EFI_ERROR(Status) && RamDiskDevicePath != NULL) {
            Status = EfiBootManagerConnectDevicePath(RamDiskDevicePath, NULL);
            Print(L"RAM disk connect=%r\n", Status);
          }
          // A raw FAT RAM disk exposes SimpleFileSystem on the RAM disk handle,
          // while a GPT image exposes it on a child partition handle.  Locate
          // the filesystem whose device path begins with the registered RAM
          // disk path so both layouts work and unrelated UFS volumes are never
          // selected.
          RamDiskFsHandle = NULL;
          if (RamDiskDevicePath != NULL) {
            RamDiskPathPrefixSize = GetDevicePathSize(RamDiskDevicePath) -
              END_DEVICE_PATH_LENGTH;
            Status = gBS->LocateHandleBuffer(ByProtocol,
              &gEfiSimpleFileSystemProtocolGuid, NULL, &FsHandleCount,
              &FsHandles);
            if (!EFI_ERROR(Status)) {
              for (FsIndex = 0; FsIndex < FsHandleCount; FsIndex++) {
                FsDevicePath = DevicePathFromHandle(FsHandles[FsIndex]);
                if (FsDevicePath != NULL &&
                    GetDevicePathSize(FsDevicePath) >=
                      RamDiskPathPrefixSize + END_DEVICE_PATH_LENGTH &&
                    CompareMem(FsDevicePath, RamDiskDevicePath,
                      RamDiskPathPrefixSize) == 0) {
                  RamDiskFsHandle = FsHandles[FsIndex];
                  break;
                }
              }
              FreePool(FsHandles);
              FsHandles = NULL;
            }
            Status = (RamDiskFsHandle == NULL) ? EFI_NOT_FOUND : EFI_SUCCESS;
          } else {
            Status = EFI_NOT_FOUND;
          }
          Print(L"RAM disk filesystem child=%r handle=%p count=%u\n",
            Status, RamDiskFsHandle, FsHandleCount);
          }
          Print(L"ELISH RAM DISK FILESYSTEM %s\n",
            !EFI_ERROR(Status) ? L"PASS" : L"FAIL");
          if (!EFI_ERROR(Status)) {
            ELISH_FS_TRACE *Trace = ElishGetFsTrace();
            ELISH_FS_PERSIST *Persist =
              (ELISH_FS_PERSIST *)(UINTN)ELISH_FS_PERSIST_ADDRESS;
            if (Trace != NULL && Trace->Signature == ELISH_FS_TRACE_SIGNATURE) {
              Trace->Next = 0;
              Trace->Count = 0;
              Trace->Sequence = 0;
              ZeroMem(Trace->Records, sizeof(Trace->Records));
            }
            if (Persist->Signature == ELISH_FS_PERSIST_SIGNATURE) {
              ZeroMem(&Persist->Previous, sizeof(Persist->Previous));
              WriteBackInvalidateDataCacheRange(Persist, sizeof(*Persist));
            }
            PayloadFilePath = FileDevicePath(RamDiskFsHandle,
              L"\\EFI\\BOOT\\BOOTAA64.EFI");
#ifdef ELISH_STANDARD_BDS_TEST
            Status = (PayloadFilePath == NULL) ? EFI_OUT_OF_RESOURCES :
              EfiBootManagerInitializeLoadOption(&WinBootOption,
                LoadOptionNumberUnassigned, LoadOptionTypeBoot,
                LOAD_OPTION_ACTIVE, L"Windows Boot Manager",
                PayloadFilePath, NULL, 0);
            Print(L"RAM disk BDS load option=%r path=%p\n", Status,
              PayloadFilePath);
            if (!EFI_ERROR(Status)) {
              Status = gBS->CreateEvent(EVT_TIMER | EVT_NOTIFY_SIGNAL,
                TPL_CALLBACK, ElishWindowsWatchdog, NULL, &WindowsWatchdog);
              if (!EFI_ERROR(Status)) {
                Status = gBS->SetTimer(WindowsWatchdog, TimerRelative,
                  120ULL * 1000ULL * 1000ULL * 10ULL);
                Print(L"Windows watchdog 120s=%r\n", Status);
              }
              EfiBootManagerBoot(&WinBootOption);
              Status = WinBootOption.Status;
              if (WindowsWatchdog != NULL) {
                gBS->SetTimer(WindowsWatchdog, TimerCancel, 0);
                gBS->CloseEvent(WindowsWatchdog);
                WindowsWatchdog = NULL;
              }
              Print(L"RAM disk BDS boot returned=%r\n", Status);
              EfiBootManagerFreeLoadOption(&WinBootOption);
              ElishPrintFsTrace();
            }
#else
            Status = (PayloadFilePath == NULL) ? EFI_OUT_OF_RESOURCES :
              gBS->LoadImage(FALSE, gImageHandle, PayloadFilePath, NULL, 0,
                &ChildImage);
            Print(L"RAM disk file LoadImage=%r handle=%p\n", Status,
              ChildImage);
            if (!EFI_ERROR(Status)) {
              Status = gBS->CreateEvent(EVT_TIMER | EVT_NOTIFY_SIGNAL,
                TPL_CALLBACK, ElishWindowsWatchdog, NULL, &WindowsWatchdog);
              if (!EFI_ERROR(Status)) {
                Status = gBS->SetTimer(WindowsWatchdog, TimerRelative,
                  120ULL * 1000ULL * 1000ULL * 10ULL);
                Print(L"Windows watchdog 120s=%r\n", Status);
              }
              Status = gBS->StartImage(ChildImage, NULL, NULL);
              if (WindowsWatchdog != NULL) {
                gBS->SetTimer(WindowsWatchdog, TimerCancel, 0);
                gBS->CloseEvent(WindowsWatchdog);
                WindowsWatchdog = NULL;
              }
              Print(L"RAM disk file StartImage returned=%r\n", Status);
              ElishPrintFsTrace();
            }
#endif
            if (PayloadFilePath != NULL) FreePool(PayloadFilePath);
          }
          LastStartStatus = Status;
          StartReturned = TRUE;
          // If Windows returns, expose the exact EFI status over fastboot so
          // the host can diagnose it without relying on a photograph.
          Status = Usbfn->StartController(Usbfn);
          Print(L"UsbFn restart after StartImage=%r\n", Status);
          if (!EFI_ERROR(Status) && Status != EFI_ALREADY_STARTED) {
            Status = Usbfn->ConfigureEnableEndpoints(Usbfn,
              &mElishUsbDeviceInfo);
            Print(L"UsbFn reconfigure after StartImage=%r\n", Status);
          }
          DeviceConfigured = FALSE;
          ConfigurePending = FALSE;
          CtrlQueued = FALSE;
          RxQueued = FALSE;
          TxQueued = FALSE;
          DownloadPending = FALSE;
          continue;
        } else if (ExecutePending) {
          ExecutePending = FALSE;
          Status = Usbfn->StopController(Usbfn);
          Print(L"UsbFn StopController before image=%r\n", Status);
          Status = gBS->LoadImage(FALSE, gImageHandle, NULL, DownloadBuffer,
            DownloadExpected, &ChildImage);
          Print(L"USB image LoadImage=%r handle=%p bytes=%u\n",
            Status, ChildImage, DownloadExpected);
          if (!EFI_ERROR(Status)) {
            Status = gBS->StartImage(ChildImage, NULL, NULL);
            Print(L"USB image StartImage returned=%r\n", Status);
          }
        }
      }
      EventCount++;
    } else if (EFI_ERROR(Status) && Status != EFI_NOT_READY && EventCount < 40) {
      Print(L"UsbFn EventHandler=%r raw=%lx\n", Status, (UINT64)Status);
      EventCount++;
    }
    gBS->Stall(1000);
  }
  Print(L"UsbFn bulk poll complete events=%u configured=%u rx=%u tx=%u\n",
    EventCount, (UINT32)DeviceConfigured, (UINT32)RxQueued, (UINT32)TxQueued);
}
#endif
#ifdef ELISH_USB_EXPLICIT_START_TEST
typedef EFI_STATUS (EFIAPI *ELISH_USB_START_CONTROLLER)(VOID *This, UINT32 Core, UINT32 Mode);
STATIC VOID ElishUsbExplicitStart(EFI_LOADED_IMAGE_PROTOCOL *Image)
{
  EFI_GUID ConfigGuid = {0xe722b03f,0xb250,0x42ce,{0x8e,0xbd,0x5b,0xd5,0x18,0x12,0xd0,0x37}};
  EFI_HANDLE *Handles = NULL;
  VOID *Interface = NULL, *Usbfn = NULL;
  ELISH_USB_START_CONTROLLER Start;
  EFI_STATUS Status;
  UINT64 Revision;
  UINT32 Fields[2];
  UINTN Count = 0, I, Base = (UINTN)Image->ImageBase;

  Status = gBS->LocateProtocol(&ConfigGuid, NULL, &Interface);
  Print(L"USB explicit start: management lookup=%r ptr=%p\n", Status, Interface);
  if (EFI_ERROR(Status) || Interface == NULL ||
      !ElishReadableRange((UINTN)Interface, 0x58, TRUE, FALSE)) return;
  CopyMem(&Revision, Interface, sizeof(Revision));
  CopyMem(&Start, (UINT8 *)Interface + 0x50, sizeof(Start));
  if (Revision != 0x10005 || Base == 0 || (UINTN)Start != Base + 0x14ec) {
    Print(L"USB explicit start ABI rejected rev=%lx start=%p\n", Revision, Start); return;
  }
  Print(L"Calling management Start(core=0, mode=4)\n");
  Status = Start(Interface, 0, 4);
  Print(L"Management Start returned %r raw=%lx\n", Status, (UINT64)Status);
  if (EFI_ERROR(Status)) return;

  Status = gBS->LocateHandleBuffer(ByProtocol, &ConfigGuid, NULL, &Count, &Handles);
  Print(L"Post-start Config handles=%r count=%u\n", Status, Count);
  if (!EFI_ERROR(Status)) for (I = 0; I < Count; I++) {
    Interface = NULL;
    Status = gBS->HandleProtocol(Handles[I], &ConfigGuid, &Interface);
    if (EFI_ERROR(Status) || Interface == NULL ||
        !ElishReadableRange((UINTN)Interface, 0x90, TRUE, FALSE)) continue;
    CopyMem(Fields, (UINT8 *)Interface + 0x88, sizeof(Fields));
    Print(L"  handle=%p +88=%u +8c=%u\n", Handles[I], Fields[0], Fields[1]);
    if (Fields[0] <= 3 && Fields[1] == 4) {
      Status = gBS->ConnectController(Handles[I], NULL, NULL, TRUE);
      Print(L"  ConnectController=%r raw=%lx\n", Status, (UINT64)Status);
    }
  }
  if (Handles != NULL) FreePool(Handles);
  Status = gBS->LocateProtocol(&gEfiUsbFunctionIoProtocolGuid, NULL, &Usbfn);
  Print(L"Post-connect USB Function IO=%r ptr=%p\n", Status, Usbfn);
#ifdef ELISH_USBFN_ENUM_TEST
  if (!EFI_ERROR(Status)) ElishUsbFunctionEnumerate((EFI_USBFN_IO_PROTOCOL *)Usbfn);
#endif
}
#endif
STATIC VOID ElishUsbInitVariableTrace(VOID)
{
  EFI_GUID Id = {0x9670a56f,0xe4cc,0x4c40,{0x8d,0x68,0x22,0x19,0x6a,0x18,0x07,0xb1}};
  UINT64 Record[36];
  UINTN I, J;
  for (I = 0; I < gST->NumberOfTableEntries; I++) {
    if (!CompareGuid(&gST->ConfigurationTable[I].VendorGuid, &Id)) continue;
    if (!ElishReadableRange((UINTN)gST->ConfigurationTable[I].VendorTable, sizeof(Record), TRUE, FALSE)) return;
    CopyMem(Record, gST->ConfigurationTable[I].VendorTable, sizeof(Record));
    if (Record[0] != 1 || Record[1] != 0 || Record[2] > 8) {
      Print(L"Init variable trace rejected\n"); return;
    }
    Print(L"Init variables: %lu records (maximum 8)\n", Record[2]);
    Print(L"IDs: 1=Primary 2=Secondary 3=Loopback\n");
    for (J = 0; J < Record[2]; J++) {
      Print(L"id=%lu status=%r size=%lu value=%lx\n", Record[4+4*J],
        (EFI_STATUS)Record[5+4*J], Record[6+4*J], Record[7+4*J]);
    }
    Print(L"Value FFFFFFFFFFFFFFFF means not captured.\n");
    return;
  }
  Print(L"Init variable trace absent\n");
}
STATIC VOID ElishUsbPolicyVariables(VOID)
{
  EFI_GUID Vendor = {0x882f8c2b,0x9646,0x435f,{0x8d,0xe5,0xf2,0x08,0xff,0x80,0xc1,0xbd}};
  CHAR16 *Names[3] = {L"UsbConfigPrimaryPort", L"UsbConfigSecondaryPort", L"EnableSLTLoopback"};
  UINTN I, Size;
  UINT32 Attributes;
  UINT8 Value;
  EFI_STATUS Status;
  for (I = 0; I < 3; I++) {
    Size = sizeof(Value); Value = 0; Attributes = 0;
    Status = gRT->GetVariable(Names[I], &Vendor, &Attributes, &Size, &Value);
    Print(L"%s: %r bytes=%u", Names[I], Status, Size);
    if (!EFI_ERROR(Status) && Size == sizeof(Value))
      Print(L" value=%u attrs=%x", (UINT32)Value, Attributes);
    Print(L"\n");
  }
}
STATIC VOID ElishUsbCoreSnapshot(EFI_LOADED_IMAGE_PROTOCOL *Image)
{
  UINTN Base = (UINTN)Image->ImageBase, I;
  UINT32 Signature[5], Fields[2], PortType;
  UINT64 Handles[3];
  UINT64 Revision, Start;
  UINT32 PolicyMode;
  UINT8 Redirect, PolicyEnabled;
  UINT8 *Object;
  // Offsets apply only to the audited sm8250 binary. Check its code signature.
  CONST UINT32 Expected[5] = {0x321f03ea,0xf85783a8,0xb902810a,0x321003ea,0xb902850a};
  if (Base == 0 || Image->ImageSize < 0x15bcd ||
      Base > MAX_UINTN - 0x15bcd ||
      !ElishReadableRange(Base + 0x3c4c, sizeof(Signature), TRUE, FALSE)) return;
  CopyMem(Signature, (VOID *)(Base + 0x3c4c), sizeof(Signature));
  if (CompareMem(Signature, Expected, sizeof(Signature)) != 0) {
    Print(L"USB snapshot binary signature rejected\n"); return;
  }
  Print(L"USB snapshot image base=%p\n", Image->ImageBase);
  Print(L"Expected management interface=%p\n", (VOID *)(Base + 0x15558));
  if (ElishReadableRange(Base + 0x15558, 0x58, TRUE, FALSE)) {
    CopyMem(&Revision, (VOID *)(Base + 0x15558), sizeof(Revision));
    CopyMem(&Start, (VOID *)(Base + 0x155a8), sizeof(Start));
    Print(L"Management revision=%lx start=%lx expected=%lx\n", Revision, Start, (UINT64)(Base + 0x14ec));
  }
  if (ElishReadableRange(Base + 0x15bcc, 1, TRUE, FALSE)) {
    CopyMem(&Redirect, (VOID *)(Base + 0x15bcc), 1);
    Print(L"Core redirect flag=%u\n", (UINT32)Redirect);
  }
  for (I = 0; I < 2; I++) {
    Object = (UINT8 *)(Base + 0x15360 + I * 0xe8);
    if (!ElishReadableRange((UINTN)Object, 0xe8, TRUE, FALSE)) continue;
    CopyMem(Handles, Object + 8, sizeof(Handles));
    CopyMem(Fields, Object + 0xb0, sizeof(Fields));
    CopyMem(&PolicyEnabled, Object + 0xe0, 1);
    CopyMem(&PolicyMode, Object + 0xe4, sizeof(PolicyMode));
    Print(L"Core %u id=%u mode=%u handle08=%lx handle10=%lx\n",
      I, Fields[0], Fields[1], Handles[0], Handles[1]);
    Print(L"  policy-enabled=%u policy-mode=%u\n", (UINT32)PolicyEnabled, PolicyMode);
    Print(L"  interface=%p port-info=%lx\n", Object + 0x28, Handles[2]);
    if (Handles[2] != 0 && ElishReadableRange((UINTN)Handles[2], sizeof(PortType), TRUE, FALSE)) {
      CopyMem(&PortType, (VOID *)(UINTN)Handles[2], sizeof(PortType));
      Print(L"  port-info first-u32=%u\n", PortType);
    }
  }
  ElishUsbPolicyVariables();
  ElishUsbInitVariableTrace();
}
STATIC VOID ElishUsbControllers(VOID)
{
  EFI_GUID Id = {0xe722b03f,0xb250,0x42ce,{0x8e,0xbd,0x5b,0xd5,0x18,0x12,0xd0,0x37}};
  EFI_HANDLE *Handles = NULL;
  EFI_OPEN_PROTOCOL_INFORMATION_ENTRY *Info;
  VOID *Interface;
  EFI_STATUS Status;
  UINTN Count = 0, I, J, Entries;
  UINT32 Fields[2];
  Status = gBS->LocateHandleBuffer(ByProtocol, &Id, NULL, &Count, &Handles);
  Print(L"USB Config controllers: %r count=%u\n", Status, Count);
  if (EFI_ERROR(Status)) return;
  for (I = 0; I < Count && I < 8; I++) {
    Interface = NULL;
    Status = gBS->HandleProtocol(Handles[I], &Id, &Interface);
    Print(L"Controller %u handle=%p status=%r ptr=%p\n", I, Handles[I], Status, Interface);
    if (!EFI_ERROR(Status) && Interface != NULL &&
        ElishReadableRange((UINTN)Interface, 0x90, TRUE, FALSE)) {
      CopyMem(Fields, (UINT8 *)Interface + 0x88, sizeof(Fields));
      Print(L"  +88=%u +8c=%u numeric-match=%u\n", Fields[0], Fields[1],
        (UINT32)(Fields[0] <= 3 && Fields[1] == 4));
    } else {
      Print(L"  interface fields NOT read\n");
    }
    Info = NULL;
    Entries = 0;
    Status = gBS->OpenProtocolInformation(Handles[I], &Id, &Info, &Entries);
    Print(L"  open records: %r count=%u\n", Status, Entries);
    if (!EFI_ERROR(Status)) for (J = 0; J < Entries && J < 8; J++) {
      Print(L"  agent=%p child=%p attrs=%x opens=%u\n", Info[J].AgentHandle,
        Info[J].ControllerHandle, Info[J].Attributes, Info[J].OpenCount);
    }
    if (Info != NULL) FreePool(Info);
  }
  if (Count > 8) Print(L"Only first 8 controllers shown\n");
  if (Handles != NULL) FreePool(Handles);
  Print(L"Numeric match is NOT proof of USB startup.\n");
}
STATIC VOID ElishUsbTrace(VOID)
{
  EFI_GUID Id = {0xe134c8b1,0xa2b4,0x4fea,{0x94,0x12,0x53,0x78,0x61,0x44,0x26,0xab}};
  UINTN I;
  UINT64 Record[30];
  UINTN J;
  EFI_GUID FailedGuid;
  for (I = 0; I < gST->NumberOfTableEntries; I++) {
    if (!CompareGuid(&gST->ConfigurationTable[I].VendorGuid, &Id)) continue;
    if (!ElishReadableRange((UINTN)gST->ConfigurationTable[I].VendorTable, sizeof(Record), TRUE, FALSE)) {
      Print(L"UsbConfig trace memory rejected\n"); return;
    }
    CopyMem(Record, gST->ConfigurationTable[I].VendorTable, sizeof(Record));
    if (Record[0] != 2 || Record[1] < 1 || Record[1] > 3) {
      Print(L"UsbConfig trace format rejected\n"); return;
    }
    Print(L"UsbConfig phase=%lu load=%r\n", Record[1], (EFI_STATUS)Record[2]);
    if (Record[1] == 3) Print(L"UsbConfig start=%r raw=0x%lx\n", (EFI_STATUS)Record[3], Record[3]);
    Print(L"Locate calls=%lu failures=%lu (first 8 shown)\n", Record[4], Record[5]);
    for (J = 0; J < Record[5] && J < 8; J++) {
      CopyMem(&FailedGuid, &Record[6 + J * 3], sizeof(FailedGuid));
      Print(L"%g %r\n", &FailedGuid, (EFI_STATUS)Record[8 + J * 3]);
    }
    return;
  }
  Print(L"UsbConfig trace absent (not proof of no dispatch)\n");
}
STATIC VOID ElishUsbImages(VOID)
{
  EFI_GUID Ids[3] = {
    {0x94f8a6a7,0xdc34,0x4101,{0x88,0xc1,0x99,0x17,0x9c,0xce,0xae,0x83}},
    {0xcd823a4d,0x7dec,0x4531,{0xae,0x5d,0x41,0x34,0xfa,0x41,0x27,0xb8}},
    {0x11faed4c,0xb21f,0x4d88,{0x8e,0x48,0xc4,0xc2,0x8a,0x1e,0x50,0xdf}}
  };
  CONST CHAR16 *Names[3] = {L"Usbfn", L"UsbConfig", L"UsbPwr"};
  EFI_HANDLE *Images = NULL, *Bindings = NULL;
  UINTN Count = 0, BindingCount = 0, I, J, K, Nodes, Length;
  UINTN Found[3] = {0,0,0}, Bound[3] = {0,0,0};
  EFI_LOADED_IMAGE_PROTOCOL *Image;
  EFI_LOADED_IMAGE_PROTOCOL *ConfigImage = NULL;
  EFI_DRIVER_BINDING_PROTOCOL *Binding;
  EFI_DEVICE_PATH_PROTOCOL *Node;
  EFI_GUID FileId;
  EFI_STATUS Status;
  Status = gBS->LocateHandleBuffer(ByProtocol, &gEfiDriverBindingProtocolGuid,
    NULL, &BindingCount, &Bindings);
  Print(L"DriverBinding enumeration: %r count=%u\n", Status, BindingCount);
  Status = gBS->LocateHandleBuffer(ByProtocol, &gEfiLoadedImageProtocolGuid,
    NULL, &Count, &Images);
  Print(L"LoadedImage enumeration: %r count=%u\n", Status, Count);
  if (!EFI_ERROR(Status)) for (I = 0; I < Count; I++) {
    Status = gBS->HandleProtocol(Images[I], &gEfiLoadedImageProtocolGuid, (VOID **)&Image);
    if (EFI_ERROR(Status) || Image == NULL) continue;
    Node = Image->FilePath;
    // Firmware-owned device paths; bound traversal, never call image entry points.
    for (Nodes = 0; Node != NULL && Nodes < 32; Nodes++) {
      Length = DevicePathNodeLength(Node);
      if (Length < sizeof(*Node) || Length > 4096 || IsDevicePathEnd(Node)) break;
      if (DevicePathType(Node) == MEDIA_DEVICE_PATH &&
          DevicePathSubType(Node) == MEDIA_PIWG_FW_FILE_DP &&
          Length == sizeof(MEDIA_FW_VOL_FILEPATH_DEVICE_PATH)) {
        CopyMem(&FileId, &((MEDIA_FW_VOL_FILEPATH_DEVICE_PATH *)Node)->FvFileName, sizeof(FileId));
        for (K = 0; K < 3; K++) if (CompareGuid(&FileId, &Ids[K])) {
          Found[K]++;
          if (K == 1) ConfigImage = Image;
          for (J = 0; J < BindingCount; J++) {
            Status = gBS->HandleProtocol(Bindings[J], &gEfiDriverBindingProtocolGuid, (VOID **)&Binding);
            if (!EFI_ERROR(Status) && Binding != NULL && Binding->ImageHandle == Images[I]) Bound[K]++;
          }
        }
        break;
      }
      Node = NextDevicePathNode(Node);
    }
  }
  for (K = 0; K < 3; K++) Print(L"%s: loaded=%u binding=%u\n", Names[K], Found[K], Bound[K]);
  if (Images != NULL) FreePool(Images);
  if (Bindings != NULL) FreePool(Bindings);
  Print(L"Counts do not prove controller binding success.\n");
  ElishUsbTrace();
  ElishUsbControllers();
  if (ConfigImage != NULL) ElishUsbCoreSnapshot(ConfigImage);
#ifdef ELISH_USB_EXPLICIT_START_TEST
  if (ConfigImage != NULL) ElishUsbExplicitStart(ConfigImage);
#endif
}
