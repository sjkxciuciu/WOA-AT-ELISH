@echo off
rem elish Wi-Fi W5 (2026-12-01): one-shot, read-only.  The home router HOME-AP (Huawei, 2.4 GHz ch6)
rem is not listed even next to it.  Dump the WLAN service's RAW BSS list with every beacon IE
rem (wifi-bss.ps1, WlanGetNetworkBssList) next to netsh's filtered list, 4 rounds ~25 s apart:
rem raw has DIGI but netsh not = Windows filters it; raw lacks it = driver/firmware drops the beacon.
rem Runs once (wifi-pending.txt 1 -> 0) and then deletes itself from the Startup folder.
set P=0
if exist C:\elish\wifi\wifi-pending.txt set /p P=<C:\elish\wifi\wifi-pending.txt
if not "%P%"=="1" goto :remove
> C:\elish\wifi\wifi-pending.txt echo 0
title elish Wi-Fi check - about 2 minutes, do not close
echo elish: Wi-Fi check, about 2 minutes. Do not close this window.
set L=C:\elish\wifi-w1.log
echo ==== W7 start %date% %time% > %L%
echo ==== qcwlan scan registry (W7) >> %L%
for /f "delims=" %%k in ('reg query "HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}" /s /f "QCA639x" /d ^| findstr /b /i "HKEY"') do reg query "%%k" >> %L% 2>&1
ping -n 31 127.0.0.1 > nul
echo ==== netsh wlan show drivers >> %L%
netsh wlan show drivers >> %L% 2>&1
echo ==== netsh wlan show interfaces >> %L%
netsh wlan show interfaces >> %L% 2>&1
for %%N in (1 2 3 4 5 6) do (
  call echo ==== scan %%N %%time%% >> %L%
  powershell -NoProfile -ExecutionPolicy Bypass -File C:\elish\wifi\wifi-scan.ps1 >> %L% 2>&1
  ping -n 9 127.0.0.1 > nul
  echo ==== netsh networks %%N >> %L%
  netsh wlan show networks mode=bssid >> %L% 2>&1
  echo ==== raw bss %%N >> %L%
  powershell -NoProfile -ExecutionPolicy Bypass -File C:\elish\wifi\wifi-bss.ps1 >> %L% 2>&1
  ping -n 16 127.0.0.1 > nul
)
echo ==== end %date% %time% >> %L%
if exist C:\elish\elus.log type C:\elish\elus.log >> %L%
> C:\elish\wifi\wifi-done.txt echo 1
echo done.
:remove
del /f /q "%ProgramData%\Microsoft\Windows\Start Menu\Programs\StartUp\elish-wifi-w1.cmd" > nul 2>&1
