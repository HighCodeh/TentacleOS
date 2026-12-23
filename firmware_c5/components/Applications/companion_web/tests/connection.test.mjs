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
import { createHmac, createPublicKey, diffieHellman, generateKeyPairSync, hkdfSync } from 'node:crypto';
import { FrameReader, TYPE, concat, encodeFrame, hexKey } from '../src/protocol.mjs';
import { Connection } from '../src/connection.mjs';
const key = 'a5'.repeat(32);

test('reports busy ownership without sending a pairing key over HTTP', async context => {
  const calls = [];
  context.mock.method(globalThis, 'fetch', async (url, options) => {
    calls.push({url, options}); return new Response('', {status: 409});
  });
  const link = new Connection();
  await assert.rejects(link.open(key), /another Companion/);
  assert.equal(link.connected, false);
  assert.equal(calls.length, 1);
  assert.equal(calls[0].options.body, undefined);
  await assert.rejects(link.command(0, 1), /Connect/);
});

test('bounds the open response and allows a later attempt', async context => {
  let count = 0;
  context.mock.method(globalThis, 'fetch', async () => {
    count++;
    return new Response('x'.repeat(1000));
  });
  const link = new Connection();
  await assert.rejects(link.open(key), /size limit/);
  await assert.rejects(link.open(key), /size limit/);
  assert.equal(count, 2);
});

test('failed first TX closes the transport and rejects pending pairing', async context => {
  let closed = 0;
  context.mock.method(globalThis, 'fetch', async (url, options) => {
    if (url.endsWith('/open')) return Response.json({session: 'ab'.repeat(16)});
    assert.equal(options.headers.Authorization, `Bearer ${'ab'.repeat(16)}`);
    if (url.endsWith('/close')) { closed++; return new Response(null, {status: 204}); }
    if (url.endsWith('/rx')) return new Response(null, {status: 204});
    if (url.endsWith('/tx')) return new Response('', {status: 503});
    throw new Error('Unexpected endpoint');
  });
  const link = new Connection();
  await assert.rejects(link.open(key), /503/);
  assert.equal(link.connected, false);
  assert.equal(closed, 1);
  await link.close(); assert.equal(closed, 1);
});

function httpPeer(context, {answer=true,replayReady=false,deviceStatus=0}={}) {
  const incoming=new FrameReader(),outgoing=[],commands=[],chunks=[],hellos=[];
  const ascii=value=>new TextEncoder().encode(value);
  const mac=(secret,bytes)=>new Uint8Array(createHmac('sha256',secret).update(bytes).digest().subarray(0,16));
  let clientKey,serverKey,clientCounter=0,serverCounter=0,closed=0;
  context.mock.method(globalThis,'fetch',async(url,options)=>{
    if(url.endsWith('/open'))return Response.json({session:'cd'.repeat(16)});
    assert.equal(options.headers.Authorization,`Bearer ${'cd'.repeat(16)}`);
    if(url.endsWith('/close')){closed++;return new Response(null,{status:204});}
    if(url.endsWith('/rx'))return outgoing.length?new Response(outgoing.shift()):new Response(null,{status:204});
    assert.ok(url.endsWith('/tx'));
    chunks.push(options.body.length);
    for(const frame of incoming.push(options.body)){
      if(frame.type===TYPE.HELLO){
        hellos.push(performance.now());clientCounter=0;serverCounter=0;
        const client=frame.payload.slice(0,49);
        assert.deepEqual(frame.payload.slice(49),mac(hexKey(key),concat(ascii('tos-host-v2-client'),client)));
        const pair=generateKeyPairSync('x25519');
        const server=concat(Uint8Array.of(2),new Uint8Array(16).fill(3),pair.publicKey.export({type:'spki',format:'der'}).subarray(-32),new Uint8Array(6).fill(4));
        const transcript=concat(client,server);
        const publicKey=createPublicKey({key:Buffer.concat([Buffer.from('302a300506032b656e032100','hex'),client.slice(17)]),format:'der',type:'spki'});
        const shared=diffieHellman({privateKey:pair.privateKey,publicKey});
        const derive=label=>new Uint8Array(hkdfSync('sha256',shared,hexKey(key),concat(ascii(label),transcript),32));
        clientKey=derive('tos-host-v2-a2d');serverKey=derive('tos-host-v2-d2a');
        outgoing.push(encodeFrame(TYPE.ACK,0,0,concat(server,mac(hexKey(key),concat(ascii('tos-host-v2-server'),transcript)))));
      }else{
        assert.equal(frame.counter,++clientCounter);
        assert.deepEqual(frame.mac,mac(clientKey,frame.signed.slice(2)));
        if(frame.type===TYPE.FINISH){const ready=encodeFrame(TYPE.READY,0,0,new Uint8Array(),++serverCounter,serverKey);outgoing.push(replayReady?concat(ready,ready):ready);}
        else{
          assert.equal(frame.type,TYPE.CMD);commands.push(frame);
          if(answer)outgoing.push(encodeFrame(TYPE.RESP,frame.category,frame.op,Uint8Array.of(deviceStatus,42),++serverCounter,serverKey));
        }
      }
    }
    return new Response(null,{status:204});
  });
  return {commands,chunks,hellos,get closed(){return closed;}};
}

test('authenticated command rejection retains the device status for RFID admission',async context=>{
 const peer=httpPeer(context,{deviceStatus:3}),link=new Connection();
 try{
  await link.open(key);
  await assert.rejects(link.command(0x13,0x20),{message:'Operation failed (status 3).',deviceStatus:3});
  assert.ok(link.connected);assert.equal(peer.commands.length,1);
 }finally{await link.close();}
});

test('same client reconnect respects the device authentication retry floor',async context=>{
 const peer=httpPeer(context),link=new Connection();
 try{
  await link.open(key);await link.close();
  const closedAt=performance.now();
  await link.open(key);
  assert.equal(peer.hellos.length,2);
  assert.ok(peer.hellos[1]-closedAt>=990);
  assert.deepEqual(await link.command(0,0x46),Uint8Array.of(42));
 }finally{await link.close();}
});

test('cancel during reconnect delay sends no second HELLO or late connected event',async context=>{
 const peer=httpPeer(context),link=new Connection();let connected=0;
 link.addEventListener('connected',()=>connected++);
 try{
  await link.open(key);await link.close();
  const attempt=link.open(key),rejected=assert.rejects(attempt);
  await link.close();await rejected;
  assert.equal(peer.hellos.length,1);assert.equal(peer.closed,1);
  assert.equal(connected,1);assert.equal(link.connected,false);
 }finally{await link.close();}
});

test('HTTP connection authenticates, fragments commands and accepts a signed response',async context=>{
  const peer=httpPeer(context),link=new Connection();let connected=0,disconnected=0;
  link.addEventListener('connected',()=>connected++);link.addEventListener('disconnected',()=>disconnected++);
  try{
    await link.open(key);assert.equal(link.connected,true);assert.equal(connected,1);
    const payload=new Uint8Array(1100).fill(0x5a);
    const response=await link.command(0,0x46,payload);
    assert.deepEqual(response,Uint8Array.of(42));assert.equal(peer.commands.length,1);
    assert.deepEqual(peer.commands[0].payload,payload);
    assert.ok(peer.chunks.every(size=>size<=512));assert.ok(peer.chunks.filter(size=>size===512).length>=2);
  }finally{await link.close();}
  assert.equal(disconnected,1);assert.equal(peer.closed,1);assert.equal(link.connected,false);
});

test('HTTP close rejects an in-flight command and retires the session once',async context=>{
  const peer=httpPeer(context,{answer:false}),link=new Connection();
  try{
    await link.open(key);
    const pending=link.command(0,0x46);
    const rejected=assert.rejects(pending,/Companion disconnected/);
    await new Promise(resolve=>setImmediate(resolve));
    assert.equal(peer.commands.length,1);
    await link.close();await rejected;await link.close();
    assert.equal(peer.closed,1);assert.equal(link.connected,false);
    await assert.rejects(link.command(0,0x46),/Connect/);
  }finally{await link.close();}
});

test('READY followed by a replay cannot publish connected after session retirement',async context=>{
 const peer=httpPeer(context,{replayReady:true}),link=new Connection();let connected=0,disconnected=0;
 link.addEventListener('connected',()=>connected++);link.addEventListener('disconnected',()=>disconnected++);
 try{
  await assert.rejects(link.open(key));
  assert.equal(link.connected,false);assert.equal(connected,0);assert.equal(disconnected,1);assert.equal(peer.closed,1);
 }finally{await link.close();}
});
