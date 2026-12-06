rem Read-only: what BthPort/BthMini said on the last boot.  Each step is
rem announced on screen (con) so a hang shows where it is.
set L=W:\Windows\System32\winevt\Logs
echo step 1 System log BTHPORT > con
echo ---- System: BTHPORT / BthMini ----
wevtutil qe "%L%\System.evtx" /lf:true /rd:true /c:15 /f:text /q:"*[System[Provider[@Name='BTHPORT' or @Name='BthMini' or @Name='elishbt']]]"
echo step 2 bluetooth logs list > con
echo ---- Bluetooth evtx files ----
dir /a "%L%\*Bluetooth*"
echo step 3 Bthport operational > con
echo ---- BTHPORT operational ----
if exist "%L%\Microsoft-Windows-Bluetooth-BthLEPrepairing%%4Operational.evtx" echo (has BthLEPrepairing)
wevtutil qe "%L%\Microsoft-Windows-Bluetooth-Bthmini%%4Operational.evtx" /lf:true /rd:true /c:15 /f:text
echo step 4 done > con
