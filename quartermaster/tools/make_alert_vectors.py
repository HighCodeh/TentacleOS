# Copyright (c) 2025 HIGH CODE LLC
#
# TentacleOS is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# TentacleOS is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.
#
import argparse, importlib.util, sys, types, json, random
from pathlib import Path
import subprocess
parser=argparse.ArgumentParser()
parser.add_argument('reference', type=Path)
args=parser.parse_args()
expected="e294de051a24bdd1b1630ee45eab9400db7c3398"
actual=subprocess.check_output(['git','-C',str(args.reference),'rev-parse','HEAD'],text=True).strip()
if actual!=expected: raise SystemExit('Reference checkout must be pinned at '+expected)

root=Path(__file__).resolve().parents[1]
for name in ('quartermaster','quartermaster.radio'):
    sys.modules[name]=types.ModuleType(name)
def load(name,path):
    spec=importlib.util.spec_from_file_location(name,path)
    module=importlib.util.module_from_spec(spec); sys.modules[name]=module; spec.loader.exec_module(module)
    return module
vendors=load('quartermaster.radio.vendor_prefixes',args.reference/'quartermaster/radio/vendor_prefixes.py')
recon=load('reference_recon',args.reference/'quartermaster/alerts/recon.py')
categories={None:0,'flock':1,'axon':2,'glasses':3,'skimmer':4,'raven':5,'airtag':6,'drone':7,'alpr':8,'camera':9,
    'samsung_tag':10,'google_tag':11,'tile':12,'ring':13,'ibeacon':16,'hacker':17,'lorawan':18,'mine':19,'listener':20,'adult':21,'karr':22}
vectors=[]
def add(mac='02:11:22:33:44:55',name='',ad=None,addr=0):
    result=recon.classify_wifi(mac,name) if ad is None else recon.classify_ble(mac,addr,ad)
    vectors.append((name,mac.replace(':',''),'' if ad is None else ad.hex(),1 if ad is None else 2,addr,categories[result.get('category')],max(0,result['confidence']-1)))
def field(tag,data): return bytes([len(data)+1,tag])+data
def named(name): return field(9,name.encode())
for prefix,*_ in vendors.VENDOR_PREFIXES:
    mac=':'.join('%02X'%x for x in prefix.to_bytes(3,'big')+b'\xab\xcd\xef')
    add(mac); add(mac,ad=field(1,b'\x06')); add(mac,ad=field(1,b'\x06'),addr=1); add(mac,ad=field(1,b'\x06'),addr=2); add(mac,ad=field(1,b'\x06'),addr=3)
for name in ['QT 12345678','DR AB12Cd34','QT ABCDEFGH','qt 12345678','QT 1234567','QT 123456789','QT 12-45678',
             'QT 1234 678','Flock Camera','Flock','Flock-334455','FS Ext Battery','1234567890','FS-ABCDEF','BodyWorn 123',
             'SomeBodyWorn','Bodyworn','Saxon speaker','Axon-123','AB2-123','AB3-123','AB4-123','Flipper abc','Pineapple_123',
             'pwned-demo','GoogleHome','LOVE-AB123','LOVE-','Cliona','Pearl 3','SF test','Dragon Detector','Flock Noir']:
    add(name=name); add(ad=named(name)); add(ad=named(name),addr=1)
for uuid in [0x3080,0x3081,0x3082,0x3083,0x034d,0xfc81,0xfe6b,0xfe6c,0xfd5a,0xfe33,0xfe65,0xfeed,0xfeec,0xfd84,
             0xfd44,0xfcb2,0xfe07,0x1101,0xfeaa,0xfffa,0xfff0,0x1900,0x3100,0x3500,0xfd5f,0xfeb7,0xfe45]:
    for name in ['', 'LOVE-AB123','Cliona','QT AB123456']:
        add(ad=field(3,uuid.to_bytes(2,'little'))+(named(name) if name else b''))
for uuid in [u for u,_ in recon.TOY_SERVICES]+['7905fff0-b5ce-4e99-a40f-4b1e122d00d0','6e400001-b5a3-f393-e0a9-e50e24dcca9e']:
    add(ad=field(7,bytes.fromhex(uuid.replace('-',''))[::-1]))
for cid in [0x034d,0x0c19,0x0e25,0x05a1,0x02f2,0x0e29,0x09c8,0x0d53,0x01ab,0x03c2,0x08c3,0x05a7]:
    for service in [0,0xfc81,0xfd5f,0xfe45,0x3081]:
        add(ad=field(0xff,cid.to_bytes(2,'little'))+(field(3,service.to_bytes(2,'little')) if service else b''))
for payload in ['4c001202','4c001219'+'00'*25,'4c000719005500'+'00'*22,'4c000719000055',
                'ff006db643ce97fe427c','6c02ff21','2700535641']:
    add(ad=field(0xff,bytes.fromhex(payload)))
fox=field(0x21,recon._FOX+b'\x01\x00\x00\x00\x00')
add(ad=fox); add(ad=fox+field(3,b'\x81\xfc')); add(ad=fox+field(0xff,b'\x4d\x03'))
for mac in ['82:6B:F2:11:22:33','02:C0:CA:11:22:33','02:13:37:11:22:33']:
    add(mac); add(mac,ad=field(1,b'\x06'))
rng=random.Random(159)
for n in range(1,65):
    add(ad=bytes(rng.randrange(256) for _ in range(n)),addr=1)
notice=(root.parent/'firmware_p4/components/Core/qm_core/qm_core.c').read_text(encoding='utf-8').split('#include')[0]
out=notice+'// Generated against Quartermaster 1.5.9 e294de051a24bdd1b1630ee45eab9400db7c3398.\n'
for name,mac,ad,source,addr,category,confidence in vectors:
    out+='{%s,%s,%s,%d,%d,%d,%d},\n'%(json.dumps(name),json.dumps(mac),json.dumps(ad),source,addr,category,confidence)
(root/'tests/alert_vectors.inc').write_text(out,encoding='utf-8')
print('Generated',len(vectors),'independent reference vectors')

mapping={'Camera':'CAMERA','Flock':'FLOCK','Alpr':'ALPR','Listener':'LISTENER','Drone':'DRONE','Skimmer':'SKIMMER','Axon':'AXON','Ring':'RING','Meta':'META','Pineapple':'HACKER','Raven':'RAVEN','Tracker':'AIRTAG','SmartTag':'SAMSUNG_TAG','Tile':'TILE','GoogleTag':'GOOGLE_TAG','IBeacon':'IBEACON','Flipper':'HACKER'}
table=root.parent/'firmware_p4/components/Core/qm_classifier/ported/zero_tables.inc'
original=table.read_text(encoding='utf-8'); start=original.index('static constexpr Vendor vendors[]'); end=original.index('\n};',start)+3
rows='static constexpr Vendor vendors[] = {\n'+''.join('    {0x%06x, {T::%s, %s, %s}},\n'%(prefix,mapping[family],{'Low':'weak','Medium':'medium','Strong':'strong'}[level],json.dumps(reason)) for prefix,family,level,reason in vendors.VENDOR_PREFIXES)+'};'
table.write_text(original[:start]+rows+original[end:],encoding='utf-8')
