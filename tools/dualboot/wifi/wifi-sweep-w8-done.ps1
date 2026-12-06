# elish Wi-Fi W8 (2026-12-01): one boot, several antenna settings.  Runs as SYSTEM from fix.cmd (elishfix).
# Seen on 2.4 GHz so far: only APs that send OFDM beacons (HP 11g-only, Wi-Fi 7 boxes); never the 1 Mbps
# (DSSS/CCK) beacons of HOME-AP, NEIGHBOR-AP1 2.4, fridge.  CCK is received on one chain, OFDM on both, so a dead
# 2.4 GHz chain path would look like this.  For each setting: write the qcwlan Class key values, restart the
# adapter, scan twice, log the 2.4 GHz raw BSS list.  At the end chainMask2G / gAntennaDiversity / rxChainMask
# are deleted again (driver defaults); the W7 dwell values stay.
$L = 'C:\elish\wifi-w1.log'
function Log($s) { Add-Content -Path $L -Value $s -Encoding utf8 }
"==== W8 sweep start $(Get-Date -Format o) user $([Environment]::UserName)" | Set-Content -Path $L -Encoding utf8
Start-Sleep 45
$cls = 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}'
$key = Get-ChildItem $cls -ErrorAction SilentlyContinue | Where-Object { (Get-ItemProperty $_.PSPath -ErrorAction SilentlyContinue).DriverDesc -like '*QCA639x*' } | Select-Object -First 1
if (-not $key) { Log 'no QCA639x class key'; return }
$kp = $key.PSPath
$dev = Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.FriendlyName -like '*QCA639x*' } | Select-Object -First 1
Log "class key $($key.Name)"
Log "device $($dev.InstanceId) status $($dev.Status)"
$names = 'chainMask2G', 'gAntennaDiversity', 'rxChainMask'
$sets = @(
  @{ tag = 'A base (defaults)' },
  @{ tag = 'B chainMask2G=1'; chainMask2G = 1 },
  @{ tag = 'C chainMask2G=2'; chainMask2G = 2 },
  @{ tag = 'D gAntennaDiversity=1'; gAntennaDiversity = 1 },
  @{ tag = 'E gAntennaDiversity=2'; gAntennaDiversity = 2 },
  @{ tag = 'F gAntennaDiversity=3'; gAntennaDiversity = 3 },
  @{ tag = 'G rxChainMask=1'; rxChainMask = 1 },
  @{ tag = 'H rxChainMask=2'; rxChainMask = 2 }
)
function Restart-Wlan {
  if ($dev) {
    try { Disable-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false -ErrorAction Stop } catch { Log "disable: $_" }
    Start-Sleep 5
    try { Enable-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false -ErrorAction Stop } catch { Log "enable: $_" }
  }
  for ($i = 0; $i -lt 30; $i++) {
    Start-Sleep 2
    if ((netsh wlan show interfaces | Out-String) -match 'WLAN|Wi-Fi') { break }
  }
  Start-Sleep 8
}
foreach ($s in $sets) {
  foreach ($n in $names) {
    if ($s.ContainsKey($n)) { New-ItemProperty -Path $kp -Name $n -PropertyType DWord -Value $s[$n] -Force | Out-Null }
    else { Remove-ItemProperty -Path $kp -Name $n -ErrorAction SilentlyContinue }
  }
  Restart-Wlan
  $st = (Get-PnpDevice -InstanceId $dev.InstanceId -ErrorAction SilentlyContinue).Status
  Log "==== set $($s.tag)  $(Get-Date -Format HH:mm:ss)  device $st"
  $seen = @{}
  for ($r = 1; $r -le 3; $r++) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File C:\elish\wifi\wifi-scan.ps1 | Out-Null
    Start-Sleep 10
    $raw = & powershell -NoProfile -ExecutionPolicy Bypass -File C:\elish\wifi\wifi-bss.ps1 | Out-String
    foreach ($line in ($raw -split "`n")) {
      if ($line -match '^== (.*?)\s+([0-9A-F-]{17}) (-\d+) dBm (\d+) kHz') {
        $k = "$($matches[2]) $([int]$matches[4] / 1000) $($matches[1].Trim())"
        if (-not $seen.ContainsKey($k)) { $seen[$k] = @() }
        $seen[$k] += $matches[3]
      }
    }
  }
  Log "  APs seen in 3 scans: $($seen.Count)"
  foreach ($k in ($seen.Keys | Sort-Object)) { Log "  $k  rssi $($seen[$k] -join ',')" }
}
foreach ($n in $names) { Remove-ItemProperty -Path $kp -Name $n -ErrorAction SilentlyContinue }
Restart-Wlan
Log "==== W8 sweep end $(Get-Date -Format o) (antenna values back to driver defaults)"
