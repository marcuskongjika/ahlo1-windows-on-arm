# SPDX-License-Identifier: MPL-2.0
# Makes GpuFw.h from the phone's own GPU firmware: python3 mkfw.py FOLDER OUTPUT
# FOLDER holds a630_sqe.fw, gen6_3_26_0_zap.mdt and gen6_3_26_0_zap.b01 from /vendor/firmware of the phone. They belong to Qualcomm:
# don't share GpuFw.h, or a UEFI image that was built with it.
import hashlib,os,sys
want=(('a630_sqe.fw','mSqe','413dbae60f122fe682a7c5500cb8788a6c0427b4c0b76abd6b08bb8061a10129'),
      ('gen6_3_26_0_zap.mdt','mZapMeta','67a880e7cb7190c1e3bee869c0d0e2f2de550730806af8d741d6ee8c3fe97d6e'),
      ('gen6_3_26_0_zap.b01','mZapCode','7e9eee5459304e346bba0dcfd12a4046155c6f0fcac6d355024831865e78f7b5'))
o='// Made by mkfw.py from the phone\'s own GPU firmware. It belongs to Qualcomm, don\'t share it\n'
for n,v,h in want:
    p=os.path.join(sys.argv[1],n)
    if not os.path.isfile(p): sys.exit('STOP: %s is missing'%p)
    b=open(p,'rb').read()
    if hashlib.sha256(b).hexdigest()!=h: sys.exit('STOP: %s is another version than the tested one'%n)
    o+='STATIC CONST UINT8 %s[%d] = {\n'%(v,len(b))+'\n'.join(','.join('0x%02X'%x for x in b[i:i+24])+',' for i in range(0,len(b),24))+'\n};\n'
open(sys.argv[2],'w',newline='\n').write(o); print('GPU firmware ok')
