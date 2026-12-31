#!/usr/bin/env python3
"""Compare 26 visible white letter-key caps on 360x780 12 mini screenshots."""
from PIL import Image
import json,sys
def rows(path):
    im=Image.open(path).convert('RGB').resize((360,780))
    pixels=im.load()
    white={(x,y) for x in range(360) for y in range(460,715) if min(pixels[x,y])>247}
    caps=[]
    while white:
        p=white.pop(); work=[p]; component=[p]
        while work:
            x,y=work.pop()
            for p in ((x+1,y),(x-1,y),(x,y+1),(x,y-1)):
                if p in white:
                    white.remove(p);work.append(p);component.append(p)
        xs,ys=zip(*component)
        if 23<=max(xs)-min(xs)<=32 and 30<=max(ys)-min(ys)<=50:
            caps.append(((min(xs)+max(xs))/2,(min(ys)+max(ys))/2))
    groups={}
    for x,y in sorted(caps,key=lambda p:p[1]):
        row=next((r for r in groups if abs(r-y)<6),y)
        groups.setdefault(row,[]).append((x,y))
    out=[]
    for items,n in zip(groups.values(),(10,9,7)):
        assert len(items)==n,groups
        out.append(sorted(items))
    assert len(out)==3,groups
    return out
native,custom=map(rows,sys.argv[1:3])
dif=[(abs(x1-x2),abs(y1-y2)) for ra,rb in zip(native,custom) for (x1,y1),(x2,y2) in zip(ra,rb)]
report={"native_rows":[r[0][1] for r in native],"hl_rows":[r[0][1] for r in custom],"keys":len(dif),
        "max_x_pt":max(x for x,y in dif),"max_y_pt":max(y for x,y in dif)}
print(json.dumps(report,indent=2))
assert report["keys"]==26 and report["max_x_pt"]<=2 and report["max_y_pt"]<=7
