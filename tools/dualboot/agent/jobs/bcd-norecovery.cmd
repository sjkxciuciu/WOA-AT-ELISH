rem After a few failed boots Windows starts in recovery (WinRE), which hangs
rem with no output on this port.  Make it always boot normally.
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} recoveryenabled No
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} bootstatuspolicy IgnoreAllFailures
bcdedit /store S:\EFI\Microsoft\Boot\BCD /deletevalue {default} displaymessageoverride
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {bootmgr} timeout 0
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum {default}
attrib W:\Windows\System32\config\SYSTEM*
attrib S:\EFI\Microsoft\Boot\bootstat.dat
attrib W:\Windows\bootstat.dat
