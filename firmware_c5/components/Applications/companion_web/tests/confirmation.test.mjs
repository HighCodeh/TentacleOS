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
import {confirmAction,requestText} from '../src/confirmation.mjs';

class Element extends EventTarget {
  nodes = new Map();
  querySelector(key) { if (!this.nodes.has(key)) this.nodes.set(key, new Element()); return this.nodes.get(key); }
  showModal() { this.open = true; }
  close() { this.open = false; this.dispatchEvent(new Event('close')); }
  remove() { this.removed = true; }
  focus() { this.focused = true; }
}
function fixture() {
  const dialog = new Element(), link = new EventTarget();
  link.connected = true;
  globalThis.document = {createElement: () => dialog, body: {append() {}}};
  const pending = confirmAction(link, {title: 'Save?', message: '<test>&path', accept: 'Save file'});
  return {dialog, link, pending};
}
for (const action of ['accept', 'cancel', 'escape', 'close', 'disconnect']) {
  test('confirmation settles safely on ' + action, async () => {
    const {dialog, link, pending} = fixture();
    assert.equal(dialog.querySelector('[data-message]').textContent, '<test>&path');
    assert.equal(dialog.querySelector('[data-cancel]').focused, true);
    if (action === 'escape') dialog.dispatchEvent(new Event('cancel', {cancelable: true}));
    else if (action === 'close') dialog.close();
    else if (action === 'disconnect') { link.connected = false; link.dispatchEvent(new Event('disconnected')); }
    else dialog.querySelector('[data-' + action + ']').onclick();
    assert.equal(await pending, action === 'accept');
    assert.equal(dialog.removed, true);
    dialog.querySelector('[data-accept]').onclick();
    assert.equal(await pending, action === 'accept');
  });
}
test('confirmation keeps the event loop available for connection polling', async () => {
  const {dialog, pending} = fixture();
  let settled = false; pending.then(() => { settled = true; });
  await new Promise(resolve => setTimeout(resolve, 10));
  assert.equal(settled, false);
  assert.equal(dialog.open, true);
  dialog.querySelector('[data-cancel]').onclick();
  assert.equal(await pending, false);
});
test('disconnected sessions cannot open or accept confirmation', async () => {
  const link = new EventTarget(); link.connected = false;
  assert.equal(await confirmAction(link, {title: 'Save?', message: 'test'}), false);
});

for(const action of ['accept','cancel','disconnect'])test('text prompt result: '+action,async()=>{
 const dialog=new Element(),link=new EventTarget();link.connected=true;
 globalThis.document={createElement:()=>dialog,body:{append(){}}};
 const pending=requestText(link,{title:'New folder',message:'/sdcard',label:'Folder name',value:'initial',accept:'Create folder'});
 const input=dialog.querySelector('[data-input]');
 assert.equal(input.value,'initial');assert.equal(input.focused,true);
 input.value='ação';
 await new Promise(resolve=>setTimeout(resolve,10));
 assert.equal(dialog.open,true);
 if(action==='disconnect'){link.connected=false;link.dispatchEvent(new Event('disconnected'));}
 else dialog.querySelector('[data-'+action+']').onclick();
 assert.equal(await pending,action==='accept'?'ação':null);
 assert.equal(dialog.removed,true);
});
