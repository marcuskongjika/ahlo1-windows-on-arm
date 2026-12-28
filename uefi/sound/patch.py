# SPDX-License-Identifier: MPL-2.0
# Adds the sound start to a Mu-Silicium checkout that already has the Wi-Fi start (uefi/wifi/patch.py): python3 patch.py snd1-4 PATH
import sys
r=sys.argv[2].rstrip('/')+'/'; L=r+'Silicon/Silicium/SiliciumPkg/Library/BootManagerLib/'; b=L+'BootManager.c'
def one(f,a,c):
    s=open(f,newline='').read(); e='\r\n' if '\r\n' in s else '\n'; a=a.replace('\n',e); c=c.replace('\n',e); assert s.count(a)==1,(f,a,s.count(a)); open(f,'w',newline='').write(s.replace(a,c))
one(b,'#include "AhloWifi.inc"\n','#include "AhloWifi.inc"\n#include "AhloSoundCard.h"\n')
one(b,'  WtHandExit ();\n}','  WtHandExit ();\n  AhloSoundAfterExit ();\n}')
one(b,'  WtHandClear ();\n  gST->ConOut->ClearScreen (gST->ConOut);\n  Print (L"\\n\\n\\n\\nAHLO v31','  WtHandClear ();\n  AhloSoundClear ();\n  gST->ConOut->ClearScreen (gST->ConOut);\n  Print (L"\\n\\n\\n\\nAHLO v31')
one(b,'  AhloWifiForWindows ();\n  Options =','  AhloWifiForWindows ();\n  AhloSoundStart (AhloPartition (AHLO_BOOT_START, AHLO_BOOT_BLOCKS), AhloMemoryType);\n  Options =')
one(L+'BootManagerLib.inf','  KeyCallback.c\n','  KeyCallback.c\n  AhloSoundCard.c\n  glink.c\n  glink.h\n  snd.h\n')
open(L+'AhloSoundBuild.h','w').write('#define AHLO_SOUND_BUILD "%s"\n'%sys.argv[1])
print('sound patched')
