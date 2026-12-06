@echo off
cd /d X:\elish
echo ==== elish LUN0 GPT check - READ ONLY, nothing is written ====
rawdisk find 61880320
echo [find rc=%errorlevel%]
rawdisk cmp auto 61880320 0 old-primary.bin
echo [old primary rc=%errorlevel%]
rawdisk cmp auto 61880320 61880315 old-backup.bin
echo [old backup rc=%errorlevel%]
rawdisk cmp auto 61880320 0 new-primary.bin
echo [new primary rc=%errorlevel%]
rawdisk cmp auto 61880320 61880315 new-backup.bin
echo [new backup rc=%errorlevel%]
echo ==== end of check ====
