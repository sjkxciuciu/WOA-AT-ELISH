// SPDX-License-Identifier: BSD-2-Clause-Patent
// Diagnostic-only read-only disk. Backing RAM remains board-reserved until reset.
#include <Protocol/SimpleFileSystem.h>
STATIC CONST UINT8 *mElishDisk;
STATIC EFI_BLOCK_IO_MEDIA mElishMedia;
STATIC EFI_BLOCK_IO_PROTOCOL mElishBlock;
STATIC struct {
  VENDOR_DEVICE_PATH Vendor;
  EFI_DEVICE_PATH_PROTOCOL End;
} mElishDiskPath;

STATIC EFI_STATUS EFIAPI ElishDiskReset(EFI_BLOCK_IO_PROTOCOL *This, BOOLEAN Extended)
{ return EFI_SUCCESS; }
STATIC EFI_STATUS EFIAPI ElishDiskFlush(EFI_BLOCK_IO_PROTOCOL *This)
{ return EFI_SUCCESS; }
STATIC EFI_STATUS EFIAPI ElishDiskWrite(EFI_BLOCK_IO_PROTOCOL *This, UINT32 Id,
  EFI_LBA Lba, UINTN Size, VOID *Buffer)
{ return EFI_WRITE_PROTECTED; }
STATIC EFI_STATUS EFIAPI ElishDiskRead(EFI_BLOCK_IO_PROTOCOL *This, UINT32 Id,
  EFI_LBA Lba, UINTN Size, VOID *Buffer)
{
  if (Id != mElishMedia.MediaId) return EFI_MEDIA_CHANGED;
  if (Size == 0) return EFI_SUCCESS;
  if (Buffer == NULL) return EFI_INVALID_PARAMETER;
  if (Size % 512 != 0) return EFI_BAD_BUFFER_SIZE;
  if (Lba > 2879 || Size / 512 > 2880 - Lba) return EFI_INVALID_PARAMETER;
  CopyMem(Buffer, mElishDisk + (UINTN)Lba * 512, Size);
  return EFI_SUCCESS;
}

STATIC VOID ElishRamDiskProbe(UINTN Address)
{
  EFI_STATUS Status;
  EFI_HANDLE Handle = NULL, FsHandle = NULL;
  EFI_DEVICE_PATH_PROTOCOL *Remaining;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
  EFI_FILE_PROTOCOL *Root = NULL, *File = NULL;
  CONST CHAR8 Expected[] = "ELISH RAMDISK READ TEST\r\n";
  CHAR8 Buffer[sizeof(Expected)];
  UINTN Size = sizeof(Buffer);
  UINT32 Crc;
  EFI_GUID Id = {0x108746a1,0x762d,0x4e72,{0xa4,0x8b,0x73,0x24,0x16,0x5a,0x29,0x91}};
  Print(L"Checking full FAT image CRC...\n");
  Status = gBS->CalculateCrc32((VOID *)Address, 1474560, &Crc);
  if (EFI_ERROR(Status) || Crc != 0x79ed4d1d) {
    Print(L"FAT image rejected: %r CRC=%08x\n", Status, Crc); return;
  }
  Print(L"FAT image CRC PASS\n");
  mElishDisk = (CONST UINT8 *)Address;
  ZeroMem(&mElishMedia, sizeof(mElishMedia));
  mElishMedia.MediaId = 0x454c4953;
  mElishMedia.MediaPresent = TRUE;
  mElishMedia.ReadOnly = TRUE;
  mElishMedia.BlockSize = 512;
  mElishMedia.LastBlock = 2879;
  mElishBlock.Revision = EFI_BLOCK_IO_PROTOCOL_REVISION;
  mElishBlock.Media = &mElishMedia;
  mElishBlock.Reset = ElishDiskReset;
  mElishBlock.ReadBlocks = ElishDiskRead;
  mElishBlock.WriteBlocks = ElishDiskWrite;
  mElishBlock.FlushBlocks = ElishDiskFlush;
  ZeroMem(&mElishDiskPath, sizeof(mElishDiskPath));
  mElishDiskPath.Vendor.Header.Type = HARDWARE_DEVICE_PATH;
  mElishDiskPath.Vendor.Header.SubType = HW_VENDOR_DP;
  SetDevicePathNodeLength(&mElishDiskPath.Vendor.Header, sizeof(VENDOR_DEVICE_PATH));
  CopyGuid(&mElishDiskPath.Vendor.Guid, &Id);
  SetDevicePathEndNode(&mElishDiskPath.End);
  Status = gBS->InstallMultipleProtocolInterfaces(&Handle,
    &gEfiDevicePathProtocolGuid, &mElishDiskPath,
    &gEfiBlockIoProtocolGuid, &mElishBlock, NULL);
  Print(L"Read-only RAM disk install: %r\n", Status);
  if (EFI_ERROR(Status)) return;
  Status = gBS->ConnectController(Handle, NULL, NULL, TRUE);
  Print(L"RAM disk connect: %r\n", Status);
  Remaining = (EFI_DEVICE_PATH_PROTOCOL *)&mElishDiskPath;
  Status = gBS->LocateDevicePath(&gEfiSimpleFileSystemProtocolGuid, &Remaining, &FsHandle);
  if (EFI_ERROR(Status) || !IsDevicePathEnd(Remaining)) {
    Print(L"RAM disk filesystem unavailable: %r\n", Status); return;
  }
  Status = gBS->HandleProtocol(FsHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs);
  if (!EFI_ERROR(Status)) Status = Fs->OpenVolume(Fs, &Root);
  if (!EFI_ERROR(Status)) Status = Root->Open(Root, &File, L"\\PROBE.TXT", EFI_FILE_MODE_READ, 0);
  if (!EFI_ERROR(Status)) Status = File->Read(File, &Size, Buffer);
  if (!EFI_ERROR(Status) && Size == sizeof(Expected) - 1 &&
      CompareMem(Buffer, Expected, sizeof(Expected) - 1) == 0)
    Print(L"RAMDISK FILE PASS: PROBE.TXT matches\n");
  else Print(L"RAMDISK FILE FAIL: %r bytes=%u\n", Status, Size);
  if (File != NULL) File->Close(File);
  if (Root != NULL) Root->Close(Root);
  // Keep the static protocol and reserved backing alive. Diagnostics halt next.
}
