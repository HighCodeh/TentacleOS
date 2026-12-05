#!/usr/bin/env python3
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

"""Build and exercise production codec/app with mocks; render simulated previews."""
from pathlib import Path
import subprocess
import tempfile
import os
import struct

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]
NOTICE=(HERE/'caps.license').read_text()
preview=HERE/'previews'
preview.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(prefix='screenview-test-') as folder:
    for name in ('test_codec','test_app'):
        output=Path(folder)/name
        command=['clang','-std=c11','-O1','-g','-fno-builtin','-Wall','-Wextra','-Werror',
                 '-fsanitize=undefined','-fno-sanitize-recover=all',
                 '-I'+str(ROOT/'firmware_p4/components/Service/app_runtime/include'),
                 str(HERE/(name+'.c')),'-o',str(output)]
        subprocess.run(command,check=True)
        subprocess.run([str(output),str(preview)] if name=='test_app' else [str(output)],check=True,
                       env={**os.environ,'UBSAN_OPTIONS':'halt_on_error=1'})
from PIL import Image,ImageOps,ImageDraw
panels=[]
for path in sorted(preview.glob('*.rgb565')):
    pixels=struct.unpack('<'+str(240*320)+'H',path.read_bytes())
    image=Image.new('RGB',(240,320))
    image.putdata([((p>>11)*255//31,((p>>5)&63)*255//63,(p&31)*255//31) for p in pixels])
    image=image.transpose(Image.Transpose.ROTATE_90)
    image.save(path.with_suffix('.png'))
    path.with_suffix('.png.license').write_text(NOTICE)
    path.with_suffix('.rgb565.license').write_text(NOTICE)
    panel=Image.new('RGB',(340,270),'#18141f')
    panel.paste(image,(10,22))
    ImageDraw.Draw(panel).text((10,5),path.stem.upper()+' / simulated',fill='#dbd1e8')
    panels.append(panel)
contact=Image.new('RGB',(340*3,270*2),'#18141f')
for index,panel in enumerate(panels):contact.paste(panel,((index%3)*340,(index//3)*270))
contact.save(preview/'contact.png')
(preview/'contact.png.license').write_text(NOTICE)
print('Production renderer previews:',preview/'contact.png')
