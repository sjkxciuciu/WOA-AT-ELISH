/** @file
  elish Wi-Fi 2.4 GHz helper: power pm8150 LDO16 (VDD_ASD) from UEFI.

  Xiaomi's device tree for this board carries, under the qca6390 node,
  qca,bt-vdd-asd-supply = <&pm8150_l16> at 3.024-3.304 V (10 mA).  That rail
  supplies the shared BT/WLAN 2.4 GHz antenna switch.  Our own PEP controls no
  PMIC rails (the old qcpep did it through PPP_RESOURCE_ID_LDO16_A), so under
  Windows L16 is whatever the boot chain left behind -- very likely off.

  An unpowered antenna switch would let only strong nearby 2.4 GHz APs leak
  through while leaving 5 GHz untouched.  That is exactly what Wi-Fi steps
  W1-W4 measured: 5 GHz scan levels match a PC next to the tablet, 2.4 GHz is
  20-40 points weaker and intermittent, and several strong 2.4 GHz APs are
  never listed.  W3 ruled out BT/WLAN coex, W4 ruled out the BDF.

  This helper only reads the rail, sets the DT voltage, enables it and reads
  it back, printing every step.  If the protocol is absent (PmicDxe not
  dispatched) it says so instead of failing.

  The protocol is declared locally rather than through
  <Protocol/EFIPmicVreg.h> because that path is not on this module's include
  list, and adding QcomPkg to the INF is a build-system change that this
  bring-up tries to avoid.  Layout and GUID are copied verbatim from
  Silicon/Qualcomm/QcomPkg/Include/Protocol/EFIPmicVreg.h -- keep them in sync.

  Build switch: ELISH_PMIC_LDO16_PROBE in KernelErrataPatcher.c.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef ELISH_PMIC_H_
#define ELISH_PMIC_H_

// EFI_PMICVREG_PROTOCOL_GUID from EFIPmicVreg.h
STATIC EFI_GUID mElishPmicVregGuid = {
  0x22d38d3d, 0xe8b6, 0x4f8f,
  { 0x9c, 0x26, 0xbc, 0xeb, 0x07, 0xd6, 0xcb, 0x68 }
};

// EFI_PM_LDO_1 is 0 and EFI_PM_LDO_16 is the 16th member.
#define ELISH_PM_LDO_16_ID 15u
// pm8150 LDO16: DT says 3.024-3.304 V.  Use the low end.
#define ELISH_PMIC_LDO16_UV 3024000u
// pm8150 is PMIC device index 0 on this platform.
#define ELISH_PMIC_INDEX    0u

// EFI_PM_VREG_STATUS_TYPE: four INT32 enums then one BOOLEAN.
typedef struct {
  UINT32  PullDown;
  UINT32  SwMode;
  UINT32  PinCtrled;
  UINT32  SwEnable;
  BOOLEAN VregOk;
} ELISH_PM_VREG_STATUS;

typedef
EFI_STATUS
(EFIAPI *ELISH_PM_VREG_CONTROL) (
  IN UINT32  PmicDeviceIndex,
  IN UINT32  VregId,
  IN BOOLEAN Enable
  );

typedef
EFI_STATUS
(EFIAPI *ELISH_PM_VREG_GET_LEVEL) (
  IN  UINT32 PmicDeviceIndex,
  IN  UINT32 VregId,
  OUT UINT32 *Voltage
  );

typedef
EFI_STATUS
(EFIAPI *ELISH_PM_VREG_GET_STATUS) (
  IN  UINT32                 PmicDeviceIndex,
  IN  UINT32                 VregId,
  OUT ELISH_PM_VREG_STATUS   *VregStatus
  );

typedef
EFI_STATUS
(EFIAPI *ELISH_PM_VREG_SET_LEVEL_UV) (
  IN UINT32 PmicDeviceIndex,
  IN UINT32 VregId,
  IN UINT32 VoltageInMicroVolt
  );

// struct _EFI_QCOM_PMIC_VREG_PROTOCOL: Revision, then eight function pointers
// in this order.  The unused ones are kept as VOID* so the offsets match.
typedef struct {
  UINT64                      Revision;
  ELISH_PM_VREG_CONTROL       VregControl;
  VOID                        *VregSetLevel;
  ELISH_PM_VREG_GET_LEVEL     VregGetLevel;
  VOID                        *VregSetPwrMode;
  VOID                        *VregMultiphaseCtrl;
  ELISH_PM_VREG_GET_STATUS    VregGetStatus;
  ELISH_PM_VREG_SET_LEVEL_UV  VregSetLevelUv;
} ELISH_PM_VREG_PROTOCOL;

STATIC
VOID
ElishPmicPrintVreg (
  IN CONST CHAR8            *Tag,
  IN ELISH_PM_VREG_PROTOCOL *Vreg
  )
{
  ELISH_PM_VREG_STATUS Status;
  UINT32               Level = 0;
  EFI_STATUS           StateResult;
  EFI_STATUS           LevelResult;

  ZeroMem (&Status, sizeof (Status));
  StateResult = Vreg->VregGetStatus (
                          ELISH_PMIC_INDEX,
                          ELISH_PM_LDO_16_ID,
                          &Status);
  LevelResult = Vreg->VregGetLevel (
                          ELISH_PMIC_INDEX,
                          ELISH_PM_LDO_16_ID,
                          &Level);
  FirmwarePrint (
      L"pmic: %a state=%r level=%r %uuv ok=%u swen=%u pinctl=%u pd=%u mode=%u\n",
      Tag, StateResult, LevelResult, Level, (UINT32)Status.VregOk,
      (UINT32)Status.SwEnable, (UINT32)Status.PinCtrled,
      (UINT32)Status.PullDown, (UINT32)Status.SwMode);
}

STATIC
VOID
ElishPmicLdo16Probe (
  VOID
  )
{
  ELISH_PM_VREG_PROTOCOL *Vreg = NULL;
  EFI_STATUS             Status;

  Status = gBS->LocateProtocol (&mElishPmicVregGuid, NULL, (VOID **)&Vreg);
  if (EFI_ERROR (Status) || (Vreg == NULL)) {
    FirmwarePrint (L"pmic: vreg protocol unavailable %r\n", Status);
    return;
  }

  FirmwarePrint (L"pmic: vreg revision %lx\n", (UINT64)Vreg->Revision);
  ElishPmicPrintVreg ("before", Vreg);

  Status = Vreg->VregSetLevelUv (
                    ELISH_PMIC_INDEX,
                    ELISH_PM_LDO_16_ID,
                    ELISH_PMIC_LDO16_UV);
  FirmwarePrint (L"pmic: set %uuv=%r\n", (UINT32)ELISH_PMIC_LDO16_UV, Status);

  Status = Vreg->VregControl (ELISH_PMIC_INDEX, ELISH_PM_LDO_16_ID, TRUE);
  FirmwarePrint (L"pmic: enable=%r\n", Status);

  ElishPmicPrintVreg ("after", Vreg);
}

#endif /* ELISH_PMIC_H_ */
