// SPDX-License-Identifier: BSD-2-Clause-Patent
// Bounded diagnostic walker, not a general-purpose FDT library.
STATIC BOOLEAN ElishName(CONST UINT8 *P, UINTN N, CONST CHAR8 *Name)
{
  UINTN I;
  for (I = 0; I < N; I++) {
    if (Name[I] == 0 || P[I] != (UINT8)Name[I]) return FALSE;
  }
  return Name[N] == 0;
}
STATIC BOOLEAN ElishFindInitrd(CONST UINT8 *Fdt, UINTN Bytes,
  UINT64 *Start, UINT64 *End, UINT32 *Found)
{
  UINTN P, Limit, Strings, StringSize, Depth = 0, Chosen = 0, N, I;
  UINT32 Total, Token, Len, NameOffset, Bit;
  UINT64 Value;
  BOOLEAN Root = FALSE, Closed = FALSE, SeenChosen = FALSE;
  *Found = 0; *Start = 0; *End = 0;
  if (Bytes < 40 || Bytes > SIZE_2MB || ElishBe32(Fdt) != 0xd00dfeed) return FALSE;
  Total = ElishBe32(Fdt + 4);
  if (Total < 40 || Total > Bytes || ElishBe32(Fdt + 20) != 17 ||
      ElishBe32(Fdt + 24) > 17) return FALSE;
  P = ElishBe32(Fdt + 8); Limit = ElishBe32(Fdt + 36);
  Strings = ElishBe32(Fdt + 12); StringSize = ElishBe32(Fdt + 32);
  if (P < 40 || (P & 3) != 0 || P > Total || Limit > Total - P ||
      Strings < 40 || Strings > Total || StringSize > Total - Strings) return FALSE;
  Limit += P;
  if (P < Strings + StringSize && Strings < Limit) return FALSE;
  while (P <= Limit && Limit - P >= 4) {
    Token = ElishBe32(Fdt + P); P += 4;
    if (Token == 1) {
      if (Closed || Depth >= 64) return FALSE;
      for (N = 0; N < Limit - P && Fdt[P + N] != 0; N++);
      if (N == Limit - P) return FALSE;
      if (Depth == 0) { if (Root || N != 0) return FALSE; Root = TRUE; }
      if (Depth == 1 && ElishName(Fdt + P, N, "chosen")) {
        if (SeenChosen) return FALSE;
        SeenChosen = TRUE; Chosen = 2;
      }
      P = (P + N + 4) & ~(UINTN)3; Depth++;
      if (P > Limit) return FALSE;
    } else if (Token == 2) {
      if (Depth == 0) return FALSE;
      if (Depth == Chosen) Chosen = 0;
      Depth--; if (Depth == 0) Closed = TRUE;
    } else if (Token == 3) {
      if (Depth == 0 || Limit - P < 8) return FALSE;
      Len = ElishBe32(Fdt + P); NameOffset = ElishBe32(Fdt + P + 4); P += 8;
      if (Len > Limit - P || NameOffset >= StringSize) return FALSE;
      for (N = 0; N < StringSize - NameOffset && Fdt[Strings + NameOffset + N] != 0; N++);
      if (N == StringSize - NameOffset) return FALSE;
      Bit = 0;
      if (Chosen != 0 && Depth == Chosen) {
        if (ElishName(Fdt + Strings + NameOffset, N, "linux,initrd-start")) Bit = 1;
        if (ElishName(Fdt + Strings + NameOffset, N, "linux,initrd-end")) Bit = 2;
      }
      if (Bit != 0) {
        if ((Len != 4 && Len != 8) || (*Found & Bit) != 0) return FALSE;
        Value = 0;
        for (I = 0; I < Len; I++) Value = (Value << 8) | Fdt[P + I];
        if (Bit == 1) *Start = Value; else *End = Value;
        *Found |= Bit;
      }
      P = (P + Len + 3) & ~(UINTN)3;
      if (P > Limit) return FALSE;
    } else if (Token == 9) {
      return Root && Closed && Depth == 0;
    } else if (Token != 4) return FALSE;
  }
  return FALSE;
}
