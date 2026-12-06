/*
 * elisharg: print the text the PC passed with v170 "fastboot getvar arg:<text>"
 * (ACPI table "ELAR") as cmd "set" lines.  <text> is space separated
 * NAME=value pairs, e.g. "A=128 R=1 C=ES" -> set ARG_A=128 ...
 *
 *   elisharg <env file>      exit 0 = table found, 3 = no table
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    BYTE buf[256];
    UINT got = GetSystemFirmwareTable('ACPI', 'RALE', buf, sizeof(buf));
    char text[80], *tok, *next = NULL;
    FILE *f = NULL;

    if (argc < 2) { printf("usage: elisharg <env file>\n"); return 2; }
    if (got < 36 || got > sizeof(buf)) { printf("no ELAR table (%u)\n", got); return 3; }
    memset(text, 0, sizeof(text));
    memcpy(text, buf + 36, min(got - 36, sizeof(text) - 1));
    printf("arg: %s\n", text);
    if (fopen_s(&f, argv[1], "w") != 0 || !f) { printf("cannot write %s\n", argv[1]); return 4; }
    for (tok = strtok_s(text, " ", &next); tok; tok = strtok_s(NULL, " ", &next)) {
        char *eq = strchr(tok, '=');
        BOOL ok = eq != NULL && eq != tok;
        for (char *p = tok; ok && *p; p++)   /* letters, digits, '=', '_' and '-' only */
            if (!((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') ||
                  *p == '=' || *p == '_' || *p == '-'))
                ok = FALSE;
        if (ok) fprintf(f, "set ARG_%s\n", tok);
    }
    fclose(f);
    return 0;
}
