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
import argparse, importlib.util, sys, types, hashlib, json
from pathlib import Path
import subprocess
parser=argparse.ArgumentParser(); parser.add_argument('reference',type=Path); args=parser.parse_args()
expected="e294de051a24bdd1b1630ee45eab9400db7c3398"
actual=subprocess.check_output(['git','-C',str(args.reference),'rev-parse','HEAD'],text=True).strip()
if actual!=expected: raise SystemExit('Reference checkout must be pinned at '+expected)

root=Path(__file__).resolve().parents[1]
for name in ('quartermaster','quartermaster.alerts'):
    sys.modules[name]=types.ModuleType(name)
def load(name,path):
    spec=importlib.util.spec_from_file_location(name,path); module=importlib.util.module_from_spec(spec)
    sys.modules[name]=module; spec.loader.exec_module(module); return module
stream=load('quartermaster.alerts.tone_stream',args.reference/'quartermaster/alerts/tone_stream.py')
tones=load('quartermaster.alerts.tones',args.reference/'quartermaster/alerts/tones.py')
notice=(root.parent/'firmware_p4/components/Core/qm_core/qm_core.c').read_text(encoding='utf-8').split('#include')[0]
source=notice+'// Generated from Quartermaster 1.5.9 e294de0, GPL-3.0-or-later.\n#include "qm_tones.h"\n'
manifest={}
for name in ('caw','siren','ping','blip','oolala'):
    pcm=tones.render(name,'low',cardputer=True)
    manifest[name]={'samples':len(pcm),'rate':tones.RATE,'pcm_sha256':hashlib.sha256(pcm.tobytes()).hexdigest()}
    source+='static const int16_t '+name.upper()+'[] = {\n'
    for i in range(0,len(pcm),24): source+=','.join(str(x) for x in pcm[i:i+24])+',\n'
    source+='};\n'
source+='const int16_t *qm_tones_samples(uint8_t category,size_t *count) {\n  const int16_t *samples;\n  switch(category) {\n'
for cat,name in ((1,'CAW'),(2,'SIREN'),(3,'PING'),(21,'OOLALA')):
    source+=f'    case {cat}: samples={name}; *count=sizeof({name})/sizeof(*{name}); break;\n'
source+='    default: samples=BLIP; *count=sizeof(BLIP)/sizeof(*BLIP); break;\n  }\n  return samples;\n}\n'
(root.parent/'firmware_p4/components/Core/qm_radio_core/qm_tones.c').write_text(source,encoding='utf-8')
(root/'assets/tones.json').write_text(json.dumps(manifest,indent=2)+'\n')
(root/'assets/tones.json.license').write_text(notice.rstrip()+'\n',encoding='utf-8')
print('Generated current Cardputer tone PCM:',sum(v['samples']*2 for v in manifest.values()),'bytes')
