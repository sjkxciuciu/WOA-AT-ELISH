/*
 * acpiname: print the values of named objects in the firmware's DSDT, to
 * check what the UEFI patched at boot (SOSI, SOID, SIDV...).
 *
 *   acpiname [NAME ...]      default: SOSI SOID SIDV SVMJ SVMI SDFE PLST SIDS
 *
 * Only handles "Name (XXXX, <integer or string>)" (NameOp 0x08 + NameSeg).
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

static void show(const BYTE *aml, UINT len, const char *name)
{
    int found = 0;
    for (UINT i = 0; i + 6 < len; i++) {
        if (aml[i] != 0x08 || memcmp(aml + i + 1, name, 4) != 0)
            continue;
        const BYTE *v = aml + i + 5;
        found++;
        switch (v[0]) {
        case 0x0A: printf("%s = 0x%02X\n", name, v[1]); break;
        case 0x0B: printf("%s = 0x%04X\n", name, *(const UINT16 *)(v + 1)); break;
        case 0x0C: printf("%s = 0x%08X\n", name, *(const UINT32 *)(v + 1)); break;
        case 0x0E: printf("%s = 0x%016llX\n", name, *(const UINT64 *)(v + 1)); break;
        case 0x0D: printf("%s = \"%.40s\"\n", name, (const char *)(v + 1)); break;
        case 0x00: printf("%s = Zero\n", name); break;
        case 0x01: printf("%s = One\n", name); break;
        case 0xFF: printf("%s = Ones\n", name); break;
        default:   printf("%s = (op 0x%02X)\n", name, v[0]); break;
        }
    }
    if (!found) printf("%s not found\n", name);
}

/* acpiname -dump <file.dmp>: bugcheck code and parameters from a kernel
 * dump header (DUMP_HEADER64 "PAGEDU64": code at 0x38, parameters at 0x40). */
static int dumphdr(const char *path)
{
    BYTE h[0x60];
    FILE *f = NULL;
    if (fopen_s(&f, path, "rb") != 0 || !f) { printf("%s: cannot open\n", path); return 4; }
    size_t got = fread(h, 1, sizeof(h), f);
    fclose(f);
    if (got < sizeof(h) || memcmp(h, "PAGEDU64", 8) != 0) { printf("%s: not a DUMP_HEADER64\n", path); return 5; }
    printf("%s: bugcheck 0x%08X (0x%llX, 0x%llX, 0x%llX, 0x%llX)\n", path, *(UINT32 *)(h + 0x38),
        *(UINT64 *)(h + 0x40), *(UINT64 *)(h + 0x48), *(UINT64 *)(h + 0x50), *(UINT64 *)(h + 0x58));
    return 0;
}

int main(int argc, char **argv)
{
    static const char *def[] = { "SOSI", "SOID", "SIDV", "SVMJ", "SVMI", "SDFE", "PLST", "SIDS" };
    UINT need = GetSystemFirmwareTable('ACPI', 'TDSD', NULL, 0);
    BYTE *buf;

    if (argc > 2 && strcmp(argv[1], "-dump") == 0) {
        for (int a = 2; a < argc; a++) dumphdr(argv[a]);
        return 0;
    }
    /* acpiname -table XXXX: the body of firmware table XXXX as UINT32 words
     * (e.g. ELUS, the usbv1 USB host snapshot). */
    if (argc > 2 && strcmp(argv[1], "-table") == 0 && strlen(argv[2]) == 4) {
        DWORD sig = (DWORD)argv[2][0] | ((DWORD)argv[2][1] << 8) | ((DWORD)argv[2][2] << 16) | ((DWORD)argv[2][3] << 24);
        BYTE t[1024];
        UINT got = GetSystemFirmwareTable('ACPI', sig, t, sizeof(t));
        if (got < 36 || got > sizeof(t)) { printf("no %s table (%u)\n", argv[2], got); return 3; }
        printf("%s %u bytes:", argv[2], got);
        for (UINT i = 36; i + 4 <= got; i += 4) printf(" %08X", *(UINT32 *)(t + i));
        printf("\n");
        return 0;
    }

    if (need < 36) { printf("no DSDT (%u)\n", need); return 3; }
    buf = (BYTE *)HeapAlloc(GetProcessHeap(), 0, need);
    if (!buf || GetSystemFirmwareTable('ACPI', 'TDSD', buf, need) != need) { printf("read failed\n"); return 4; }
    printf("DSDT %u bytes, OEM table %.8s rev %u\n", need, (char *)buf + 16, *(UINT32 *)(buf + 24));
    if (argc > 1)
        for (int a = 1; a < argc; a++) show(buf + 36, need - 36, argv[a]);
    else
        for (int a = 0; a < (int)(sizeof(def) / sizeof(def[0])); a++) show(buf + 36, need - 36, def[a]);
    return 0;
}
