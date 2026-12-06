// per-device BSP DXEs
!if $(ELISH_USB_NORMAL_BOOT_TEST) == TRUE
INF Platform/RenegadePkg/Drivers/ElishBootModeTest/ElishBootModeTest.inf
INF MdeModulePkg/Universal/Disk/RamDiskDxe/RamDiskDxe.inf
!endif
// Windows kernel errata patcher.
// It hooks gBS->ExitBootServices and, at the moment winload hands over to the
// kernel, patches ntoskrnl.exe so that (a) EL1 reads of ACTLR_EL1 do not raise
// an SError, (b) EL1 writes of ACTLR_EL1 are dropped, (c) the incoherent cache
// configuration workaround is applied, and (d) PSCI_MEMPROTECT does not
// bugcheck because of the QHEE limitation.
//
// Every other Qualcomm platform in this tree packs this driver (see
// Platform/Qualcomm/sm8150/sm8150.fdf), and Silicon/Qualcomm/QcomPkg/
// QcomCommonDsc.inc already builds it, but Platform/Qualcomm/sm8250/sm8250.fdf
// never does "INF" for it -- so on sm8250 the driver was built and then never
// loaded, leaving ntoskrnl.exe unpatched.  That matches the failure mode here:
// Windows reaches the logo, calls ExitBootServices, and then dies silently with
// no bugcheck and no watchdog reset regardless of what the ACPI tables say.
// v116 post-EBS diagnostic: after matching the v114 instruction chain, replace
// the status branch and following path with a terminal probe that calls the
// live context-switch target, paints an orange band, and spins.  This avoids
// relying on UEFI exception vectors after the Windows context switch.
INF Platform/RenegadePkg/Drivers/KernelErrataPatcher/KernelErrataPatcher.inf

FILE DRIVER = 5bd181db-0487-4f1a-ae73-820e165611b3 {
    SECTION DXE_DEPEX = Platform/EFI_Binaries/Drivers/sm8250/ButtonsDxe/ButtonsDxe.depex
    SECTION PE32 = Platform/EFI_Binaries/Drivers/Devices/elish/ButtonsDxe/ButtonsDxe.efi
    SECTION UI = "ButtonsDxe"
}

// ACPI Tables
FILE FREEFORM = 7E374E25-8E01-4FEE-87F2-390C23C606CD {   
  SECTION RAW = Platform/Xiaomi/sm8250/AcpiTables/elish/DSDT.aml
  SECTION RAW = Silicon/Qualcomm/sm8250/AcpiTables/Madt.aml
  SECTION RAW = Silicon/Qualcomm/sm8250/AcpiTables/Facp.aml
  SECTION RAW = Silicon/Qualcomm/sm8250/AcpiTables/Gtdt.aml
  SECTION RAW = Silicon/Qualcomm/sm8250/AcpiTables/bgrt.aml
  // Windows port W3: PCIe0 ECAM (see AcpiTables/elish/Mcfg.dsl, pcie0.asl).
  SECTION RAW = Platform/Xiaomi/sm8250/AcpiTables/elish/Mcfg.aml
  // v161: processor topology (borrowed from sdm845: 1 package, cores UID 0-7,
  // matching MADT). Every NDIS miniport failed with 0xC00000E5 without it.
  SECTION RAW = Platform/Xiaomi/sm8250/AcpiTables/elish/Pptt.aml
  SECTION UI = "AcpiTables"
}



// Mainline device tree blob
FILE FREEFORM = 25462CDA-221F-47DF-AC1D-259CFAA4E326 {
  SECTION RAW = Platform/Xiaomi/sm8250/FdtBlob_compat/elish.dtb
}
