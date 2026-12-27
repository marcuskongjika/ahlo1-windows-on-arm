# SPDX-License-Identifier: MPL-2.0
# Adds the Wi-Fi start to a Mu-Silicium checkout that already has uefi/ and bootmanager.patch: python3 patch.py win1-1 PATH
import sys
r=sys.argv[2].rstrip('/')+'/'; b=r+'Silicon/Silicium/SiliciumPkg/Library/BootManagerLib/BootManager.c'; m=r+'Platforms/Ahlo/cavPkg/Library/MemoryMapLib/MemoryMapLib.c'
def one(f,a,c):
    s=open(f,newline='').read(); e='\r\n' if '\r\n' in s else '\n'; a=a.replace('\n',e); c=c.replace('\n',e); assert s.count(a)==1,(f,a,s.count(a)); open(f,'w',newline='').write(s.replace(a,c))
one(b,'VOID\nEFIAPI\nPlatformBootManagerBeforeConsole ()','''// After the real exit, called from AhloExitBootServices
STATIC VOID
AhloWifiAfterExit (VOID)
{
  WtHandExit ();
}

VOID
EFIAPI
PlatformBootManagerBeforeConsole ()''')
# everything of the Wi-Fi goes in front of the exit hook's user AhloPrepare; the hook itself sits higher up
one(b,'STATIC EFI_STATUS\nEFIAPI\nAhloExitBootServices (IN EFI_HANDLE Image, IN UINTN MapKey)','STATIC VOID AhloWifiAfterExit (VOID);\n\nSTATIC EFI_STATUS\nEFIAPI\nAhloExitBootServices (IN EFI_HANDLE Image, IN UINTN MapKey)')
s=open(b,newline='').read(); i=s.index('AhloSquare (6, '); j=s.index('return Status;',i); s=s[:j]+'if (!EFI_ERROR (Status)) {'+('\r\n' if '\r\n' in s else '\n')+'    AhloWifiAfterExit ();'+('\r\n' if '\r\n' in s else '\n')+'  }'+('\r\n' if '\r\n' in s else '\n')+'  '+s[j:]; open(b,'w',newline='').write(s)
i=open(b,newline='').read(); k=i.index('AhloPrepare ()'); 
import re
e='\r\n' if '\r\n' in i else '\n'
k=i.rindex('STATIC VOID',0,k); i=i[:k]+'#define WT_BUILD "%s"'%sys.argv[1]+e+'#include "AhloWifi.inc"'+e+e+i[k:]; open(b,'w',newline='').write(i)
one(b,'  gST->ConOut->ClearScreen (gST->ConOut);\n  Print (L"\\n\\n\\n\\nAHLO v31','  WtHandClear ();\n  gST->ConOut->ClearScreen (gST->ConOut);\n  Print (L"\\n\\n\\n\\nAHLO v31')
one(b,'  EfiBootManagerConnectAll ();\n  Options = EfiBootManagerGetLoadOptions','  EfiBootManagerConnectAll ();\n  AhloWifiForWindows ();\n  Options = EfiBootManagerGetLoadOptions')
one(b,'#include <Library/PcdLib.h>\n','#pragma clang diagnostic ignored "-Wunused-function"\n#include <Library/PcdLib.h>\n')
one(b.replace('BootManager.c','BootManagerLib.inf'),'  KeyCallback.c\n','  KeyCallback.c\n  ipc.c\n  wlfw.c\n  ipc.h\n  hand.h\n')
a='  {"WLAN MSA",          0x82A00000, 0x00300000, AddMem, MEM_RES, UNCACHEABLE, Reserv, UNCACHED_UNBUFFERED_XN},'
one(m,a,a+'\n  {"WLAN Pool",         0x83A00000, 0x01100000, AddMem, MEM_RES, UNCACHEABLE, Reserv, UNCACHED_UNBUFFERED_XN},')
print('patched')
