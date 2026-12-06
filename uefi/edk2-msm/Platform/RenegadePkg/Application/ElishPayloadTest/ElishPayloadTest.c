#include <Uefi.h>

#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>

EFI_STATUS
EFIAPI
UefiMain (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  Print (L"\r\n========================================\r\n");
  Print (L"ELISH PAYLOAD EXECUTION PASS\r\n");
  Print (L"LoadImage and StartImage both succeeded.\r\n");
  Print (L"========================================\r\n");
  gBS->Stall (30U * 1000U * 1000U);
  return EFI_SUCCESS;
}
