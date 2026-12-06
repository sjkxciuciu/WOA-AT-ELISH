/*
 * gptsplit: split the elish LUN0 "userdata" partition into userdata + esp +
 * win, for the one-click installer WinPE (any RAM / storage variant).
 *
 *   gptsplit plan  <target> <android GiB> <env file>
 *   gptsplit apply <target> <android GiB> <env file> <backup dir>
 *
 * <target> is \\.\PhysicalDriveN, "auto" (the 4096-byte-sector disk whose GPT
 * has a "userdata" partition) or an image file (4096-byte sectors, tests).
 *
 * userdata must be the last partition, or be followed only by the "esp" and
 * "win" entries an earlier run made (then the layout is redone).  New layout,
 * all 1 MiB aligned:
 *   userdata  same start, <android GiB>
 *   esp       512 MiB, EFI System, unique GUID 4e2e28f4-0b18-4fae-90f0-9c0217581b5c
 *             (the UEFI finds the esp by it)
 *   win       up to the last usable LBA, Basic Data
 * Every other entry is left byte for byte.  Both GPT copies are rewritten with
 * new CRCs; apply first saves the old ones to <backup dir>, then reads the new
 * ones back.  The env file gets ESP_NUM / WIN_NUM (1-based entry numbers, as
 * diskpart counts) and the sizes, as "set NAME=value" lines.
 */
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FILE_SECTOR 4096u
#define LBAS_PER_MIB 256u
#define ESP_LBAS (512u * LBAS_PER_MIB)
#define MIN_GIB 16u

typedef struct {
    HANDLE h;
    DWORD sector;
    ULONGLONG lbas;
    BOOL device;
} DISK;

#pragma pack(push, 1)
typedef struct {
    char Signature[8];
    UINT32 Revision, HeaderSize, HeaderCrc, Reserved;
    UINT64 MyLba, AlternateLba, FirstUsable, LastUsable;
    BYTE DiskGuid[16];
    UINT64 EntriesLba;
    UINT32 NumEntries, EntrySize, EntriesCrc;
} GPT_HEADER;

typedef struct {
    BYTE Type[16];
    BYTE Unique[16];
    UINT64 First, Last, Attributes;
    WCHAR Name[36];
} GPT_ENTRY;
#pragma pack(pop)

/* GUIDs in on-disk (mixed-endian) byte order. */
static const BYTE kEfiType[16] = { 0x28, 0x73, 0x2a, 0xc1, 0x1f, 0xf8, 0xd2, 0x11,
                                   0xba, 0x4b, 0x00, 0xa0, 0xc9, 0x3e, 0xc9, 0x3b };
static const BYTE kBasicType[16] = { 0xa2, 0xa0, 0xd0, 0xeb, 0xe5, 0xb9, 0x33, 0x44,
                                     0x87, 0xc0, 0x68, 0xb6, 0xb7, 0x26, 0x99, 0xc7 };
/* 4e2e28f4-0b18-4fae-90f0-9c0217581b5c */
static const BYTE kEspUnique[16] = { 0xf4, 0x28, 0x2e, 0x4e, 0x18, 0x0b, 0xae, 0x4f,
                                     0x90, 0xf0, 0x9c, 0x02, 0x17, 0x58, 0x1b, 0x5c };
/* 6d2f3a71-5c2e-4b8e-9a44-3e1f0c5a7b10 (fixed, so a rerun gives the same table) */
static const BYTE kWinUnique[16] = { 0x71, 0x3a, 0x2f, 0x6d, 0x2e, 0x5c, 0x8e, 0x4b,
                                     0x9a, 0x44, 0x3e, 0x1f, 0x0c, 0x5a, 0x7b, 0x10 };

static UINT32 Crc32(const void *p, size_t n)
{
    const BYTE *b = (const BYTE *)p;
    UINT32 c = 0xffffffffu;
    while (n--) {
        c ^= *b++;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1)));
    }
    return ~c;
}

static int OpenDisk(const char *path, BOOL write, DISK *d)
{
    d->device = _strnicmp(path, "\\\\.\\", 4) == 0;
    d->h = CreateFileA(path, GENERIC_READ | (write ? GENERIC_WRITE : 0),
                       FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                       d->device ? (FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH) : 0, NULL);
    if (d->h == INVALID_HANDLE_VALUE) return 0;
    if (d->device) {
        DISK_GEOMETRY_EX g;
        DWORD got;
        if (!DeviceIoControl(d->h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, NULL, 0, &g, sizeof(g), &got, NULL)) {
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
    if (!SetFilePointerEx(d->h, off, NULL, FILE_BEGIN)) return 0;
    ok = write ? WriteFile(d->h, buf, bytes, &done, NULL) : ReadFile(d->h, buf, bytes, &done, NULL);
    if (!ok || done != bytes) {
        printf("%s at LBA %llu failed: %lu\n", write ? "write" : "read", lba, GetLastError());
        return 0;
    }
    return 1;
}

static void *Alloc(DWORD bytes)
{
    return VirtualAlloc(NULL, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
}

static int NameIs(const GPT_ENTRY *e, const WCHAR *name)
{
    return _wcsnicmp(e->Name, name, 36) == 0;
}

static int IsUsed(const GPT_ENTRY *e)
{
    static const BYTE zero[16] = { 0 };
    return memcmp(e->Type, zero, 16) != 0;
}

typedef struct {
    DISK d;
    BYTE *prim;        /* LBA 1 .. 1 + entry sectors (header + entries) */
    BYTE *back;        /* backup entries + backup header */
    DWORD entBytes, entSectors, backSectors;
    GPT_HEADER *ph, *bh;
    UINT64 backEntriesLba;
} GPT;

/* Read and check both GPT copies.  Quiet = do not explain a mismatch. */
static int LoadGpt(GPT *g, BOOL quiet)
{
    DWORD s = g->d.sector;
    BYTE *hdr = (BYTE *)Alloc(s);
    GPT_HEADER h;
    UINT32 crc;

    if (s != FILE_SECTOR || !Io(&g->d, FALSE, 1, hdr, s)) return 0;
    memcpy(&h, hdr, sizeof(h));
    if (memcmp(h.Signature, "EFI PART", 8) != 0 || h.EntrySize != sizeof(GPT_ENTRY) ||
        h.NumEntries == 0 || h.NumEntries > 1024 || h.MyLba != 1) {
        if (!quiet) printf("no usable primary GPT\n");
        return 0;
    }
    g->entBytes = h.NumEntries * h.EntrySize;
    g->entSectors = (g->entBytes + s - 1) / s;
    g->prim = (BYTE *)Alloc((1 + g->entSectors) * s);
    if (!Io(&g->d, FALSE, 1, g->prim, (1 + g->entSectors) * s)) return 0;
    g->ph = (GPT_HEADER *)g->prim;
    if (g->ph->EntriesLba != 2 || g->ph->AlternateLba != g->d.lbas - 1) {
        if (!quiet) printf("primary GPT layout unexpected (entries %llu, alt %llu, disk %llu)\n",
                           g->ph->EntriesLba, g->ph->AlternateLba, g->d.lbas);
        return 0;
    }
    crc = g->ph->HeaderCrc;
    g->ph->HeaderCrc = 0;
    if (Crc32(g->ph, g->ph->HeaderSize) != crc ||
        Crc32(g->prim + s, g->entBytes) != g->ph->EntriesCrc) {
        if (!quiet) printf("primary GPT CRC bad\n");
        return 0;
    }
    g->ph->HeaderCrc = crc;
    /* The backup entries start where the backup header says (on elish the
     * entry array is shorter than the space reserved for it). */
    if (!Io(&g->d, FALSE, g->d.lbas - 1, hdr, s)) return 0;
    memcpy(&h, hdr, sizeof(h));
    g->backEntriesLba = h.EntriesLba;
    if (memcmp(h.Signature, "EFI PART", 8) != 0 || h.EntriesLba >= g->d.lbas - 1 ||
        g->d.lbas - 1 - h.EntriesLba > 64) {
        if (!quiet) printf("backup GPT header missing\n");
        return 0;
    }
    g->backSectors = (DWORD)(g->d.lbas - h.EntriesLba);
    g->back = (BYTE *)Alloc(g->backSectors * s);
    if (!Io(&g->d, FALSE, g->backEntriesLba, g->back, g->backSectors * s)) return 0;
    g->bh = (GPT_HEADER *)(g->back + (g->backSectors - 1) * s);
    if (memcmp(g->back, g->prim + s, g->entBytes) != 0) {
        if (!quiet) printf("backup GPT missing or differs from primary\n");
        return 0;
    }
    return 1;
}

static int FindUserdataDisk(GPT *g, char *path, size_t len)
{
    int found = 0;
    for (int i = 0; i < 16; i++) {
        GPT t;
        char p[32];
        memset(&t, 0, sizeof(t));
        sprintf_s(p, sizeof(p), "\\\\.\\PhysicalDrive%d", i);
        if (!OpenDisk(p, FALSE, &t.d)) continue;
        if (LoadGpt(&t, TRUE)) {
            GPT_ENTRY *e = (GPT_ENTRY *)(t.prim + t.d.sector);
            for (UINT32 k = 0; k < t.ph->NumEntries; k++) {
                if (IsUsed(&e[k]) && NameIs(&e[k], L"userdata")) {
                    printf("%s: %llu LBAs, userdata = entry %u\n", p, t.d.lbas, k + 1);
                    strcpy_s(path, len, p);
                    found++;
                }
            }
        }
        CloseHandle(t.d.h);
    }
    if (found != 1) {
        printf("need exactly one disk with userdata, found %d\n", found);
        return 0;
    }
    (void)g;
    return 1;
}

static void Guid(const BYTE *b, char *out)
{
    sprintf_s(out, 40, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
              b[3], b[2], b[1], b[0], b[5], b[4], b[7], b[6], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

static void SetEntry(GPT_ENTRY *e, const BYTE *type, const BYTE *uniq, UINT64 first, UINT64 last, const WCHAR *name)
{
    memset(e, 0, sizeof(*e));
    memcpy(e->Type, type, 16);
    memcpy(e->Unique, uniq, 16);
    e->First = first;
    e->Last = last;
    wcsncpy_s(e->Name, 36, name, _TRUNCATE);
}

static int SaveFile(const char *path, const void *buf, DWORD bytes)
{
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD done = 0;
    BOOL ok = h != INVALID_HANDLE_VALUE && WriteFile(h, buf, bytes, &done, NULL) && done == bytes;
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    return ok;
}

int main(int argc, char **argv)
{
    char path[600], name[700], g1[40];
    GPT g;
    GPT_ENTRY *e, *ent;
    UINT32 n, u = 0xffffffffu, espIx = 0xffffffffu, winIx = 0xffffffffu, k;
    UINT64 ustart, uend, espStart, winStart, last, androidLbas, maxOther = 0;
    unsigned gib;
    BOOL apply;
    DWORD s;
    FILE *env;

    if (argc < 5 || (strcmp(argv[1], "plan") && strcmp(argv[1], "apply")) ||
        (!strcmp(argv[1], "apply") && argc < 6)) {
        printf("usage: gptsplit plan|apply <target> <android GiB> <env file> [backup dir]\n");
        return 2;
    }
    apply = !strcmp(argv[1], "apply");
    gib = (unsigned)strtoul(argv[3], NULL, 10);
    memset(&g, 0, sizeof(g));

    if (!_stricmp(argv[2], "auto")) {
        if (!FindUserdataDisk(&g, path, sizeof(path))) return 3;
    } else {
        strcpy_s(path, sizeof(path), argv[2]);
    }
    if (!OpenDisk(path, apply, &g.d) || !LoadGpt(&g, FALSE)) { printf("cannot use %s\n", path); return 3; }
    s = g.d.sector;
    n = g.ph->NumEntries;
    e = (GPT_ENTRY *)(g.prim + s);
    ent = (GPT_ENTRY *)Alloc(g.entBytes);
    memcpy(ent, e, g.entBytes);

    for (k = 0; k < n; k++) {
        if (!IsUsed(&ent[k])) continue;
        if (NameIs(&ent[k], L"userdata")) u = k;
        else if (NameIs(&ent[k], L"esp")) espIx = k;
        else if (NameIs(&ent[k], L"win")) winIx = k;
        else if (ent[k].Last > maxOther) maxOther = ent[k].Last;
    }
    if (u == 0xffffffffu) { printf("no userdata partition\n"); return 4; }
    ustart = ent[u].First;
    last = g.ph->LastUsable;
    if (maxOther >= ustart) { printf("userdata is not the last partition\n"); return 4; }
    if (gib < MIN_GIB) { printf("android size below %u GiB\n", MIN_GIB); return 5; }

    androidLbas = (UINT64)gib * 1024u * LBAS_PER_MIB;
    uend = ustart + androidLbas - 1;
    espStart = (uend + 1 + LBAS_PER_MIB - 1) / LBAS_PER_MIB * LBAS_PER_MIB;
    uend = espStart - 1;
    winStart = espStart + ESP_LBAS;
    if (winStart + (UINT64)MIN_GIB * 1024u * LBAS_PER_MIB > last) {
        printf("disk too small: Windows would get less than %u GiB\n", MIN_GIB);
        return 5;
    }

    /* New entries: reuse earlier esp/win slots, else the first free ones. */
    for (k = 0; k < n && espIx == 0xffffffffu; k++)
        if (!IsUsed(&ent[k]) && k != winIx) espIx = k;
    for (k = 0; k < n && winIx == 0xffffffffu; k++)
        if (!IsUsed(&ent[k]) && k != espIx) winIx = k;
    if (espIx == 0xffffffffu || winIx == 0xffffffffu) { printf("no free GPT entries\n"); return 4; }

    ent[u].Last = uend;
    SetEntry(&ent[espIx], kEfiType, kEspUnique, espStart, winStart - 1, L"esp");
    SetEntry(&ent[winIx], kBasicType, kWinUnique, winStart, last, L"win");

    printf("disk %s: %llu LBAs x %lu bytes (%.1f GiB)\n", path, g.d.lbas, s, g.d.lbas * (double)s / 1073741824.0);
    printf("userdata  entry %2u  %llu-%llu  %.2f GiB\n", u + 1, ustart, uend, (uend - ustart + 1) / 262144.0);
    Guid(kEspUnique, g1);
    printf("esp       entry %2u  %llu-%llu  512 MiB  %s\n", espIx + 1, espStart, winStart - 1, g1);
    printf("win       entry %2u  %llu-%llu  %.2f GiB\n", winIx + 1, winStart, last, (last - winStart + 1) / 262144.0);

    env = NULL;
    if (fopen_s(&env, argv[4], "w") == 0 && env) {
        fprintf(env, "set ESP_NUM=%u\nset WIN_NUM=%u\nset USERDATA_NUM=%u\n", espIx + 1, winIx + 1, u + 1);
        fprintf(env, "set DISK_LBAS=%llu\nset ESP_OFF=%llu\nset WIN_OFF=%llu\n", g.d.lbas, espStart * s, winStart * s);
        fprintf(env, "set ANDROID_GIB=%u\nset WIN_MIB=%llu\n", gib, (last - winStart + 1) / LBAS_PER_MIB);
        fclose(env);
    } else {
        printf("cannot write %s\n", argv[4]);
        return 6;
    }
    if (!apply) {
        /* plan: exit 0 when the disk already has this layout, 10 when not
         * (later installer rounds must find what round 1 wrote). */
        printf(memcmp(ent, e, g.entBytes) == 0 ? "disk MATCHES this layout\n" : "disk DIFFERS from this layout\n");
        return memcmp(ent, e, g.entBytes) == 0 ? 0 : 10;
    }

    /* Same table already on disk: nothing to write. */
    if (memcmp(ent, e, g.entBytes) == 0) { printf("GPT already has this layout\n"); return 0; }

    sprintf_s(name, sizeof(name), "%s\\gpt-primary-old.bin", argv[5]);
    if (!SaveFile(name, g.prim, (1 + g.entSectors) * s)) { printf("cannot save %s\n", name); return 6; }
    sprintf_s(name, sizeof(name), "%s\\gpt-backup-old.bin", argv[5]);
    if (!SaveFile(name, g.back, g.backSectors * s)) { printf("cannot save %s\n", name); return 6; }

    memcpy(e, ent, g.entBytes);
    memcpy(g.back, ent, g.entBytes);
    g.ph->EntriesCrc = g.bh->EntriesCrc = Crc32(ent, g.entBytes);
    g.ph->HeaderCrc = 0;
    g.ph->HeaderCrc = Crc32(g.ph, g.ph->HeaderSize);
    g.bh->HeaderCrc = 0;
    g.bh->HeaderCrc = Crc32(g.bh, g.bh->HeaderSize);

    /* Backup copy first: if the primary write is cut short, the backup is valid. */
    if (!Io(&g.d, TRUE, g.backEntriesLba, g.back, g.backSectors * s)) return 7;
    if (!Io(&g.d, TRUE, 1, g.prim, (1 + g.entSectors) * s)) return 7;
    {
        GPT v;
        memset(&v, 0, sizeof(v));
        v.d = g.d;
        if (!LoadGpt(&v, FALSE) || memcmp(v.prim + s, ent, g.entBytes) != 0) {
            printf("read back FAILED\n");
            return 8;
        }
    }
    if (g.d.device) DeviceIoControl(g.d.h, IOCTL_DISK_UPDATE_PROPERTIES, NULL, 0, NULL, 0, &s, NULL);
    printf("GPT written and read back OK\n");
    return 0;
}
