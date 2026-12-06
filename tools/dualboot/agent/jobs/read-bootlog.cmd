rem Where did the last Windows boot stop?  ntbtlog.txt (bootlog on in BCD).
dir /a W:\Windows\ntbtlog.txt
if exist W:\Windows\ntbtlog.txt type W:\Windows\ntbtlog.txt
dir /a /od W:\Windows\System32\LogFiles\Srt W:\Windows\Minidump
