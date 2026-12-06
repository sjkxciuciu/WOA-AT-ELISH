"""gpuv13 header = gpuv3 + WinPE stored on the esp:
    fastboot stage pe.img; fastboot getvar put-pe   store it as \\elish\\pe.img
    fastboot getvar pe-size                         size of the stored file
    fastboot getvar boot-pe                         read it and boot it as the RAM disk
"""
import pathlib
R = pathlib.Path(__file__).resolve().parent.parent
t = (R / "gpuv8" / "ElishUsbImages.h").read_bytes().decode("utf-8")


def sub(old, new):
    global t
    assert t.count(old) == 1, old
    t = t.replace(old, new)


sub("STATIC EFI_STATUS ElishWriteEspRun(UINT8 *Buffer, UINTN Size)\n{", "STATIC EFI_STATUS ElishWriteEspFile(CONST CHAR16 *Name, UINT8 *Buffer, UINTN Size)\n{")
sub('''      !EFI_ERROR(Root->Open(Root, &File, L"\\\\elish\\\\run.cmd",
        EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0))) {''', '''      !EFI_ERROR(Root->Open(Root, &File, (CHAR16 *)Name,
        EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0))) {''')
sub('''    Status = Root->Open(Root, &File, L"\\\\elish\\\\run.cmd",
      EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0);''', '''    Status = Root->Open(Root, &File, (CHAR16 *)Name,
      EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0);''')
sub('''  Print(L"ESP run.cmd write=%r bytes=%u\\n", Status, Written);
  return Status;
}
''', '''  Print(L"ESP %s write=%r bytes=%u\\n", Name, Status, Written);
  return Status;
}
STATIC EFI_STATUS ElishWriteEspRun(UINT8 *Buffer, UINTN Size)
{
  return ElishWriteEspFile(L"\\\\elish\\\\run.cmd", Buffer, Size);
}
// gpuv13: open \\elish\\pe.img; *Pages != NULL also loads it into new pages.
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
    Status = Root->Open(Root, &File, L"\\\\elish\\\\pe.img", EFI_FILE_MODE_READ, 0);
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
  Print(L"ESP pe.img=%r bytes=%u\\n", Status, *Size);
  return Status;
}
''')
sub("BOOLEAN RamDiskPending = FALSE, EspBootPending = FALSE, FromEsp;", "BOOLEAN RamDiskPending = FALSE, EspBootPending = FALSE, FromEsp;\n  BOOLEAN PePutPending = FALSE, PeBootPending = FALSE;\n  UINTN PeSize = 0;")
sub('''} else if (Received == sizeof("getvar:put-run") - 1 &&''', '''} else if (Received == sizeof("getvar:put-pe") - 1 &&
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
          } else if (Received == sizeof("getvar:put-run") - 1 &&''')
sub("        if (RamDiskPending || EspBootPending) {\n", '''        if (PePutPending) {
          PePutPending = FALSE;
          ElishWriteEspFile(L"\\\\elish\\\\pe.img", DownloadBuffer, DownloadExpected);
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
''')
out = pathlib.Path(__file__).resolve().parent / "ElishUsbImages.h"
out.write_bytes(t.encode("utf-8"))
print("ok", len(t))
