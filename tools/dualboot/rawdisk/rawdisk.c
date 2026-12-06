/*
 * rawdisk: read / compare-and-write whole sectors on a disk, for the elish
 * WinPE ramdisk (no keyboard: driven by startnet scripts).
 *
 *   rawdisk find   <total LBAs>                         print \\.\PhysicalDriveN with that size
 *   rawdisk info   <target>
 *   rawdisk read   <target> <lba> <count> <out file>
 *   rawdisk cmp    <target> <total LBAs> <lba> <file>     exit 0 if equal, 7 if not
 *   rawdisk sha256 <file> [<expected hex>]               exit 0 if equal, 7 if not
 *   rawdisk bugcheck <dump file>                         stop code from a PAGEDU64 dump
 *   rawdisk cas    <target> <total LBAs> <lba> <expected file> <new file>
 *
 * <target> is \\.\PhysicalDriveN, "auto" (the single disk whose size is
 * <total LBAs>; cmp and cas) or a plain image file (4096-byte sectors), which is
 * how the tool is tested off the device.
 *
 * cas writes <new file> at <lba> only when the disk has exactly <total LBAs>
 * sectors and the current sectors there equal <expected file>; it then reads
 * them back and compares with <new file>.  If the sectors already equal
 * <new file> it reports that and writes nothing.  Exit code 0 = done or
 * already done, anything else = nothing written or verification failed.
 */
#include <windows.h>
#include <winioctl.h>
#include <bcrypt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FILE_SECTOR 4096u

typedef struct {
    HANDLE h;
    DWORD sector;
    ULONGLONG lbas;
    BOOL device;
} DISK;

static int OpenDisk(const char *path, BOOL write, DISK *d)
{
    d->device = _strnicmp(path, "\\\\.\\", 4) == 0;
    d->h = CreateFileA(path, GENERIC_READ | (write ? GENERIC_WRITE : 0),
                       FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                       d->device ? (FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH) : 0, NULL);
    if (d->h == INVALID_HANDLE_VALUE) {
        printf("open %s failed: %lu\n", path, GetLastError());
        return 0;
    }
    if (d->device) {
        DISK_GEOMETRY_EX g;
        DWORD got;
        if (!DeviceIoControl(d->h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, NULL, 0, &g, sizeof(g), &got, NULL)) {
            printf("geometry %s failed: %lu\n", path, GetLastError());
            CloseHandle(d->h);
            return 0;
        }
        d->sector = g.Geometry.BytesPerSector;
        d->lbas = (ULONGLONG)g.DiskSize.QuadPart / d->sector;
    } else {
        LARGE_INTEGER size;
        GetFileSizeEx(d->h, &size);
        d->sector = FILE_SECTOR;
        d->lbas = (ULONGLONG)size.QuadPart / FILE_SECTOR;
    }
    return 1;
}

static int Io(DISK *d, BOOL write, ULONGLONG lba, void *buf, DWORD bytes)
{
    LARGE_INTEGER off;
    DWORD done = 0;
    BOOL ok;
    off.QuadPart = (LONGLONG)(lba * d->sector);
    if (!SetFilePointerEx(d->h, off, NULL, FILE_BEGIN))
        return 0;
    ok = write ? WriteFile(d->h, buf, bytes, &done, NULL) : ReadFile(d->h, buf, bytes, &done, NULL);
    if (!ok || done != bytes) {
        printf("%s at LBA %llu failed: %lu (%lu of %lu bytes)\n", write ? "write" : "read",
               lba, GetLastError(), done, bytes);
        return 0;
    }
    return 1;
}

/* Sector-aligned buffer (required with FILE_FLAG_NO_BUFFERING). */
static void *Alloc(DWORD bytes)
{
    return VirtualAlloc(NULL, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
}

static void *LoadFile(const char *path, DWORD *bytes)
{
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    LARGE_INTEGER size;
    void *buf;
    DWORD got = 0;
    if (h == INVALID_HANDLE_VALUE || !GetFileSizeEx(h, &size) || size.QuadPart > 64 * 1024 * 1024) {
        printf("cannot read %s\n", path);
        return NULL;
    }
    *bytes = (DWORD)size.QuadPart;
    buf = Alloc(*bytes ? *bytes : 1);
    if (!ReadFile(h, buf, *bytes, &got, NULL) || got != *bytes) {
        printf("cannot read %s\n", path);
        buf = NULL;
    }
    CloseHandle(h);
    return buf;
}

static int Find(ULONGLONG want, char *out, size_t outlen)
{
    int found = 0;
    for (int i = 0; i < 32; i++) {
        char path[32];
        DISK d;
        HANDLE probe;
        sprintf_s(path, sizeof(path), "\\\\.\\PhysicalDrive%d", i);
        probe = CreateFileA(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (probe == INVALID_HANDLE_VALUE)
            continue;
        CloseHandle(probe);
        if (!OpenDisk(path, FALSE, &d))
            continue;
        printf("%s: %lu-byte sectors, %llu LBAs%s\n", path, d.sector, d.lbas,
               d.lbas == want ? "  <== match" : "");
        if (d.lbas == want) {
            found++;
            strcpy_s(out, outlen, path);
        }
        CloseHandle(d.h);
    }
    if (found != 1)
        printf("expected exactly one disk with %llu LBAs, found %d\n", want, found);
    return found == 1;
}

static int Cas(const char *target, ULONGLONG total, ULONGLONG lba, const char *oldf, const char *newf)
{
    char path[MAX_PATH];
    DWORD oldn, newn;
    void *oldb = LoadFile(oldf, &oldn), *newb = LoadFile(newf, &newn), *cur;
    DISK d;
    if (!oldb || !newb)
        return 2;
    if (oldn != newn) {
        printf("expected/new sizes differ\n");
        return 2;
    }
    if (_stricmp(target, "auto") == 0) {
        if (!Find(total, path, sizeof(path)))
            return 3;
    } else {
        strcpy_s(path, sizeof(path), target);
    }
    if (!OpenDisk(path, TRUE, &d))
        return 4;
    printf("%s: %lu-byte sectors, %llu LBAs\n", path, d.sector, d.lbas);
    if (d.lbas != total || oldn % d.sector || lba + oldn / d.sector > d.lbas) {
        printf("size check failed: want %llu LBAs, region LBA %llu + %lu bytes\n", total, lba, oldn);
        return 5;
    }
    cur = Alloc(oldn);
    if (!Io(&d, FALSE, lba, cur, oldn))
        return 6;
    if (memcmp(cur, newb, newn) == 0) {
        printf("LBA %llu..%llu already equals %s, nothing written\n", lba, lba + oldn / d.sector - 1, newf);
        return 0;
    }
    if (memcmp(cur, oldb, oldn) != 0) {
        printf("LBA %llu..%llu does not equal %s, nothing written\n", lba, lba + oldn / d.sector - 1, oldf);
        return 7;
    }
    if (!Io(&d, TRUE, lba, newb, newn) || !FlushFileBuffers(d.h)) {
        printf("WRITE FAILED\n");
        return 8;
    }
    memset(cur, 0, newn);
    if (!Io(&d, FALSE, lba, cur, newn) || memcmp(cur, newb, newn) != 0) {
        printf("READ-BACK MISMATCH\n");
        return 9;
    }
    if (d.device) {
        DWORD got;
        DeviceIoControl(d.h, IOCTL_DISK_UPDATE_PROPERTIES, NULL, 0, NULL, 0, &got, NULL);
    }
    printf("wrote %s to LBA %llu..%llu, read back OK\n", newf, lba, lba + newn / d.sector - 1);
    CloseHandle(d.h);
    return 0;
}

/* SHA-256 of a file via CNG; with <expected> (64 hex digits) exit 0 on match, 7 on mismatch. */
static int Sha256File(const char *file, const char *expected)
{
    BCRYPT_ALG_HANDLE alg;
    BCRYPT_HASH_HANDLE hash;
    UCHAR digest[32];
    char hex[65];
    DWORD got;
    HANDLE h = CreateFileA(file, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    UCHAR *buf = Alloc(4 * 1024 * 1024);
    if (h == INVALID_HANDLE_VALUE) {
        printf("cannot open %s: %lu\n", file, GetLastError());
        return 2;
    }
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) != 0 ||
        BCryptCreateHash(alg, &hash, NULL, 0, NULL, 0, 0) != 0)
        return 2;
    while (ReadFile(h, buf, 4 * 1024 * 1024, &got, NULL) && got)
        BCryptHashData(hash, buf, got, 0);
    BCryptFinishHash(hash, digest, sizeof(digest), 0);
    CloseHandle(h);
    for (int i = 0; i < 32; i++)
        sprintf_s(hex + 2 * i, 3, "%02x", digest[i]);
    if (!expected) {
        printf("%s  %s\n", hex, file);
        return 0;
    }
    printf("%s  %s  %s\n", hex, file, _stricmp(hex, expected) == 0 ? "OK" : "MISMATCH");
    return _stricmp(hex, expected) == 0 ? 0 : 7;
}

/* Bugcheck code and parameters from a 64-bit kernel dump header ("PAGEDU64"). */
static int Bugcheck(const char *file)
{
    unsigned char h[0x60];
    DWORD got = 0;
    HANDLE f = CreateFileA(file, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE || !ReadFile(f, h, sizeof(h), &got, NULL) || got != sizeof(h)) {
        printf("cannot read %s\n", file);
        return 2;
    }
    CloseHandle(f);
    if (memcmp(h, "PAGEDU64", 8) != 0) {
        printf("%s: not a PAGEDU64 dump (%.8s)\n", file, (char *)h);
        return 7;
    }
    printf("%s: BugCheck 0x%08lX (0x%llX, 0x%llX, 0x%llX, 0x%llX)\n", file,
           *(DWORD *)(h + 0x38), *(ULONGLONG *)(h + 0x40), *(ULONGLONG *)(h + 0x48),
           *(ULONGLONG *)(h + 0x50), *(ULONGLONG *)(h + 0x58));
    return 0;
}

int main(int argc, char **argv)
{
    char path[MAX_PATH];
    DISK d;
    if (argc == 3 && _stricmp(argv[1], "bugcheck") == 0)
        return Bugcheck(argv[2]);
    if ((argc == 3 || argc == 4) && _stricmp(argv[1], "sha256") == 0)
        return Sha256File(argv[2], argc == 4 ? argv[3] : NULL);
    if (argc == 3 && _stricmp(argv[1], "find") == 0)
        return Find(_strtoui64(argv[2], NULL, 10), path, sizeof(path)) ? 0 : 3;
    if (argc == 3 && _stricmp(argv[1], "info") == 0) {
        if (!OpenDisk(argv[2], FALSE, &d))
            return 4;
        printf("%s: %lu-byte sectors, %llu LBAs\n", argv[2], d.sector, d.lbas);
        return 0;
    }
    if (argc == 6 && _stricmp(argv[1], "read") == 0) {
        ULONGLONG lba = _strtoui64(argv[3], NULL, 10);
        DWORD count = strtoul(argv[4], NULL, 10), bytes;
        void *buf;
        HANDLE out;
        DWORD put;
        if (!OpenDisk(argv[2], FALSE, &d) || count == 0 || lba + count > d.lbas)
            return 4;
        bytes = count * d.sector;
        buf = Alloc(bytes);
        if (!Io(&d, FALSE, lba, buf, bytes))
            return 6;
        out = CreateFileA(argv[5], GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
        if (out == INVALID_HANDLE_VALUE || !WriteFile(out, buf, bytes, &put, NULL) || put != bytes) {
            printf("cannot write %s\n", argv[5]);
            return 2;
        }
        CloseHandle(out);
        printf("read LBA %llu..%llu (%lu bytes) to %s\n", lba, lba + count - 1, bytes, argv[5]);
        return 0;
    }
    if (argc == 6 && _stricmp(argv[1], "cmp") == 0) {
        DWORD n;
        void *want = LoadFile(argv[5], &n), *cur;
        ULONGLONG total = _strtoui64(argv[3], NULL, 10), lba = _strtoui64(argv[4], NULL, 10);
        if (!want)
            return 2;
        if (_stricmp(argv[2], "auto") == 0) {
            if (!Find(total, path, sizeof(path)))
                return 3;
        } else {
            strcpy_s(path, sizeof(path), argv[2]);
        }
        if (!OpenDisk(path, FALSE, &d))
            return 4;
        if (d.lbas != total || n % d.sector || lba + n / d.sector > d.lbas) {
            printf("size check failed\n");
            return 5;
        }
        cur = Alloc(n);
        if (!Io(&d, FALSE, lba, cur, n))
            return 6;
        printf("%s LBA %llu..%llu %s %s\n", path, lba, lba + n / d.sector - 1,
               memcmp(cur, want, n) == 0 ? "EQUALS" : "DIFFERS FROM", argv[5]);
        return memcmp(cur, want, n) == 0 ? 0 : 7;
    }
    if (argc == 7 && _stricmp(argv[1], "cas") == 0)
        return Cas(argv[2], _strtoui64(argv[3], NULL, 10), _strtoui64(argv[4], NULL, 10), argv[5], argv[6]);
    printf("usage:\n  rawdisk find <total LBAs>\n  rawdisk info <target>\n"
           "  rawdisk read <target> <lba> <count> <out file>\n"
           "  rawdisk cmp <target|auto> <total LBAs> <lba> <file>\n"
           "  rawdisk cas <target|auto> <total LBAs> <lba> <expected file> <new file>\n");
    return 1;
}
