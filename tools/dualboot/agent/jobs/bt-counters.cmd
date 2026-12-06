rem Read-only: elishbt counters (BthMini IOCTLs / HCI traffic) of the last
rem boot, plus the BthMini/BTHPORT events as XML (binary data = opcode).
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\ELSH0B10\1\Device Parameters"
reg unload HKLM\ESYS
wevtutil qe "W:\Windows\System32\winevt\Logs\System.evtx" /lf:true /rd:true /c:4 /f:xml /q:"*[System[Provider[@Name='BTHPORT' or @Name='BthMini']]]"
echo step done > con
