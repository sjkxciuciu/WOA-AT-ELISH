# elish Wi-Fi W2: ask the WLAN service for a fresh scan (WlanScan) on every interface.
$src = @"
using System; using System.Runtime.InteropServices;
public static class ElishWlan {
  [DllImport("wlanapi.dll")] public static extern int WlanOpenHandle(uint v, IntPtr r, out uint nv, out IntPtr h);
  [DllImport("wlanapi.dll")] public static extern int WlanEnumInterfaces(IntPtr h, IntPtr r, out IntPtr list);
  [DllImport("wlanapi.dll")] public static extern int WlanScan(IntPtr h, ref Guid g, IntPtr ssid, IntPtr ie, IntPtr r);
  [DllImport("wlanapi.dll")] public static extern void WlanFreeMemory(IntPtr p);
  [DllImport("wlanapi.dll")] public static extern int WlanCloseHandle(IntPtr h, IntPtr r);
}
"@
Add-Type -TypeDefinition $src
$nv = [uint32]0; $h = [IntPtr]::Zero
$rc = [ElishWlan]::WlanOpenHandle(2, [IntPtr]::Zero, [ref]$nv, [ref]$h)
$list = [IntPtr]::Zero
$rc2 = [ElishWlan]::WlanEnumInterfaces($h, [IntPtr]::Zero, [ref]$list)
$n = [Runtime.InteropServices.Marshal]::ReadInt32($list, 0)
for ($i = 0; $i -lt $n; $i++) {
  # WLAN_INTERFACE_INFO_LIST: 8-byte header; each entry GUID (16) + WCHAR[256] (512) + state (4) = 532
  $p = [IntPtr]($list.ToInt64() + 8 + $i * 532)
  $g = [Runtime.InteropServices.Marshal]::PtrToStructure($p, [type][Guid])
  $s = [ElishWlan]::WlanScan($h, [ref]$g, [IntPtr]::Zero, [IntPtr]::Zero, [IntPtr]::Zero)
  "WlanScan interface $g = $s (open $rc, enum $rc2)"
}
[ElishWlan]::WlanFreeMemory($list)
[void][ElishWlan]::WlanCloseHandle($h, [IntPtr]::Zero)
