"""Record local DT properties and resolve the USB PHY references."""
import hashlib,json,subprocess,sys
from pathlib import Path

def read(tree, node, prop, typ='s'):
    return subprocess.check_output(['fdtget','-d','absent','-t',typ,tree,node,prop],text=True).strip()

def audit(tree,base,nodes,ref):
    result={'sha256':hashlib.sha256(Path(tree).read_bytes()).hexdigest(),'nodes':{}}
    for entry in nodes:
        n=base+'/'+entry
        props=subprocess.check_output(['fdtget','-p',tree,n],text=True).splitlines()
        vals={p:read(tree,n,p,'x' if p in (ref,'phandle') else 's')
              for p in ['compatible','status','dr_mode','maximum-speed',ref,'phandle']}
        result['nodes'][n]=vals
    handles={v['phandle']:n for n,v in result['nodes'].items() if v['phandle']!='absent'}
    for n,v in result['nodes'].items():
        if v[ref]!='absent':
            v['phy_targets']=[handles.get(x,'unresolved') for x in v[ref].split()]
    return result

main=audit(sys.argv[1],'/soc@0',['usb@6af8800','usb@6af8800/usb@6a00000','usb@76f8800','usb@76f8800/usb@7600000','phy@7410000','phy@7411000','phy@7412000','serial@7570000','serial@75b0000','serial@75b1000'],'phys')
oem=audit(sys.argv[2],'/soc',['ssusb@6a00000','ssusb@6a00000/dwc3@6a00000','hsusb@7600000','hsusb@7600000/dwc3@7600000','ssphy@7410000','qusb@7411000','qusb@7412000','usb_nop_phy'],'usb-phy')
print(json.dumps(dict(mainline=main,oem_cache=oem),indent=2))
