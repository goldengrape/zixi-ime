#!/usr/bin/env python3
import plistlib,sys
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from PIL import Image, ImageDraw
mode,platform,ver=sys.argv[1:]
out=Path('build')/mode
app=out/'Payload/HLInput.app'
ext=app/'PlugIns/HLKeyboard.appex'
common={'CFBundleInfoDictionaryVersion':'6.0','CFBundleDevelopmentRegion':'zh-Hans','CFBundleShortVersionString':'0.1.2','CFBundleVersion':'3','MinimumOSVersion':'17.0','UIDeviceFamily':[1,2],'CFBundleSupportedPlatforms':[platform],'DTPlatformName':platform.lower(),'DTPlatformVersion':ver,'DTSDKName':platform.lower()+ver}
def info(dest, identifier, exe, package, **extra):
    (dest/'Info.plist').write_bytes(plistlib.dumps(dict(common,CFBundleExecutable=exe,CFBundleName=exe,CFBundleDisplayName='HL 双拼',CFBundleIdentifier=identifier,CFBundlePackageType=package,**extra)))
info(app,'com.goldengrape.HLInput','HLInput','APPL',UILaunchScreen={},CFBundleIcons={'CFBundlePrimaryIcon':{'CFBundleIconFiles':['AppIcon60x60']}})
info(ext,'com.goldengrape.HLInput.Keyboard','HLKeyboard','XPC!',NSExtension={'NSExtensionPointIdentifier':'com.apple.keyboard-service','NSExtensionPrincipalClass':'HLKeyboardController','NSExtensionAttributes':{'PrimaryLanguage':'zh-Hans','IsASCIICapable':True,'PrefersRightToLeft':False,'RequestsOpenAccess':False}})
(app/'PkgInfo').write_bytes(b'APPL????')
icon=Image.new('RGB',(256,256),'#21655d');d=ImageDraw.Draw(icon)
d.rounded_rectangle((34,53,222,205),24,fill='#dbf6e8');d.rounded_rectangle((49,68,207,186),15,fill='#21655d')
for x0,y0,x1,y1 in [(70,88,82,165),(104,88,116,165),(76,119,110,131),(140,88,152,165),(142,153,181,165)]:d.rectangle((x0,y0,x1,y1),fill='#dbf6e8')
for name,size in [('AppIcon60x60@2x.png',120),('AppIcon60x60@3x.png',180)]:icon.resize((size,size),Image.Resampling.LANCZOS).save(app/name)
if mode=='device':
    archive=Path('build/HL-IME-iOS-0.1.2-unsigned.ipa')
    with ZipFile(archive,'w',ZIP_DEFLATED) as z:
        for f in sorted(app.rglob('*')):
            if f.is_file():z.write(f,f.relative_to(out))
    with ZipFile(archive) as z:assert z.testzip() is None
    print(archive,archive.stat().st_size)
