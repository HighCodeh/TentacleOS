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

const MAX_LINES=400,MAX_LINE_CHARS=4096;
export class TerminalLog {
 constructor(lines=[]){this.lines=lines;this.resetStreams();}
 resetStreams(){this.streams=[0,1].map(()=>({decoder:new TextDecoder(),index:-1,cr:false,truncated:false}));}
 clear(){this.lines.length=0;this.resetStreams();}
 endSession(){
  for(let source=0;source<2;source++)this.appendText(source,this.streams[source].decoder.decode());
  this.resetStreams();
 }
 append(payload){
  if(!(payload instanceof Uint8Array)||payload.length<2||payload[0]>1)return;
  const source=payload[0];
  this.appendText(source,this.streams[source].decoder.decode(payload.subarray(2),{stream:true}));
 }
 appendText(source,text){
  const stream=this.streams[source];
  for(const character of text){
   if(character==='\n'&&stream.cr){stream.cr=false;continue;}
   stream.cr=false;
   if(stream.index<0){
    stream.index=this.lines.length;stream.truncated=false;
    this.lines.push(source?'[C5] ':'[P4] ');
    if(this.lines.length>MAX_LINES){this.lines.shift();for(const item of this.streams)item.index--;}
   }
   if(character==='\r'||character==='\n'){
    stream.index=-1;stream.cr=character==='\r';continue;
   }
   if(stream.truncated)continue;
   if(this.lines[stream.index].length+character.length>MAX_LINE_CHARS){
    this.lines[stream.index]+=' … [line truncated]';stream.truncated=true;
   }else this.lines[stream.index]+=character;
  }
 }
}
