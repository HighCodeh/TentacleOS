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
import {pbkdf2Sync} from 'node:crypto';
import {webLoginKey, validateUsername, parseWebUsername, showWebAccount} from '../src/web_account.mjs';
import {Pairing} from '../src/protocol.mjs';

test('default account uses independently derived username-bound credential', async () => {
 const expected=pbkdf2Sync('octobit','highboy-web-login-v1:octobit',100000,32,'sha256').toString('hex');
 assert.equal(await webLoginKey('octobit','octobit'),expected);
 assert.notEqual(await webLoginKey('Octobit','octobit'),expected);
 assert.notEqual(await webLoginKey('octobit','different'),expected);
});
test('password whitespace is significant and UTF-8 is bounded', async () => {
 assert.notEqual(await webLoginKey('user',' pass '),await webLoginKey('user','pass'));
 await assert.rejects(webLoginKey('user',''));
 await assert.rejects(webLoginKey('user','é'.repeat(65)));
 await assert.rejects(webLoginKey('user',null));
});
test('username validation and strict wire parsing reject malformed accounts', () => {
 for(const user of ['', 'a'.repeat(33), 'a b', '<script>', 'é', 'a\0b'])assert.throws(()=>validateUsername(user));
 const bytes=new Uint8Array(33);bytes.set(new TextEncoder().encode('octobit'));
 assert.equal(parseWebUsername(bytes),'octobit');
 assert.throws(()=>parseWebUsername(bytes.slice(1)));
 bytes[32]=1;assert.throws(()=>parseWebUsername(bytes));
 assert.throws(()=>parseWebUsername(new Uint8Array(33)));
});
test('account update cannot wrap credentials before authentication', () => {
 const pairing=new Pairing('01'.repeat(32));
 assert.throws(()=>pairing.wrapWebAccount('octobit','02'.repeat(32)),/Log in/);
});

class Element {
 constructor(){this.nodes=new Map();this.listeners={};this.value='';this.isConnected=true;this.disabled=false;}
 querySelector(selector){if(!this.nodes.has(selector))this.nodes.set(selector,new Element());return this.nodes.get(selector);}
 querySelectorAll(){return ['[name=username]','[name=password]','[name=confirm]'].map(s=>this.querySelector(s));}
 addEventListener(name,cb){this.listeners[name]=cb;}
 showModal(){this.open=true;}
 close(){if(this.open){this.open=false;this.listeners.close?.();}}
 remove(){this.isConnected=false;}
}
const turn=()=>new Promise(resolve=>setImmediate(resolve));
function dialogFixture(command){
 const old=globalThis.document,dialogs=[];
 globalThis.document={createElement:()=>new Element(),body:{append:dialog=>dialogs.push(dialog)}};
 const link=new EventTarget();link.connected=true;link.command=command;
 return {link,dialogs,restore:()=>globalThis.document=old};
}
function account(){const result=new Uint8Array(33);result.set(new TextEncoder().encode('octobit'));return result;}
test('account read failure leaves Close usable and never enables saving',async()=>{
 const f=dialogFixture(async()=>{throw Error('Read failed');});
 try{const done=showWebAccount(f.link);await turn();const d=f.dialogs[0];
 assert.equal(d.querySelector('[data-status]').textContent,'Read failed');
 d.querySelector('[data-close]').onclick();await done;assert.equal(d.isConnected,false);
 }finally{f.restore();}
});
test('disconnect during account read retires response and removes dialog',async()=>{
 let reply;const f=dialogFixture(()=>new Promise(resolve=>reply=resolve));
 try{const done=showWebAccount(f.link);f.link.connected=false;f.link.dispatchEvent(new Event('disconnected'));
 reply(account());await done;assert.equal(f.dialogs[0].isConnected,false);
 assert.equal(f.dialogs[0].querySelector('[name=username]').value,'');
 }finally{f.restore();}
});
test('closing during password derivation never submits an account change',async()=>{
 const f=dialogFixture(async()=>account());let saves=0;f.link.saveWebAccount=async()=>saves++;
 try{const done=showWebAccount(f.link);await turn();const d=f.dialogs[0];
 d.querySelector('[name=password]').value=d.querySelector('[name=confirm]').value='new secret';
 const saving=d.querySelector('form').onsubmit({preventDefault(){}});
 d.querySelector('[data-close]').onclick();await saving;await done;assert.equal(saves,0);
 }finally{f.restore();}
});
test('failed commit is visible and retry saves only after confirmation matches',async()=>{
 const f=dialogFixture(async()=>account());let saves=0;
 f.link.saveWebAccount=async(user,key)=>{assert.equal(user,'octobit');assert.equal(key.length,64);if(++saves===1)throw Error('Flash failed');};
 try{const done=showWebAccount(f.link);await turn();const d=f.dialogs[0],submit=()=>d.querySelector('form').onsubmit({preventDefault(){}});
 d.querySelector('[name=password]').value='secret';d.querySelector('[name=confirm]').value='wrong';
 await submit();assert.equal(saves,0);assert.match(d.querySelector('[data-status]').textContent,/not match/);
 for(const expected of [/Flash failed/,/Account saved/]){
 d.querySelector('[name=password]').value=d.querySelector('[name=confirm]').value='new secret';await submit();
 assert.match(d.querySelector('[data-status]').textContent,expected);
 assert.equal(d.querySelector('[name=password]').value,'');}
 d.querySelector('[data-close]').onclick();await done;
 }finally{f.restore();}
});
