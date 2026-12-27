# out/BioShock-Co-op-<version>.zip: unpacked over the game folder, the mod is where it belongs.
import re, zipfile
version = re.search(r'BSCOOP_VERSION\s+L"([^"]+)"', open('src/version.h').read()).group(1)
path = 'out/BioShock-Co-op-%s.zip' % version
with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    z.write('out/dinput8.dll', 'Build/Final/dinput8.dll')
    text = open('install/how to install.txt', encoding='ascii').read()
    z.writestr('How to install.txt', text.replace('\n', '\r\n'))
print(path)
