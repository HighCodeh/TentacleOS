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

"""Export the proposed file icon family, independent of firmware installation.
Usage: python3 tools/highboy/ui_assets/file_types.py OUTPUT_DIRECTORY
"""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont
import hashlib
import json
import math
import subprocess
import sys
import zipfile

from generate import GLYPHS, PLAIN_NOTICE, ROOT, raster, shape_svg

NOTICE = PLAIN_NOTICE.strip() + "\n"
SIZES = ((32, 40), (48, 60))
SYMBOLS = {
    "folder": [],
    "subghz": GLYPHS["radio"],
    "raw": GLYPHS["raw"],
    "nfc": [("line", [(12,3),(3,3),(3,21),(12,21)], 2),
            ("line", [(8,8),(8,16)], 2),
            ("arc", (6,7,16,17), 300, 420, 2),
            ("arc", (5,3,23,21), 300, 420, 2)],
    "rfid": [("line", [(2,8),(8,2),(21,15),(15,21),(2,8)], 2),
             ("circle", (6,6,9,9), 1.5),
             ("line", [(11,11),(16,16)], 2)],
    "ir": [("line", [(5,5),(12,5),(12,22),(5,22),(5,5)], 2),
           ("disc", (7,8,10,11)), ("disc", (7,14,10,17)),
           ("line", [(16,8),(19,8)], 2),
           ("line", [(15,3),(18,1)], 2),
           ("line", [(15,13),(18,15)], 2)],
    "audio": [("line", [(9,18),(9,5),(21,2),(21,16)], 2),
              ("disc", (2,15,9,21)), ("disc", (14,13,21,19))],
    "video": [("line", [(2,4),(22,4),(22,21),(2,21),(2,4)], 2),
              ("poly", [(9,8),(17,13),(9,18)])],
    "image": [("line", [(2,3),(22,3),(22,21),(2,21),(2,3)], 2),
              ("disc", (14,6,18,10)),
              ("line", [(3,18),(9,11),(15,18),(18,15),(21,18)], 2)],
    "text": [("line", [(4,y),(20 if y<18 else 13,y)], 2) for y in (5,11,17)],
    "script": [("line", [(7,6),(2,12),(7,18)], 2),
               ("line", [(17,6),(22,12),(17,18)], 2),
               ("line", [(14,3),(10,21)], 2)],
    "file": [],
}
TYPES = [
    ("folder", "Folder", "directory"),
    ("subghz", "Sub-GHz", ".sub"),
    ("raw", "RAW capture", ".sub / RAW"),
    ("nfc", "NFC", ".nfc"),
    ("rfid", "LF RFID", ".rfid"),
    ("ir", "Infrared", ".ir"),
    ("audio", "Audio", ".mp3 / .wav"),
    ("video", "Video", ".mp4 / .mov"),
    ("image", "Image", ".png / .jpg"),
    ("text", "Text / log", ".txt / .log"),
    ("script", "Script", ".lua / .js"),
    ("file", "Other file", "unknown type"),
]
PAPER = [(4,3),(20,3),(28,11),(28,36),(4,36)]
FOLD = [(20,3),(20,11),(28,11)]
FOLDER_BACK = [(2,10),(12,10),(15,13),(29,13),(29,29),(2,29)]
FOLDER_FRONT = [(3,17),(31,17),(28,34),(1,34)]


def save_png(image, path):
    image.save(path)
    path.with_suffix(path.suffix + ".license").write_text(NOTICE)


def gradient(size, top, bottom, radial=False):
    top = tuple(bytes.fromhex(top)); bottom = tuple(bytes.fromhex(bottom))
    out = Image.new("RGBA", size)
    pixels = []
    for y in range(size[1]):
        for x in range(size[0]):
            mix = y / max(1, size[1]-1)
            if radial:
                mix = min(1, math.hypot((x/size[0]-.36)*1.1, (y/size[1]-.37)*1.1))
            pixels.append(tuple(round(a+(b-a)*mix) for a,b in zip(top,bottom))+(255,))
    out.putdata(pixels)
    return out


def icon(name, size):
    scale = size[0] / 32 * 4
    dims = (size[0]*4, size[1]*4)
    image = Image.new("RGBA", dims)
    def plate(points, top, bottom, radial=False):
        pts = [(round(x*scale), round(y*scale)) for x,y in points]
        mask = Image.new("L", dims); painter = ImageDraw.Draw(mask)
        painter.polygon(pts, fill=255)
        layer = gradient(dims, top, bottom, radial); layer.putalpha(mask)
        image.alpha_composite(layer)
        ImageDraw.Draw(image).line(pts+[pts[0]], fill="#bb91ee", width=max(2,round(.7*scale)), joint="curve")
    if name == "folder":
        plate(FOLDER_BACK, "a76ce4", "381258")
        plate(FOLDER_FRONT, "ad77ed", "4b187e", True)
    else:
        plate(PAPER, "9252d2", "28103f")
        plate(FOLD, "ddbeff", "8252b8")
        if SYMBOLS[name]:
            sym_size = round(18*scale)
            alpha = raster(SYMBOLS[name], sym_size)
            symbol = Image.new("RGBA", alpha.size, "#f4eaff"); symbol.putalpha(alpha)
            image.alpha_composite(symbol, (round(7*scale),round(15*scale)))
    return image.resize(size, Image.Resampling.LANCZOS)


def svg(name):
    def polygon(points, fill):
        return '<polygon points="'+' '.join(f'{x},{y}' for x,y in points)+f'" fill="url(#{fill})" stroke="#bb91ee" stroke-width=".7" stroke-linejoin="round"/>'
    body = polygon(FOLDER_BACK,"back")+polygon(FOLDER_FRONT,"front") if name=="folder" else polygon(PAPER,"paper")+polygon(FOLD,"fold")
    if name!="folder":
        body += '<g transform="translate(7 15) scale(.75)">' + ''.join(shape_svg(s).replace('white','#f4eaff') for s in SYMBOLS[name])+'</g>'
    return '<svg xmlns="http://www.w3.org/2000/svg" width="32" height="40" viewBox="0 0 32 40">\n<!--'+NOTICE+'''-->
<defs>
<linearGradient id="paper" x2="0" y2="1"><stop stop-color="#9252d2"/><stop offset="1" stop-color="#28103f"/></linearGradient>
<linearGradient id="fold" x2="0" y2="1"><stop stop-color="#ddbeff"/><stop offset="1" stop-color="#8252b8"/></linearGradient>
<linearGradient id="back" x2="0" y2="1"><stop stop-color="#a76ce4"/><stop offset="1" stop-color="#381258"/></linearGradient>
<radialGradient id="front" cx="36%" cy="37%" r="91%"><stop stop-color="#ad77ed"/><stop offset="1" stop-color="#4b187e"/></radialGradient>
</defs>'''+body+'</svg>\n'


FONT = "/System/Library/Fonts/Supplemental/Arial.ttf"
BOLD = "/System/Library/Fonts/Supplemental/Arial Bold.ttf"
def font(size, bold=False):
    return ImageFont.truetype(BOLD if bold else FONT,size)


def display_preview():
    """Design proposal only; this does not render or replace the Files screen."""
    screen = Image.new("RGB", (240,320), "black"); d=ImageDraw.Draw(screen)
    def txt(x,y,text,size=12,color="#f5efff",bold=False):
        d.text((x,y),text,font=font(size,bold),fill=color)
    header=gradient((240,26),"431b70","170b28");screen.paste(header,(0,0))
    txt(9,5,"12:30",13,bold=True);txt(183,6,"76%",11)
    d.rounded_rectangle((211,8,231,19),radius=3,outline="#cfb1f3")
    d.rectangle((214,11,225,16),fill="#b48bec");d.rectangle((232,11,233,16),fill="#cfb1f3")
    txt(10,35,"Files",17,bold=True);txt(10,57,"SD card / Captures",11,"#b99dcd")
    rows=[("folder","Sub-GHz","Folder"),("subghz","Garage_315.sub","Sub-GHz"),
          ("raw","Remote_RAW.sub","RAW"),("nfc","Office.nfc","NFC")]
    for i,(kind,name,label) in enumerate(rows):
        y=80+i*44
        if i==1:
            fill=gradient((220,42),"31164e","160b27");screen.paste(fill,(10,y))
            d.rounded_rectangle((10,y,230,y+41),radius=7,outline="#c6a1f8",width=1)
        glyph=icon(kind,(32,40));screen.paste(glyph,(14,y),glyph)
        txt(51,y+7,name,12);txt(51,y+24,label,10,"#bc9ed7")
    for y in range(83,251,5):d.point((235,y),fill="#674185")
    d.rounded_rectangle((232,121,238,142),radius=2,outline="#b38ae6")
    txt(10,264,"2 of 4",10,"#9f8aaf");txt(146,264,"Hold OK: grid",10,"#9f8aaf")
    for x,w,label,primary in [(8,68,"View",False),(82,76,"Open",True),(164,68,"Back",False)]:
        d.rounded_rectangle((x,289,x+w,315),radius=6,fill="#ae83e3" if primary else "#29113e",outline="#ba8deb")
        fg="#160b22" if primary else "#f5efff"
        if label=="View":d.polygon([(x+8,302),(x+15,297),(x+15,307)],fill=fg)
        elif primary:d.ellipse((x+8,298,x+16,306),outline=fg,width=1)
        else:d.line([(x+15,298),(x+15,304),(x+7,304)],fill=fg,width=1)
        txt(x+22,296,label,12,fg)
    return screen


def sheet(root):
    image=Image.new("RGB",(1360,990),"#09060f");d=ImageDraw.Draw(image)
    def txt(x,y,text,size=16,color="#f5efff",bold=False):
        d.text((x,y),text,font=font(size,bold),fill=color)
    txt(36,27,"HIGH BOY",38,bold=True);txt(297,43,"FILE ICONS",19,"#c49bef",True)
    txt(36,80,"Purple document family / distinct symbols / transparent assets",17,"#a895b9")
    d.line((36,114,1324,114),fill="#392344")
    txt(36,143,"01  RECOGNIZE THE FILE",15,"#c49bef",True)
    for i,(name,label,ext) in enumerate(TYPES):
        x=36+(i%4)*198;y=184+(i//4)*190
        d.rounded_rectangle((x,y,x+181,y+170),radius=16,fill="#120b1c",outline="#32203f")
        glyph=icon(name,(48,60)).resize((72,90),Image.Resampling.LANCZOS)
        image.paste(glyph,(x+55,y+15),glyph)
        txt(x+14,y+118,label,17,bold=True);txt(x+14,y+144,ext,13,"#b298c9")
    txt(896,143,"02  IN THE FILE LIST",15,"#c49bef",True)
    d.rounded_rectangle((875,183,1324,828),radius=20,fill="#100a17",outline="#3e2754")
    preview=display_preview();save_png(preview,root/"files-layout-240x320.png")
    image.paste(preview.resize((432,576),Image.Resampling.LANCZOS),(884,201))
    txt(897,795,"Layout proposal / example files",13,"#a895b9")
    txt(36,780,"03  MODULATION BELONGS IN SIGNAL DETAILS",15,"#c49bef",True)
    for i,text in enumerate(("ASK","FSK","MSK","OOK")):
        x=36+i*106;d.rounded_rectangle((x,817,x+91,853),radius=8,fill="#28143e",outline="#9c74c7")
        txt(x+25,826,text,15,"#edddff",True)
    txt(36,870,"RAW and decoded captures can both use .sub.",15,"#bca6cc")
    txt(36,893,"The RAW icon depends on the file contents, not its extension.",14,"#9683a8")
    d.line((36,938,1324,938),fill="#392344")
    txt(36,957,"12 types / SVG + PNG 32 x 40 and 48 x 60 / LVGL binaries / no baked labels",14,"#c49bef")
    save_png(image,root/"HighBoy-File-Icons.png")


def write_native():
    target=ROOT/'firmware_p4/components/Applications/ui/components/file_icon'
    (target/'include').mkdir(parents=True,exist_ok=True)
    notice='\n'.join('// '+line if line else '//' for line in NOTICE.splitlines())+'\n\n'
    data=notice+'/* Generated by tools/highboy/ui_assets/file_types.py --native. */\n'
    for name,_,_ in TYPES:
        image=icon(name,(32,40)); rgba=list(image.getdata())
        for layer in ('body','shade'):
            values=[a if layer=='body' else round(a*max(0,min(1,(max(r,g,b)-60)/195))) for r,g,b,a in rgba]
            data+=f'static const uint8_t {name}_{layer}_data[] = {{'+','.join(map(str,values))+'};\n'
            data+=f'static const lv_image_dsc_t {name}_{layer} = {{.header={{.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_A8,.w=32,.h=40,.stride=32}},.data_size=1280,.data={name}_{layer}_data}};\n'
    data+='static const lv_image_dsc_t *const FILE_LAYERS[][2] = {\n'
    data+=''.join(f'  {{&{name}_body, &{name}_shade}},\n' for name,_,_ in TYPES)+'};\n'
    (target/'file_icon_data.inc').write_text(data)
    header=notice+'#ifndef FILE_ICON_UI_H\n#define FILE_ICON_UI_H\n\n#include "lvgl.h"\n\n#ifdef __cplusplus\nextern "C" {\n#endif\n\ntypedef enum {\n'
    header+=''.join('  FILE_ICON_'+name.upper()+',\n' for name,_,_ in TYPES)
    header+='  FILE_ICON_COUNT\n} file_icon_kind_t;\n\nlv_obj_t *file_icon_ui_create(lv_obj_t *parent, file_icon_kind_t kind, int width);\nvoid file_icon_ui_set(lv_obj_t *icon, file_icon_kind_t kind);\n\n#ifdef __cplusplus\n}\n#endif\n#endif\n'
    (target/'include/file_icon_ui.h').write_text(header)
    print('Generated 12 themeable file icons: 30,720 A8 bytes')


def export(root):
    root.mkdir(parents=True,exist_ok=True)
    png=root/"png";vectors=root/"svg";packed=root/"lvgl"
    for folder in (png,vectors,packed):folder.mkdir(exist_ok=True)
    manifest=[]
    for name,label,ext in TYPES:
        (vectors/(name+".svg")).write_text(svg(name))
        for size in SIZES:
            image=icon(name,size);assert image.getextrema()[3]==(0,255)
            path=png/f"file_{name}_{size[0]}x{size[1]}.png";save_png(image,path)
            manifest.append({"type":name,"label":label,"association":ext,"png":path.name,"size":size})
    converter=ROOT/"tools/png_to_bin/LVGLImage.py"
    assert hashlib.sha256(converter.read_bytes()).hexdigest()=="cf02850de3b4b8ae89f8ae5a52c4d682cc6efac4d4e9d61d94681e2710af4ee8"
    python=ROOT/"tools/png_to_bin/lvgl-env/bin/python3"
    subprocess.run([str(python),str(converter),str(png),"--ofmt","BIN","--cf","ARGB8888","--compress","LZ4","-o",str(packed)],check=True,stdout=subprocess.DEVNULL)
    for binary in packed.glob("*.bin"):binary.with_suffix(".bin.license").write_text(NOTICE)
    verify='''
from pathlib import Path
from PIL import Image
import struct,sys,lz4.block
r=Path(sys.argv[1]);count=0
for p in (r/'lvgl').glob('*.bin'):
 b=p.read_bytes();magic,cf,flags,w,h,stride,res=struct.unpack_from('<BBHHHHH',b)
 method,packed,unpacked=struct.unpack_from('<III',b,12)
 assert magic==0x19 and flags&8 and method==2 and packed==len(b)-24 and unpacked==stride*h
 im=Image.open(r/'png'/p.with_suffix('.png').name).convert('RGBA')
 assert (w,h)==im.size and lz4.block.decompress(b[24:],uncompressed_size=unpacked)==im.tobytes('raw','BGRA')
 count+=1
assert count==24
print('PASS: 24 transparent file icons; all LVGL pixels match PNG')
'''
    subprocess.run([str(python),"-c",verify,str(root)],check=True)
    sheet(root)
    (root/"README.txt").write_text(NOTICE+'''
HIGH BOY FILE ICONS — DESIGN ASSETS

12 original icons, each at 32x40 and 48x60. SVG sources are editable.
PNG and LVGL ARGB8888/LZ4 files have transparent backgrounds.
Names/extensions are separate text, never baked into the icon.
The directory includes a 240x320 layout proposal, not a firmware screenshot.
The standalone color PNGs/binaries are not installed by this exporter.
The firmware Files screen uses the theme-recolored native A8 variant (--native).
They do not introduce file handlers, RF modulation modes or protocol support.

Mapping guidance:
- Folder status takes precedence over filename extensions.
- Compare extensions without case sensitivity; unknown files use the generic icon.
- Both RAW and decoded Sub-GHz captures use .sub. Select RAW only after reading
  and validating its Protocol: RAW metadata; do not infer it from the filename.
- .rfid is a proposed visual association, not a change to High Boy RFID storage.
- ASK/FSK/MSK/OOK describe a signal. Keep them as text metadata in its details.
- Keep icon geometry as an additional cue; do not distinguish types by color alone.
- Focus/pressed states should come from the theme-aware row, not another bitmap.
- Use individual assets, not the large contact sheet, on the display.
- This purple color export targets the default theme; recolor the SVG or use
  theme-driven rendering when integrating into other themes.

Regenerate: python3 tools/highboy/ui_assets/file_types.py OUTPUT_DIRECTORY
''')
    (root/"manifest.json").write_text(json.dumps({"types":12,"png_count":24,"assets":manifest,"files":{str(p.relative_to(root)):hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(root.rglob('*')) if p.is_file() and p.name!="manifest.json"}},indent=2)+"\n")
    (root/"manifest.json.license").write_text(NOTICE)
    archive=root.with_suffix(".zip")
    with zipfile.ZipFile(archive,"w",zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for p in sorted(root.rglob('*')):
            if p.is_file():z.write(p,str(Path(root.name)/p.relative_to(root)))
    with zipfile.ZipFile(archive) as z:assert z.testzip() is None
    archive.with_suffix(".zip.license").write_text(NOTICE)
    print(json.dumps({"preview":str(root/"HighBoy-File-Icons.png"),"zip":str(archive),"bytes":archive.stat().st_size}))


if __name__=="__main__":
    write_native() if sys.argv[1]=="--native" else export(Path(sys.argv[1]).resolve())
