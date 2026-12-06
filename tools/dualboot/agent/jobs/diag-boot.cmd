rem Why does Windows hang so early (no events, no qcwlan) since a few boots?
echo ---- esp free space / \elish ----
dir S:\
dir S:\elish
echo ---- BCD default entry ----
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum {default}
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum {bootmgr}
echo ---- turn on boot logging (ntbtlog.txt) for the next Windows boot ----
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} bootlog yes
echo ---- previous ntbtlog tail ----
if exist W:\Windows\ntbtlog.txt type W:\Windows\ntbtlog.txt
echo ---- dumps / bootstat ----
dir W:\Windows\Minidump W:\Windows\MEMORY.DMP W:\Windows\bootstat.dat S:\EFI\Microsoft\Boot\bootstat.dat
echo ---- SYSTEM hive files ----
dir W:\Windows\System32\config\SYSTEM*
echo ---- Windows free space ----
dir W:\ | find "bytes free"
