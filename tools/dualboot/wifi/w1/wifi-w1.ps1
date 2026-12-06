# elish Wi-Fi W1: adapter facts, advanced driver properties, gateway ping, a timed 10 MB download.
$ErrorActionPreference = 'Continue'
Get-NetAdapter | Format-Table -AutoSize Name, InterfaceDescription, Status, LinkSpeed, MacAddress | Out-String -Width 200
$w = Get-NetAdapter | Where-Object { $_.InterfaceDescription -match 'QCA|Qualcomm|Wireless|Wi-?Fi' } | Select-Object -First 1
if ($w) {
  "--- advanced properties of $($w.InterfaceDescription)"
  Get-NetAdapterAdvancedProperty -Name $w.Name -AllProperties | Format-Table -AutoSize DisplayName, DisplayValue, RegistryKeyword, RegistryValue | Out-String -Width 220
  "--- power management"
  Get-NetAdapterPowerManagement -Name $w.Name | Format-List | Out-String -Width 200
  "--- IP / gateway"
  $ip = Get-NetIPConfiguration -InterfaceAlias $w.Name
  $ip | Format-List | Out-String -Width 200
  $gw = $ip.IPv4DefaultGateway.NextHop
  if ($gw) { "--- ping gateway $gw"; ping -n 10 $gw }
  "--- ping 1.1.1.1"; ping -n 5 1.1.1.1
}
"--- timed download (10 MB, speed.cloudflare.com)"
try {
  $sw = [Diagnostics.Stopwatch]::StartNew()
  $wc = New-Object Net.WebClient
  $b = $wc.DownloadData('https://speed.cloudflare.com/__down?bytes=10000000')
  $sw.Stop()
  "{0} bytes in {1:N1} s = {2:N0} KB/s" -f $b.Length, $sw.Elapsed.TotalSeconds, ($b.Length / 1024 / $sw.Elapsed.TotalSeconds)
} catch { "download failed: $($_.Exception.Message)" }