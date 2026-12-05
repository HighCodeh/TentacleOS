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

"""Author High Boy control glyphs as SVG, transparent PNG and flash-backed LVGL A8.
Run from any directory: python3 generate.py OUTPUT_DIRECTORY [--write-source].
"""
from pathlib import Path
from PIL import Image, ImageDraw
import argparse
import json

ROOT = Path(__file__).resolve().parents[3]
BUTTON = ROOT / "firmware_p4/components/Applications/ui/components/button"
NOTICE = (BUTTON / "button_ui.c").read_text().split("#include", 1)[0]
PLAIN_NOTICE = "\n".join(line.removeprefix("// ").removeprefix("//") for line in NOTICE.splitlines())
SCALE = 8
SIZES = (14, 24)

# All paths are our own 24-unit drawings. One geometry generates every output.
GLYPHS = {
 "left": [("poly", [(16,4),(5,12),(16,20)])],
 "right": [("poly", [(8,4),(19,12),(8,20)])],
 "up": [("poly", [(4,16),(12,5),(20,16)])],
 "down": [("poly", [(4,8),(12,19),(20,8)])],
 "vertical": [("poly",[(5,9),(10,3),(15,9)]),("poly",[(9,15),(14,21),(19,15)])],
 "horizontal": [("poly",[(9,5),(3,10),(9,15)]),("poly",[(15,9),(21,14),(15,19)])],
 "back": [("line",[(19,5),(19,14),(5,14)],2.5),("poly",[(8,9),(2,14),(8,19)])],
 "ok": [("circle",(3,3,21,21),2),("line",[(7,12),(10,15),(17,8)],2.2)],
 "check": [("line",[(3,12),(9,18),(21,5)],3)],
 "save": [("line",[(4,3),(18,3),(21,6),(21,21),(3,21),(3,3),(4,3)],2),
          ("line",[(7,3),(7,9),(16,9),(16,3)],2),("line",[(7,20),(7,14),(17,14),(17,20)],2)],
 "play": [("poly",[(7,3),(21,12),(7,21)])],
 "pause": [("rect",(5,4,9,20),1),("rect",(15,4,19,20),1)],
 "stop": [("rect",(5,5,19,19),2)],
 "previous": [("rect",(3,4,6,20),0),("poly",[(19,4),(7,12),(19,20)])],
 "next": [("rect",(18,4,21,20),0),("poly",[(5,4),(17,12),(5,20)])],
 "rewind": [("poly",[(12,5),(2,12),(12,19)]),("poly",[(22,5),(12,12),(22,19)])],
 "forward": [("poly",[(2,5),(12,12),(2,19)]),("poly",[(12,5),(22,12),(12,19)])],
 "record": [("disc",(5,5,19,19))],
 "eject": [("poly",[(3,15),(12,3),(21,15)]),("rect",(3,18,21,21),0)],
 "repeat": [("line",[(3,10),(3,6),(20,6)],2),("poly",[(17,2),(22,6),(17,10)]),
            ("line",[(21,14),(21,18),(4,18)],2),("poly",[(7,14),(2,18),(7,22)])],
 "shuffle": [("line",[(2,6),(6,6),(17,18),(21,18)],2),("line",[(2,18),(6,18),(17,6),(21,6)],2),
             ("poly",[(18,2),(23,6),(18,10)]),("poly",[(18,14),(23,18),(18,22)])],
 "shift": [("poly",[(3,11),(12,2),(21,11),(16,11),(16,17),(8,17),(8,11)]),("rect",(8,20,16,22),0)],
 "backspace": [("line",[(8,4),(22,4),(22,20),(8,20),(1,12),(8,4)],2),
               ("line",[(11,8),(18,16)],2),("line",[(18,8),(11,16)],2)],
 "enter": [("line",[(20,3),(20,14),(4,14)],2.5),("poly",[(8,9),(2,14),(8,19)])],
 "space": [("line",[(3,8),(3,16),(21,16),(21,8)],2.5)],
 "raw": [("line",[(1,17),(5,17),(5,6),(10,6),(10,18),(15,18),(15,9),(19,9),(19,16),(23,16)],2)],
 "radio": [("disc",(10,10,14,14)),("line",[(12,14),(12,22)],2),
           ("arc",(6,6,18,18),205,335,2),("arc",(2,2,22,22),205,335,2)],
 "info": [("circle",(2,2,22,22),2),("disc",(10.5,6,13.5,9)),("line",[(12,12),(12,18)],2.5)],
 "grid": [("rect",(x,y,x+5,y+5),1) for y in (2,9,16) for x in (2,9,16)],
}


def shape_svg(shape):
    kind, *data = shape
    if kind in ("poly", "line"):
        points = " ".join(f"{x},{y}" for x,y in data[0])
        if kind == "poly": return f'<polygon points="{points}" fill="white"/>'
        return f'<polyline points="{points}" fill="none" stroke="white" stroke-width="{data[1]}" stroke-linecap="round" stroke-linejoin="round"/>'
    box = data[0]; x,y,x2,y2 = box
    if kind == "rect": return f'<rect x="{x}" y="{y}" width="{x2-x}" height="{y2-y}" rx="{data[1]}" fill="white"/>'
    if kind in ("disc","circle"):
        return f'<ellipse cx="{(x+x2)/2}" cy="{(y+y2)/2}" rx="{(x2-x)/2}" ry="{(y2-y)/2}" '+('fill="white"/>' if kind=="disc" else f'fill="none" stroke="white" stroke-width="{data[1]}"/>')
    import math
    start,end,width=data[1:]
    cx,cy=(x+x2)/2,(y+y2)/2;rx,ry=(x2-x)/2,(y2-y)/2
    points=[(cx+rx*math.cos(math.radians(a)),cy+ry*math.sin(math.radians(a))) for a in (start,end)]
    return f'<path d="M {points[0][0]} {points[0][1]} A {rx} {ry} 0 0 1 {points[1][0]} {points[1][1]}" fill="none" stroke="white" stroke-width="{width}" stroke-linecap="round"/>'


def raster(shapes,size):
    image=Image.new("L",(size*SCALE,size*SCALE));draw=ImageDraw.Draw(image)
    factor=size*SCALE/24
    coords=lambda box: tuple(round(v*factor) for v in box)
    for kind,*data in shapes:
        if kind in ("poly","line"):
            points=[coords(p) for p in data[0]]
            if kind=="poly": draw.polygon(points,fill=255)
            else:
                width=max(1,round(data[1]*factor));draw.line(points,fill=255,width=width,joint="curve")
                radius=width/2
                for x,y in points:draw.ellipse((x-radius,y-radius,x+radius,y+radius),fill=255)
        elif kind=="rect":draw.rounded_rectangle(coords(data[0]),radius=data[1]*factor,fill=255)
        elif kind=="disc":draw.ellipse(coords(data[0]),fill=255)
        elif kind=="circle":draw.ellipse(coords(data[0]),outline=255,width=max(1,round(data[1]*factor)))
        elif kind=="arc":draw.arc(coords(data[0]),data[1],data[2],fill=255,width=max(1,round(data[3]*factor)))
    return image.resize((size,size),Image.Resampling.LANCZOS)


def generate(output, write_source):
    output.mkdir(parents=True,exist_ok=True)
    c=NOTICE+'#include "control_glyphs.h"\n\n'
    manifest=[]; total=0
    for name,shapes in GLYPHS.items():
        svg=output/(name+'.svg')
        svg.write_text('<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24">\n<!--'+PLAIN_NOTICE+'-->\n'+''.join(shape_svg(s) for s in shapes)+'</svg>')
        for size in SIZES:
            alpha=raster(shapes,size)
            image=Image.new('RGBA',(size,size),(255,255,255,0));image.putalpha(alpha)
            png=output/f'{name}_{size}.png';image.save(png)
            png.with_suffix('.png.license').write_text(PLAIN_NOTICE)
            stride=(size+3)&~3
            raw=b''.join(alpha.tobytes()[y*size:(y+1)*size]+bytes(stride-size) for y in range(size))
            total+=len(raw)
            values=','.join(str(v) for v in raw)
            c+=f'static const uint8_t {name}_{size}_pixels[] = {{{values}}};\n'
            c+=f'static const lv_image_dsc_t {name}_{size} = {{.header={{.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_A8,.w={size},.h={size},.stride={stride}}},.data_size={len(raw)},.data={name}_{size}_pixels}};\n'
            manifest.append({'name':name,'size':size,'format':'A8','stride':stride,'bytes':len(raw)})
    c+='\nconst lv_image_dsc_t *control_glyph_get(control_glyph_t glyph, int size) {\n'
    for size in SIZES:
        c+=f'  static const lv_image_dsc_t *const ICONS_{size}[] = {{'+','.join('&'+name+'_'+str(size) for name in GLYPHS)+'};\n'
    c+='  if (glyph < 0 || glyph >= CONTROL_GLYPH_COUNT) return NULL;\n  return size <= 14 ? ICONS_14[glyph] : ICONS_24[glyph];\n}\n'
    h=NOTICE+'#ifndef CONTROL_GLYPHS_H\n#define CONTROL_GLYPHS_H\n\n#include "lvgl.h"\n\n#ifdef __cplusplus\nextern "C" {\n#endif\n\ntypedef enum {\n'
    h+=''.join('  CONTROL_GLYPH_'+name.upper()+',\n' for name in GLYPHS)
    h+='  CONTROL_GLYPH_COUNT\n} control_glyph_t;\n\nconst lv_image_dsc_t *control_glyph_get(control_glyph_t glyph, int size);\n\n#ifdef __cplusplus\n}\n#endif\n#endif\n'
    if write_source:
        (BUTTON/'control_glyphs.c').write_text(c)
        (BUTTON/'include/control_glyphs.h').write_text(h)
    (output/'control_glyphs.c').write_text(c);(output/'control_glyphs.h').write_text(h)
    (output/'manifest.json').write_text(json.dumps({'icons':len(GLYPHS),'alpha_bytes':total,'sizes':SIZES,'assets':manifest},indent=2)+'\n')
    (output/'manifest.json.license').write_text(PLAIN_NOTICE)
    print(f'{len(GLYPHS)} original glyphs; {total} bytes of alpha pixels in firmware; SVG + transparent PNG exported')


if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('output',type=Path);parser.add_argument('--write-source',action='store_true')
    args=parser.parse_args();generate(args.output,args.write_source)
