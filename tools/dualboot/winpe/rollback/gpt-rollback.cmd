@echo off
cd /d X:\elish
echo ==== elish LUN0 GPT ROLLBACK to the 2026-10-25 backup ====
rawdisk find 61880320
echo [find rc=%errorlevel%]
rawdisk cas auto 61880320 0 new-primary.bin old-primary.bin
echo [primary rc=%errorlevel%]
rawdisk cas auto 61880320 61880315 new-backup.bin old-backup.bin
echo [backup rc=%errorlevel%]
rawdisk cmp auto 61880320 0 old-primary.bin
echo [verify primary rc=%errorlevel%]
rawdisk cmp auto 61880320 61880315 old-backup.bin
echo [verify backup rc=%errorlevel%]
echo ==== end of rollback ====
