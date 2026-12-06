// SPDX-License-Identifier: BSD-2-Clause-Patent
// Opt-in elish bring-up. No filesystem writes or boot-option changes here.
extern EFI_GUID gKernelFdtProtocolGuid;
extern EFI_GUID gEfiUsbFunctionIoProtocolGuid;
extern EFI_GUID gUsbDeviceProtocolGuid;
typedef struct { VOID *Fdt; UINTN FdtSize; } ELISH_FDT_INTERFACE;
STATIC BOOLEAN ElishReadableRange(UINTN Address, UINTN Length, BOOLEAN AllowDriverCode, BOOLEAN Payload)
{
  EFI_MEMORY_DESCRIPTOR *Map = NULL, *D;
  UINTN Size = 0, Key, Step = 0, Offset, Capacity, Attempt;
  UINT32 Version;
  EFI_STATUS Status;
  BOOLEAN Valid = FALSE;
  UINT64 End;
  if (Length == 0 || Address > MAX_UINTN - Length) return FALSE;
  Status = gBS->GetMemoryMap(&Size, NULL, &Key, &Step, &Version);
  if (Status != EFI_BUFFER_TOO_SMALL || Step < sizeof(*Map)) {
    Print(L"Memory map sizing failed: %r step=%u\n", Status, Step); return FALSE;
  }
  for (Attempt = 0; Attempt < 3; Attempt++) {
    if (Size > SIZE_1MB || Step > SIZE_4KB) break;
    Capacity = Size + 8 * Step;
    Map = AllocatePool(Capacity);
    if (Map == NULL) break;
    Size = Capacity;
    Status = gBS->GetMemoryMap(&Size, Map, &Key, &Step, &Version);
    if (!EFI_ERROR(Status) && Step >= sizeof(*Map)) {
      for (Offset = 0; Offset + Step <= Size; Offset += Step) {
        D = (EFI_MEMORY_DESCRIPTOR *)((UINT8 *)Map + Offset);
        if ((D->Attribute & EFI_MEMORY_RP) != 0 ||
            D->NumberOfPages > (MAX_UINT64 - D->PhysicalStart) / EFI_PAGE_SIZE) continue;
        End = D->PhysicalStart + D->NumberOfPages * EFI_PAGE_SIZE;
        if (Address >= D->PhysicalStart && Address + Length <= End) {
          Print(L"Range %lx: type=%u attr=%lx\n", (UINT64)Address, D->Type, D->Attribute);
          Valid = D->Type == EfiBootServicesData || D->Type == EfiLoaderData ||
                  (AllowDriverCode && D->Type == EfiBootServicesCode);
          if (Payload) {
            // Only the board's explicitly reserved, write-back Kernel RAM.
            Valid = D->Type == EfiReservedMemoryType &&
                    (D->Attribute & EFI_MEMORY_WB) != 0 &&
                    Address >= 0xA0000000ULL && Address + Length <= 0xB0000000ULL;
          }
          break;
        }
      }
    }
    if (EFI_ERROR(Status)) Print(L"Memory map query: %r\n", Status);
    FreePool(Map);
    if (Status != EFI_BUFFER_TOO_SMALL) break;
  }
  if (!Valid) Print(L"Range not accepted: %lx length=%u\n", (UINT64)Address, Length);
  return Valid;
}
STATIC UINT32 ElishBe32(CONST UINT8 *P)
{
  return ((UINT32)P[0] << 24) | ((UINT32)P[1] << 16) | ((UINT32)P[2] << 8) | P[3];
}
#include "ElishUsbImages.h"
STATIC VOID ElishUsbProtocolProbe(VOID)
{
  VOID *Interface = NULL;
  EFI_STATUS Status;
  UINT32 Revision;
  Status = gBS->LocateProtocol(&gEfiUsbFunctionIoProtocolGuid, NULL, &Interface);
  Print(L"USB Function IO lookup: %r\n", Status);
  if (!EFI_ERROR(Status) && ElishReadableRange((UINTN)Interface, sizeof(Revision), TRUE, FALSE)) {
    CopyMem(&Revision, Interface, sizeof(Revision));
    Print(L"USB Function IO revision=0x%08x\n", Revision);
  } else if (!EFI_ERROR(Status)) {
    Print(L"USB Function IO interface range rejected\n");
  }
  Interface = NULL;
  Status = gBS->LocateProtocol(&gUsbDeviceProtocolGuid, NULL, &Interface);
  Print(L"Embedded USB Device lookup: %r\n", Status);
  Print(L"USB query only; no controller or endpoint calls.\n");
}
#include "ElishFdtProbe.h"
#include "ElishRamDiskProbe.h"
STATIC VOID ElishInitrdInfo(VOID)
{
  ELISH_FDT_INTERFACE *Protocol = NULL;
  EFI_STATUS Status;
  CONST UINT8 *Fdt;
  UINT64 Start, End;
  UINT32 Found;
  UINT32 Total, StructOffset, StringsOffset, StructSize, StringsSize, Version;
  Status = gBS->LocateProtocol(&gKernelFdtProtocolGuid, NULL, (VOID **)&Protocol);
  Print(L"FDT protocol lookup: %r\n", Status);
  if (EFI_ERROR(Status)) return;
  if (!ElishReadableRange((UINTN)Protocol, sizeof(*Protocol), TRUE, FALSE)) {
    Print(L"Interface memory range rejected\n"); return;
  }
  Fdt = Protocol->Fdt;
  Print(L"FDT address=%lx bytes=%u\n", (UINT64)(UINTN)Fdt, Protocol->FdtSize);
  if (Protocol->FdtSize < 40 || Protocol->FdtSize > SIZE_2MB ||
      !ElishReadableRange((UINTN)Fdt, Protocol->FdtSize, FALSE, FALSE)) {
    Print(L"FDT memory range rejected\n"); return;
  }
  Print(L"Reading FDT header...\n");
  Total = ElishBe32(Fdt + 4); Version = ElishBe32(Fdt + 20);
  if (ElishBe32(Fdt) != 0xd00dfeed || Total < 40 || Total > Protocol->FdtSize ||
      Version != 17 || ElishBe32(Fdt + 24) > 17) {
    Print(L"FDT header rejected\n"); return;
  }
  StructOffset = ElishBe32(Fdt + 8); StringsOffset = ElishBe32(Fdt + 12);
  StringsSize = ElishBe32(Fdt + 32); StructSize = ElishBe32(Fdt + 36);
  if (StructOffset < 40 || StringsOffset < 40 || (StructOffset & 3) != 0 ||
      StructOffset > Total || StructSize > Total - StructOffset ||
      StringsOffset > Total || StringsSize > Total - StringsOffset) {
    Print(L"FDT section bounds rejected\n"); return;
  }
  Print(L"FDT header/bounds PASS total=%u version=%u\n", Total, Version);
  if (!ElishFindInitrd(Fdt, Protocol->FdtSize, &Start, &End, &Found)) {
    Print(L"FDT structure rejected\n"); return;
  }
  Print(L"Initrd fields mask=%u (3=both)\n", Found);
  if (Found & 1) Print(L"initrd-start=0x%lx\n", Start);
  if (Found & 2) Print(L"initrd-end=0x%lx\n", End);
  if (Found == 3 && End > Start) Print(L"initrd bytes=%lu\n", End - Start);
  else Print(L"Initrd absent/incomplete/empty/reversed\n");
  if (Found == 3 && End > Start && End - Start == 1474560 &&
      Start <= MAX_UINTN && ElishReadableRange((UINTN)Start, 1474560, FALSE, TRUE)) {
    ElishRamDiskProbe((UINTN)Start);
    return;
  }
  if (Found == 3 && End > Start && End - Start == 4096 &&
      Start <= MAX_UINTN &&
      ElishReadableRange((UINTN)Start, 4096, FALSE, TRUE)) {
    CONST CHAR8 Marker[] = "ELISH-PAYLOAD-PROBE-4096\n";
    CONST volatile UINT8 *Payload = (CONST volatile UINT8 *)(UINTN)Start;
    UINTN I;
    UINT8 Expected, Actual;
    Print(L"Reading 4096-byte marker...\n");
    for (I = 0; I < 4096; I++) {
      Expected = I < sizeof(Marker) - 1 ? (UINT8)Marker[I] :
                 (UINT8)((I - (sizeof(Marker) - 1)) & 255);
      Actual = Payload[I];
      if (Actual != Expected) {
        Print(L"Payload FAIL offset=%u expected=%02x actual=%02x\n", I, Expected, Actual);
        return;
      }
    }
    Print(L"Payload PASS: all 4096 bytes match\n");
  } else Print(L"Payload rejected; memory NOT accessed.\n");
}

STATIC VOID ElishDiagnostics(VOID)
{
  EFI_STATUS Status;
  EFI_HANDLE *Handles;
  EFI_BLOCK_IO_PROTOCOL *Block;
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop;
  UINTN Count, Index, Disks, Partitions, Tested, Alignment, Pages;
  VOID *Buffer;

  gST->ConOut->ClearScreen(gST->ConOut);
  Print(L"ELISH DIAG v4 - normal boot mode adapter test\n");
  Print(L"No keyboard needed. Photograph this screen.\n\n");
  Status = gBS->LocateProtocol(&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop);
  if (!EFI_ERROR(Status) && Gop->Mode != NULL && Gop->Mode->Info != NULL) {
    Print(L"GOP: %ux%u stride=%u format=%u\n",
      Gop->Mode->Info->HorizontalResolution,
      Gop->Mode->Info->VerticalResolution,
      Gop->Mode->Info->PixelsPerScanLine, Gop->Mode->Info->PixelFormat);
  } else {
    Print(L"GOP unavailable: %r\n", Status);
  }

  Handles = NULL;
  Count = 0;
  Status = gBS->LocateHandleBuffer(ByProtocol, &gEfiSimpleFileSystemProtocolGuid,
    NULL, &Count, &Handles);
  Print(L"Filesystem handles: %u (%r)\n", Count, Status);
  if (Handles != NULL) FreePool(Handles);

  Handles = NULL;
  Count = 0;
  Disks = Partitions = Tested = 0;
  Status = gBS->LocateHandleBuffer(ByProtocol, &gEfiBlockIoProtocolGuid,
    NULL, &Count, &Handles);
  Print(L"Block handles: %u (%r)\n", Count, Status);
  if (!EFI_ERROR(Status)) {
    for (Index = 0; Index < Count; Index++) {
      Status = gBS->HandleProtocol(Handles[Index], &gEfiBlockIoProtocolGuid,
        (VOID **)&Block);
      if (EFI_ERROR(Status) || Block->Media == NULL) continue;
      if (Block->Media->LogicalPartition) { Partitions++; continue; }
      Disks++;
      if (!Block->Media->MediaPresent || Block->Media->LastBlock < 1 ||
          Block->Media->BlockSize < 512 || Block->Media->BlockSize > 65536 ||
          Tested >= 8) continue;
      Alignment = MAX((UINTN)Block->Media->IoAlign, (UINTN)EFI_PAGE_SIZE);
      if (Alignment > SIZE_1MB || (Alignment & (Alignment - 1)) != 0) continue;
      Pages = EFI_SIZE_TO_PAGES(Block->Media->BlockSize);
      Buffer = AllocateAlignedPages(Pages, Alignment);
      if (Buffer == NULL) { Print(L"Buffer allocation failed\n"); break; }
      Tested++;
      // Print before calling the binary driver: last visible line identifies a hang.
      Print(L"Disk %u: bs=%u last=%lx reading LBA1...\n",
        Disks, Block->Media->BlockSize, Block->Media->LastBlock);
      Status = Block->ReadBlocks(Block, Block->Media->MediaId, 1,
        Block->Media->BlockSize, Buffer);
      Print(L"  read=%r GPT-signature=%s\n", Status,
        (!EFI_ERROR(Status) && CompareMem(Buffer, "EFI PART", 8) == 0) ? L"yes" : L"no");
      FreeAlignedPages(Buffer, Pages);
    }
    FreePool(Handles);
  }
  ElishInitrdInfo();
  ElishUsbProtocolProbe();
  ElishUsbImages();
  Print(L"\nDisks=%u partitions=%u reads=%u\n", Disks, Partitions, Tested);
  Print(L"DONE. No Windows started. No automatic reboot.\n");
  Print(L"Hold power to restart after recording results.\n");
  // Remain here instead of running capsules, boot-option updates or a shell script.
  for (;;) gBS->Stall(1000000);
}
