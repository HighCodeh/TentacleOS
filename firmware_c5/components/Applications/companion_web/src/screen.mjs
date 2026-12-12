// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

export class ScreenFrames {
  #width = 0; #height = 0; #nextRow = 0; #pixels = null;
  reset() { this.#pixels=null; this.#width=this.#height=this.#nextRow=0; }
  accept(data) {
    if(data.length<6)throw new Error('Incomplete screen strip.');
    const view=new DataView(data.buffer,data.byteOffset,data.byteLength);
    const y=view.getUint16(0,true),rows=view.getUint16(2,true),width=view.getUint16(4,true);
    const height=width===240?320:width===320?240:0;
    if(!height||!rows||y+rows>height||data.length!==6+width*rows*2)throw new Error('Invalid screen geometry.');
    if(y===0){this.#width=width;this.#height=height;this.#nextRow=0;this.#pixels=new Uint8ClampedArray(width*height*4);}
    if(!this.#pixels||this.#nextRow!==y||this.#width!==width){this.reset();return null;}
    let dest=y*width*4;
    for(let offset=6;offset<data.length;offset+=2){
      const pixel=view.getUint16(offset,true);
      this.#pixels[dest++]=Math.round(((pixel>>11)&31)*255/31);
      this.#pixels[dest++]=Math.round(((pixel>>5)&63)*255/63);
      this.#pixels[dest++]=Math.round((pixel&31)*255/31);
      this.#pixels[dest++]=255;
    }
    this.#nextRow+=rows;
    if(this.#nextRow!==height)return null;
    const frame={width,height,pixels:this.#pixels};this.reset();return frame;
  }
}
