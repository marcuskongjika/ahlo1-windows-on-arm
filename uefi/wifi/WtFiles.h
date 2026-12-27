// SPDX-License-Identifier: MPL-2.0
typedef struct { CONST CHAR8 *Name; UINT32 Size; UINT64 Sum; UINT8 *Data; } WT_FILE;
// Made by the PC from the phone's own firmware backup: names, sizes, FNV-1a sums. 0 = header, 1 to 8 = segments, then the board files
STATIC WT_FILE mWtFile[] = {
  { "wpss.mdt", 4684, 0xA7A761F592004858ULL, NULL },
  { "wpss.b01", 6440, 0x182ED80EF00CED70ULL, NULL },
  { "wpss.b02", 461433, 0x5D6398D4BE87BE8BULL, NULL },
  { "wpss.b03", 1104, 0xB69C6BD8302F818BULL, NULL },
  { "wpss.b04", 256, 0x49A6CF8B6B6D0530ULL, NULL },
  { "wpss.b05", 4096, 0xDA12DAEFA74BFA45ULL, NULL },
  { "wpss.b06", 4715708, 0xF5BB37F49CDE7A91ULL, NULL },
  { "wpss.b07", 259448, 0xDFBABFBC9D7B6437ULL, NULL },
  { "wpss.b08", 726190, 0x61AF1B0BA0455F66ULL, NULL },
  { "bdwlan.bin", 26328, 0xFDE72E54052A89EFULL, NULL },
  { "bdwlans.bin", 26328, 0x3A65925FECB27EF3ULL, NULL },
  { "bdwlant.bin", 26328, 0xCC71F6E3B3CE19AFULL, NULL },
  { "bdwlanu.bin", 26328, 0xAF083F70D198F14BULL, NULL },
};
