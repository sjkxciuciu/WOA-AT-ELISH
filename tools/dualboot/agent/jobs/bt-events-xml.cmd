rem Read-only: BthMini/BTHPORT events as XML (the binary data carries the
rem opcode / status that timed out), newest 6.
wevtutil qe "W:\Windows\System32\winevt\Logs\System.evtx" /lf:true /rd:true /c:6 /f:xml /q:"*[System[Provider[@Name='BTHPORT' or @Name='BthMini']]]"
echo step done > con
