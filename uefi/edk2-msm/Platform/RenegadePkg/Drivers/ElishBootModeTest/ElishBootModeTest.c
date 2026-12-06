// SPDX-License-Identifier: BSD-2-Clause-Patent
// Opt-in normal-boot diagnostic policy, NOT a charger or battery driver.
#include <Uefi.h>
#include <Library/UefiBootServicesTableLib.h>
typedef EFI_STATUS (EFIAPI *BOOLEAN_QUERY)(BOOLEAN *);
typedef EFI_STATUS (EFIAPI *VOLTAGE_QUERY)(UINT32 *);
typedef EFI_STATUS (EFIAPI *POWER_QUERY)(UINT32, VOID *);
typedef struct {
  UINT64 Revision;
  BOOLEAN_QUERY ChargerPresent;
  BOOLEAN_QUERY BatteryPresent;
  VOLTAGE_QUERY BatteryVoltage;
  BOOLEAN_QUERY IsOffModeCharging;
  POWER_QUERY IsPowerOk;
} ELISH_CHARGER_EX;
STATIC EFI_GUID mId = {0x6edc8a6d,0x2663,0x43cd,{0x90,0xff,0x46,0x21,0xff,0xd1,0x0d,0xf5}};
STATIC EFI_STATUS EFIAPI UnsupportedBoolean(BOOLEAN *Value)
{ return Value == NULL ? EFI_INVALID_PARAMETER : EFI_UNSUPPORTED; }
STATIC EFI_STATUS EFIAPI UnsupportedVoltage(UINT32 *Value)
{ return Value == NULL ? EFI_INVALID_PARAMETER : EFI_UNSUPPORTED; }
STATIC EFI_STATUS EFIAPI UnsupportedPower(UINT32 Type, VOID *Value)
{ return Value == NULL ? EFI_INVALID_PARAMETER : EFI_UNSUPPORTED; }
STATIC EFI_STATUS EFIAPI NormalDiagnosticBoot(BOOLEAN *Value)
{
  if (Value == NULL) return EFI_INVALID_PARAMETER;
  *Value = FALSE;
  return EFI_SUCCESS;
}
STATIC ELISH_CHARGER_EX mInterface = {
  0x10003, UnsupportedBoolean, UnsupportedBoolean, UnsupportedVoltage,
  NormalDiagnosticBoot, UnsupportedPower
};
EFI_STATUS EFIAPI ElishBootModeEntry(EFI_HANDLE Image, EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_STATUS Status;
  VOID *Existing = NULL;
  EFI_HANDLE Handle = NULL;
  Status = gBS->LocateProtocol(&mId, NULL, &Existing);
  if (!EFI_ERROR(Status)) return EFI_ALREADY_STARTED;
  if (Status != EFI_NOT_FOUND) return Status;
  return gBS->InstallProtocolInterface(&Handle, &mId, EFI_NATIVE_INTERFACE, &mInterface);
}
