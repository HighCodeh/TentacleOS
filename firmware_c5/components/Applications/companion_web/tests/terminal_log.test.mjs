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

import test from 'node:test';
import assert from 'node:assert/strict';
import {TerminalLog} from '../src/terminal_log.mjs';
const enc=new TextEncoder();
const append=(log,text,source=0)=>log.append(Uint8Array.of(source,0,...enc.encode(text)));
test('transport chunks do not split lines or repeat labels',()=>{
 const log=new TerminalLog();for(const chunk of ['Inpu','t: 900 mA\r','\nREG0','C: 00\n'])append(log,chunk);
 assert.deepEqual(log.lines,['[P4] Input: 900 mA','[P4] REG0C: 00']);
});
test('UTF-8 characters survive arbitrary byte boundaries',()=>{
 const log=new TerminalLog();for(const byte of enc.encode('Tensão ☀️\n'))log.append(Uint8Array.of(0,0,byte));
 assert.deepEqual(log.lines,['[P4] Tensão ☀️']);
});
test('interleaved chip streams preserve independent partial lines',()=>{
 const log=new TerminalLog();append(log,'P4 par');append(log,'C5 line\n',1);append(log,'tial\n');
 assert.deepEqual(log.lines,['[P4] P4 partial','[C5] C5 line']);
});
test('history evicts old entries and bounds unterminated input',()=>{
 const log=new TerminalLog();append(log,'old partial');for(let i=0;i<405;i++)append(log,'row '+i+'\n',1);
 assert.equal(log.lines.length,400);append(log,'new partial');append(log,'x'.repeat(20000));
 assert.equal(log.lines.length,400);assert(log.lines.at(-1).length<4200);assert.match(log.lines.at(-1),/line truncated/);
 append(log,'\nnext');assert.equal(log.lines.at(-1),'[P4] next');
});
test('clear and session end reset fragments without cross-session joins',()=>{
 const log=new TerminalLog();append(log,'before');log.clear();append(log,'after');assert.deepEqual(log.lines,['[P4] after']);
 log.endSession();append(log,'new');assert.deepEqual(log.lines,['[P4] after','[P4] new']);
});
test('blank lines and CRLF are retained without frame-added blank rows',()=>{
 const log=new TerminalLog();append(log,'one\n\ntwo\r');append(log,'\nthree');
 assert.deepEqual(log.lines,['[P4] one','[P4] ','[P4] two','[P4] three']);
});

test('console fragments followed by explicitly terminated events remain distinct',()=>{
 const log=new TerminalLog();for(const chunk of ['Inpu','t: 900 mA\n','W: temperature','\n','I: charge 100%\n'])append(log,chunk);
 assert.deepEqual(log.lines,['[P4] Input: 900 mA','[P4] W: temperature','[P4] I: charge 100%']);
});
