# usbv5-off (2026-12-01): read the UEFI's ACPI table ELUS (USB host prep + SMMU SID 0 bypass results,
# written at ExitBootServices) and append it to C:\elish\wifi-w1.log.  Read only.
$L = 'C:\elish\elus.log'
Remove-Item $L -ErrorAction SilentlyContinue
Add-Type -TypeDefinition @"
using System; using System.Runtime.InteropServices;
public static class Fw {
  [DllImport("kernel32.dll")] public static extern uint GetSystemFirmwareTable(uint p, uint id, byte[] b, uint n);
}
"@
$names = 'GdscBefore','Gdsc','ClkOff','SnpsId','GctlBefore','Gctl','Phy2Cfg','Pipe3Ctl','QsGeneral','XhciCap',
  'XhciParams1','Runs','GevntSiz','GevntCount','GevntCountAfter','SoftResetUs','SmmuMode','SmmuIdx','SmmuCb',
  'SmmuSmr','SmmuS2cr','SmmuCbar','SmmuOldSmr0','SsdtStatus'
$out = @("==== ELUS $(Get-Date -Format o)")
$id = [BitConverter]::ToUInt32([Text.Encoding]::ASCII.GetBytes('ELUS'), 0)
$n = [Fw]::GetSystemFirmwareTable(0x41435049, $id, $null, 0)
if ($n -eq 0) { $out += "ELUS not found (err $([Runtime.InteropServices.Marshal]::GetLastWin32Error()))" }
else {
  $b = New-Object byte[] $n
  [void][Fw]::GetSystemFirmwareTable(0x41435049, $id, $b, $n)
  $out += "ELUS $n bytes, oem table id $([Text.Encoding]::ASCII.GetString($b, 16, 8))"
  for ($i = 0; 36 + 4 * $i + 4 -le $n; $i++) {
    $nm = if ($i -lt $names.Count) { $names[$i] } else { "w$i" }
    $out += ('{0,-16} {1:X8}' -f $nm, [BitConverter]::ToUInt32($b, 36 + 4 * $i))
  }
}
$out += "==== USB devices"
$out += (Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -match 'PNP0D10|USBH|URS|USB\\ROOT' } |
  ForEach-Object { "$($_.Status) $($_.InstanceId) $($_.FriendlyName)" })
Add-Content -Path $L -Value $out -Encoding utf8
