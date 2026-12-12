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


export function parseSubGHzConfig(data){
 if(data.length!==30||data[0]!==1||data[1]<1||data[1]>6||data[2]>3||data[3]!==5)throw new Error('Invalid Sub-GHz configuration.');
 const view=new DataView(data.buffer,data.byteOffset,data.byteLength),frequency=view.getUint32(4,true),threshold=view.getInt16(8,true);
 if(frequency!==0&&!((frequency>=300000000&&frequency<=348000000)||(frequency>=387000000&&frequency<=464000000)||(frequency>=779000000&&frequency<=928000000)))throw new Error('Invalid carrier.');
 if(threshold!==-127&&(threshold< -120||threshold> -20))throw new Error('Invalid RAW threshold.');
 const values=Array.from({length:5},(_,index)=>view.getUint32(10+index*4,true));
 if(values[3]>7||values[4]>3)throw new Error('Invalid receiver gain.');
 return {preset:data[1],custom:!!(data[2]&1),fsk:!!(data[2]&2),frequency,threshold,values};
}
export function encodeSubGHzFrequency(frequency){
 if(!Number.isInteger(frequency)||frequency<0||frequency>0xffffffff)throw new Error('Invalid carrier.');
 const data=new Uint8Array(5);new DataView(data.buffer).setUint32(1,frequency,true);return data;
}
export function encodeSubGHzThreshold(value){
 if(!Number.isInteger(value)||(value!==-127&&(value< -120||value> -20)))throw new Error('Use −120 to −20 dBm, or disable the RAW gate.');
 const data=new Uint8Array(3);data[0]=4;new DataView(data.buffer).setInt16(1,value,true);return data;
}
export function subGHzFieldText(config,index){
 const value=config.values[index];
 if(index===0||index===2)return (value/1000).toFixed(2)+' kHz';
 if(index===1)return (value/1000).toFixed(2)+' kbps';
 if(index===3)return ['Maximum','−2.6 dB','−6.1 dB','−7.4 dB','−9.2 dB','−11.5 dB','−14.6 dB','−17.1 dB'][value];
 return ['All stages','Top −1','Top −2','Top −3'][value];
}


export function encodeSavedSignal(file){
 if(!file||file.directory||typeof file.name!=='string'||file.path!=='/sdcard/subghz/'+file.name)
  throw Error('Choose a signal directly in /sdcard/subghz.');
 if(!/\.sub$/i.test(file.name))throw Error('Choose a .sub signal file.');
 const name=file.name.replace(/\.sub$/i,''),bytes=new TextEncoder().encode(name);
 if(!bytes.length||bytes.length>=40||name.startsWith('.')||name.includes('..')||/[\/\\\0]/.test(name))
  throw Error('Signal names must be 1–39 UTF-8 bytes, without leading dots or path separators.');
 return bytes;
}
export function savedSignalUnavailable(file){
 try{encodeSavedSignal(file);return '';}catch(error){return error.message;}
}

export async function deleteSavedSignal(link,file,isCancelled=()=>false){
 if(isCancelled())return;
 const payload=encodeSavedSignal(file);
 const status=await link.command(9,0x10);
 if(isCancelled())return;
 if(status.length!==5||status[0]>1)throw Error('Invalid transmitter status.');
 if(status[0])throw Error('Stop transmission before deleting a saved signal.');
 await link.command(9,0x0a,payload);
}
