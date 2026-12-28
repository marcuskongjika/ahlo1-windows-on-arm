// SPDX-License-Identifier: MPL-2.0
// Watches over the phone's partition table while Windows is installed. Runs in Windows PE, next to install.cmd.
// It only accepts the one disk that matches table_first.bin and table_last.bin, which ahlo.py made for this phone.
// It never switches a disk online or offline: that makes Windows rewrite the table.
//
//   prep look     is the phone's storage there, with exactly this table?
//   prep table    did the table change?        prep fix   put it back
//   prep check W  is drive W the Windows partition?
//   A fifth word, a file name, takes that file as the disk (for tests on a PC)
typedef unsigned int U32;
typedef unsigned long long U64;
typedef unsigned short W16;
typedef unsigned char U8;
#define API __declspec(dllimport)
API W16  *GetCommandLineW (void);
API void  ExitProcess (U32);
API void *GetStdHandle (U32);
API int   WriteFile (void *, const void *, U32, U32 *, void *);
API int   ReadFile (void *, void *, U32, U32 *, void *);
API void *CreateFileW (const W16 *, U32, U32, void *, U32, U32, void *);
API int   CloseHandle (void *);
API int   DeviceIoControl (void *, U32, void *, U32, void *, U32, U32 *, void *);
API int   SetFilePointerEx (void *, long long, long long *, U32);
API int   FlushFileBuffers (void *);
API int   GetFileSizeEx (void *, U64 *);
API U32   GetModuleFileNameW (void *, W16 *, U32);

#define FIRST 17408u     // 34 sectors
#define LAST  16896u     // 33 sectors
#define BAD   ((void *)-1)

static U8  Want1[FIRST], Want2[LAST], Got[FIRST];
static U64 Bytes, WinStart, WinSize;
static W16 *TestFile;

void *memset (void *D, int C, U64 N) { volatile U8 *P = D; while (N--) *P++ = (U8)C; return D; }
void *memcpy (void *D, const void *S, U64 N) { volatile U8 *P = D; const U8 *Q = S; while (N--) *P++ = *Q++; return D; }

static void Say (const char *T)
{
  U32 N = 0, W;
  while (T[N]) N++;
  WriteFile (GetStdHandle ((U32)-11), T, N, &W, 0);
  WriteFile (GetStdHandle ((U32)-11), "\r\n", 2, &W, 0);
}

static void End (const char *T, U32 Code) { Say (T); ExitProcess (Code); }

static int ReadAt (void *F, U64 At, void *To, U32 N)
{
  U32 W = 0;
  return SetFilePointerEx (F, (long long)At, 0, 0) && ReadFile (F, To, N, &W, 0) && W == N;
}

static int WriteAt (void *F, U64 At, const void *From, U32 N)
{
  U32 W = 0;
  return SetFilePointerEx (F, (long long)At, 0, 0) && WriteFile (F, From, N, &W, 0) && W == N;
}

static int Same (const U8 *A, const U8 *B, U32 N) { while (N--) if (*A++ != *B++) return 0; return 1; }

// The two table files lie next to this program
static void Load (const char *Name, U8 *To, U32 N)
{
  static W16 Path[600];
  U32   L = GetModuleFileNameW (0, Path, 500);
  void *F;
  U64   Size = 0;

  while (L && Path[L - 1] != '\\') L--;
  while (*Name) Path[L++] = (U8)*Name++;
  Path[L] = 0;
  F = CreateFileW (Path, 0x80000000u, 1, 0, 3, 0, 0);
  if (F == BAD || !GetFileSizeEx (F, &Size) || Size != N || !ReadAt (F, 0, To, N)) {
    End ("table_first.bin or table_last.bin is missing or has the wrong size", 9);
  }
  CloseHandle (F);
}

static void Prepare (void)
{
  static const W16 Name[] = { 'w', 'i', 'n', 'd', 'o', 'w', 's', 0 };
  int Found = 0;

  Load ("table_first.bin", Want1, FIRST);
  Load ("table_last.bin", Want2, LAST);
  if (*(U64 *)(Want1 + 512) != 0x5452415020494645ull || *(U64 *)(Want2 + LAST - 512) != 0x5452415020494645ull ||
      *(U64 *)(Want1 + 584) != 2 || *(U32 *)(Want1 + 592) != 104 || *(U32 *)(Want1 + 596) != 128) {
    End ("the table files are not a partition table", 9);
  }
  Bytes = (*(U64 *)(Want1 + 512 + 32) + 1) * 512;
  for (int i = 0; i < 104; i++) {
    const U8 *E = Want1 + 1024 + i * 128;
    if (Same (E + 56, (const U8 *)Name, sizeof Name)) {
      WinStart = *(U64 *)(E + 32) * 512;
      WinSize  = (*(U64 *)(E + 40) + 1) * 512 - WinStart;
      Found++;
    }
  }
  if (Found != 1 || WinSize < (40ull << 30)) End ("the table files hold no Windows partition", 9);
}

// The phone's storage, even with a changed table: exact size, and the disk's own id in the first or last header
static int IsPhone (void *F)
{
  U64 Size = 0;
  U32 W    = 0;
  U8 *S    = Got;
  int A, B;

  if (TestFile ? !GetFileSizeEx (F, &Size) : !DeviceIoControl (F, 0x7405C, 0, 0, &Size, 8, &W, 0)) return 0;
  if (Size != Bytes || !ReadAt (F, 0, S, 1024)) return 0;
  A = Same (S + 512 + 56, Want1 + 512 + 56, 16);
  if (!ReadAt (F, Bytes - 512, S, 512)) return 0;
  B = Same (S + 56, Want1 + 512 + 56, 16);
  return A || B;
}

static int Changed (void *F)
{
  int A, B;

  if (!ReadAt (F, 0, Got, FIRST)) return -1;
  A = !Same (Got, Want1, FIRST);
  if (!ReadAt (F, Bytes - LAST, Got, LAST)) return -1;
  B = !Same (Got, Want2, LAST);
  if (A) Say ("the first copy of the partition table CHANGED");
  if (B) Say ("the second copy of the partition table CHANGED");
  if (!A && !B) Say ("partition table: exactly as it should be");
  return A || B;
}

// Opens the phone's storage. Number = which disk it is. Two matches or none end the program
static void *Phone (U32 Access, U32 *Number)
{
  static W16 P[] = { '\\','\\','.','\\','P','h','y','s','i','c','a','l','D','r','i','v','e','0',0 };
  void *F, *Hit = 0;

  for (U32 d = 0; d < (TestFile ? 1u : 10u); d++) {
    P[17] = (W16)('0' + d);
    F = CreateFileW (TestFile ? TestFile : P, Access, 3, 0, 3, 0, 0);
    if (F == BAD) continue;
    if (!IsPhone (F)) { CloseHandle (F); continue; }
    if (Hit) End ("two matching disks, stopping", 3);
    Hit = F;
    *Number = d;
  }
  if (!Hit) End ("the phone's storage was not found, nothing done", 2);
  return Hit;
}

static W16 *Next (W16 *C)
{
  int Quote = 0;
  while (*C && (Quote || *C != ' ')) { if (*C == '"') Quote = !Quote; C++; }
  while (*C == ' ') *C++ = 0;
  return C;
}

void start (void)
{
  W16  *Word = Next (GetCommandLineW ()), *Drive = Next (Word);
  U32   Disk = 0, W;
  void *F;
  int   R;

  TestFile = Next (Drive);
  if (!*TestFile) TestFile = 0;
  Prepare ();
  switch (Word[0]) {
  case 'l':
    F = Phone (0x80000000u, &Disk);
    if (Changed (F)) End ("found the phone's storage, but with another table", 7);
    End ("found the phone's storage", 0);
  case 't':
    End ("", Changed (Phone (0x80000000u, &Disk)) ? 7 : 0);
  case 'f':
    F = Phone (0xC0000000u, &Disk);
    if (Changed (F) == 0) ExitProcess (0);
    R = WriteAt (F, Bytes - LAST, Want2, LAST);
    R = WriteAt (F, 0, Want1, FIRST) && R;
    FlushFileBuffers (F);
    Say (R ? "wrote the table back" : "could not write the table back");
    End ("", Changed (F) ? 7 : 0);
  case 'c': {
    static struct { U32 N, Pad, Disk, Pad2; U64 Start, Size; } E;
    W16 V[] = { '\\','\\','.','\\', Drive[0], ':', 0 };
    CloseHandle (Phone (0x80000000u, &Disk));
    F = CreateFileW (V, 0, 3, 0, 3, 0, 0);
    if (F == BAD) End ("cannot open that drive", 4);
    if (!DeviceIoControl (F, 0x560000, 0, 0, &E, sizeof E, &W, 0)) End ("cannot read where that drive is", 4);
    if (E.N != 1 || E.Disk != Disk || E.Start != WinStart || E.Size != WinSize) {
      End ("THAT DRIVE IS NOT THE WINDOWS PARTITION, stopping", 5);
    }
    End ("drive checked: it is the phone's Windows partition", 0);
  }
  }
  End ("usage: prep look | table | fix | check W", 1);
}
