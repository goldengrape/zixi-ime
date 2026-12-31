"""Validate the binary/identifier/model/extension contract without an Apple account."""
import hashlib, plistlib, struct, sys, zipfile
from pathlib import Path
p=Path(sys.argv[1] if len(sys.argv)>1 else 'build/HL-IME-iOS-0.1.4-unsigned.ipa')
with zipfile.ZipFile(p) as z:
    assert z.testzip() is None
    app='Payload/HLInput.app/'; ext=app+'PlugIns/HLKeyboard.appex/'
    for directory, identifier, package in ((app,'com.goldengrape.HLInput','APPL'),(ext,'com.goldengrape.HLInput.Keyboard','XPC!')):
        props=plistlib.loads(z.read(directory+'Info.plist'))
        assert props['CFBundleIdentifier']==identifier and props['CFBundlePackageType']==package
        assert props['CFBundleDisplayName']=='字溪' and props['CFBundleName']=='字溪'
        assert props['CFBundleShortVersionString']=='0.1.4' and props['CFBundleVersion']=='5'
        binary=z.read(directory+props['CFBundleExecutable'])
        magic,cpu,_,kind,ncmds=struct.unpack_from('<IIIII',binary)
        assert (magic,cpu,kind)==(0xfeedfacf,0x0100000c,2)
        off=32;platform=None
        for _ in range(ncmds):
            cmd,size=struct.unpack_from('<II',binary,off)
            if cmd==0x32:platform=struct.unpack_from('<I',binary,off+8)[0]
            off+=size
        assert platform==2 # MACH_O PLATFORM_IOS, not IOSSIMULATOR
    ex=props['NSExtension']
    assert ex['NSExtensionPointIdentifier']=='com.apple.keyboard-service'
    assert ex['NSExtensionPrincipalClass']=='HLKeyboardController'
    assert ex['NSExtensionAttributes']['RequestsOpenAccess'] is False
    model=z.read(ext+'base.hlm')
    assert len(model)==46931900 and hashlib.sha256(model).hexdigest()=='2cd37d2a14bca699582f6a942c5bf5c4135e4dd12758f64557656013dd59f1d8'
    assert set(f for f in z.namelist() if f.endswith(('.hlm','.hlr')))==set(ext+n for n in ('base.hlm','short.hlr','long.hlr'))
print('verified arm64 iOS host+keyboard extension; HLM4 and two rank heads:',p,hashlib.sha256(p.read_bytes()).hexdigest())
