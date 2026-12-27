# SPDX-License-Identifier: MPL-2.0
"""Remove the "update the boot files" step (Sysprep-SpBcd) from Windows' first-setup list.
usage: python strip_spbcd.py Specialize.xml Specialize_new.xml
The input is Windows\\System32\\Sysprep\\ActionFiles\\Specialize.xml from your own Windows image."""
import re, sys, xml.dom.minidom

text = open(sys.argv[1], 'rb').read().decode('utf-8')
steps = re.findall(r'<imaging.*?</imaging>', text, re.S)
drop = [s for s in steps if 'name="Microsoft-Windows-Sysprep-SpBcd"' in s]
if not drop: sys.exit('step not found, nothing written')
for s in drop: text = text.replace(s, '')
xml.dom.minidom.parseString(text.encode())
open(sys.argv[2], 'wb').write(text.encode())
print(f'{len(steps)} steps -> {len(steps) - len(drop)}')
