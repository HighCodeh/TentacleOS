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

from pathlib import Path
from PIL import ImageFont
p=Path(__file__).resolve().parent
notice=(p/'notice.h').read_text()
out=notice+'// Rasterized Inter; original font copyright and SIL OFL are in OFL.txt.\n'
out+='typedef struct {uint32_t offset; uint8_t w,h,advance; int8_t x,y;} glyph_t;\n'
for size in (12,15,24,36):
 f=ImageFont.truetype(str(p/'Inter.ttf'),size)
 f.set_variation_by_axes([14,500 if size<24 else 650])
 asc,desc=f.getmetrics();data=[];glyph=[]
 for c in range(32,127):
  ch=chr(c);mask,offset=f.getmask2(ch,mode='L',anchor='ls');w,h=mask.size
  glyph.append((len(data),w,h,round(f.getlength(ch)),offset[0],asc+offset[1]));data+=list(mask)
 out+=f'static const uint8_t FONT_{size}_DATA[]={{'+','.join(map(str,data))+'};\n'
 out+=f'static const glyph_t FONT_{size}[95]={{'+','.join('{'+','.join(map(str,g))+'}' for g in glyph)+'};\n'
(p/'font.h').write_text(out)
print('Font raster data generated')
