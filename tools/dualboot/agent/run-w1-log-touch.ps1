# W1 logs: run jobs\w1-log-touch.cmd in WinPE and fetch S:\elish\w1log.txt (KMD log, install log,
# GMU log).  The job output goes to $Out, the picked file to "$Out.w1log.txt".
param([string]$Out = '<ROOT>\outputs\windows-port\w1.txt', [switch]$FromFb)
$r = '<ROOT>'
# D1b-6i: a relative -Out is relative to the caller's location (the FRESH check used .NET's directory).
if (-not [IO.Path]::IsPathRooted($Out)) { $Out = Join-Path (Get-Location).Path $Out }
$tag = 'TAG-' + (Get-Random -Minimum 100000 -Maximum 999999)
$tmp = Join-Path $env:TEMP 'elish-job-tagged.cmd'
$body = "echo ==== $tag ====`r`n" + ((Get-Content -Raw "$r\work\dualboot\agent\jobs\w1-log-touch.cmd") -replace "`r?`n", "`r`n")
[IO.File]::WriteAllText($tmp, $body, [Text.Encoding]::ASCII)
"tag $tag"
Set-Location "$r\work\dualboot\agent"
if ($FromFb) { powershell -NoProfile -ExecutionPolicy Bypass -File .\pe-fast.ps1 -Run $tmp -FromFb }
else { powershell -NoProfile -ExecutionPolicy Bypass -File .\pe-fast.ps1 -Run $tmp }
if ($LASTEXITCODE -ne 0) { exit 1 }
Start-Sleep 45
$U = "$r\outputs\uefi-usb-binding\pe14\boot-elish-pe14-8g.img"
powershell -NoProfile -ExecutionPolicy Bypass -File .\elish-agent.ps1 -Fetch -Uefi $U -Out $Out -Pick w1log.txt -Pick2 gdidump.bin
$text = if (Test-Path $Out) { [IO.File]::ReadAllText($Out) } else { '' }
if ($text.Contains($tag)) { "FRESH: $tag present" } else { "STALE: $tag MISSING" }

