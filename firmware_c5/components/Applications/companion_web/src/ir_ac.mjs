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

export const acBrands=['COOLIX','GREE','LG','MIDEA','TOSHIBA','HAIER'];
export const acModes=['Auto','Cool','Dry','Heat','Fan'];
export const acFans=['Auto','Low','Medium','High'];
export function encodeAcState({brand,power,mode,temperature,fan}){
 if(!Number.isInteger(brand)||brand<1||brand>acBrands.length||typeof power!=='boolean'||
    !Number.isInteger(mode)||mode<0||mode>=acModes.length||!Number.isInteger(fan)||fan<0||fan>=acFans.length||
    !Number.isInteger(temperature)||temperature<0||temperature>255)throw new Error('Invalid air-conditioner state.');
 const min=[1,4,5].includes(brand)?17:16;
 if(power){
  if(temperature<min||temperature>30)throw new Error(`Supported temperature: ${min}–30 °C.`);
  if(brand===2&&mode===0&&temperature!==25)throw new Error('GREE Auto requires 25 °C.');
  if(brand===2&&mode===2&&fan!==1)throw new Error('GREE Dry requires Low fan.');
 }
 return Uint8Array.of(brand,power?1:0,mode,temperature,fan);
}
