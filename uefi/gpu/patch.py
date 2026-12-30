# SPDX-License-Identifier: MPL-2.0
# Adds the GPU start to a Mu-Silicium checkout that already has Wi-Fi and sound: python3 patch.py gpu2-2 PATH [test]
# "test" makes an image that starts everything, runs the Windows driver's core on the GPU, saves a log and restarts to Android.
import os,sys
r=sys.argv[2].rstrip('/')+'/'; L=r+'Silicon/Silicium/SiliciumPkg/Library/BootManagerLib/'; b=L+'BootManager.c'; m=r+'Platforms/Ahlo/cavPkg/Library/MemoryMapLib/MemoryMapLib.c'
test=sys.argv[3:]==['test']; here=os.path.dirname(os.path.abspath(__file__))
def one(f,a,c):
    s=open(f,newline='').read(); e='\r\n' if '\r\n' in s else '\n'; a=a.replace('\n',e); c=c.replace('\r\n','\n').replace('\n',e); assert s.count(a)==1,(f,a,s.count(a)); open(f,'w',newline='').write(s.replace(a,c))
one(b,'#include "AhloSoundCard.h"\n','#include "AhloSoundCard.h"\n#include "AhloGpuCard.h"\n'+(open(here+'/AhloGpuTest.inc').read() if test else ''))
one(b,'  AhloSoundAfterExit ();\n}','  AhloSoundAfterExit ();\n  AhloGpuAfterExit ();\n}')
one(b,'  WtHandClear ();\n  AhloSoundClear ();\n  gST->ConOut->ClearScreen (gST->ConOut);\n  Print (L"\\n\\n\\n\\nAHLO v31','  WtHandClear ();\n  AhloSoundClear ();\n  AhloGpuClear ();\n  gST->ConOut->ClearScreen (gST->ConOut);\n  Print (L"\\n\\n\\n\\nAHLO v31')
a='  AhloSoundStart (AhloPartition (AHLO_BOOT_START, AHLO_BOOT_BLOCKS), AhloMemoryType);\n  Options ='
one(b,a,a.replace('  Options =','  AhloGpuStart (AhloPartition (AHLO_BOOT_START, AHLO_BOOT_BLOCKS), AhloMemoryType);\n  Options ='))
if test: one(b,'  AhloPrepare ();\n  if (!mMenu) {','  AhloAllTest ();\n  AhloPrepare ();\n  if (!mMenu) {')
a='  {"WLAN Pool",         0x83A00000, 0x01100000, AddMem, MEM_RES, UNCACHEABLE, Reserv, UNCACHED_UNBUFFERED_XN},'
one(m,a,'  {"GPU Pool",          0x83800000, 0x00200000, AddMem, MEM_RES, UNCACHEABLE, Reserv, UNCACHED_UNBUFFERED_XN},\n'+a)
one(L+'BootManagerLib.inf','  AhloSoundCard.c\n','  AhloSoundCard.c\n  AhloGpuCard.c\n'+('  gpu.c\n' if test else '')+'  gpu.h\n')
open(L+'AhloGpuBuild.h','w').write('#define AHLO_GPU_BUILD "%s"\n'%sys.argv[1]+('#define AHLO_GPU_CHECK 1\n' if test else ''))
print('GPU patched')
