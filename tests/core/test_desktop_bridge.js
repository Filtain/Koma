"use strict";
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");
const source = name => fs.readFileSync(path.join(__dirname, "../../ui/studio-web", name), "utf8");
const app = source("app.js");
const loadMasks = app.slice(app.indexOf("function restoreMasks("), app.indexOf("function defaultGrading("));
const restoreMasks = vm.runInNewContext(loadMasks + "\nrestoreMasks", {window:{KomaI18n:{lang:"en"}}});
const compact = {kind:5, raster:"AAIAAXicEwkAAAB6AGU=", ev:.5};
const layers = restoreMasks([compact,{kind:6, raster:compact.raster, enabled:false, name:"夜空", opacity:0}]);
assert.equal(layers[0].name,"Subject 1");
assert.equal(layers[0].strokes.length,0);
assert.equal(layers[0].ev,.5);
assert.equal(layers[0].opacity,1);
assert.equal(layers[0].raster,compact.raster);
assert.equal(compact.name,undefined);
assert.equal(layers[1].name,"夜空");
assert.equal(layers[1].enabled,false);
assert.equal(layers[1].opacity,0);
assert.notEqual(layers[0].strokes,layers[1].strokes);
console.log("PASS compact raster masks retain pixels and overrides in the desktop editor");
const block = app.split("window.ChromaNative = {")[1].split("\n  };")[0];
const methods = [...block.matchAll(/^    (on[A-Z]\w*)[:(]/gm)].map(m => m[1]);
for (const key of ["onEngineReady", "onLibraryData", "onPhotoLoaded", "onSaveStatus", "onError"])
  assert(methods.includes(key));

for (const platform of ["windows", "macos"]) {
  const sent = [], delivered = [];
  const postMessage = msg => sent.push(msg);
  let receiver;
  const window = platform === "windows"
    ? {chrome:{webview:{postMessage,addEventListener(name, fn) { if (name === "message") receiver = fn; }}}}
    : {webkit:{messageHandlers:{chromafilm:{postMessage}}}};
  window.ChromaUI = {selectRecipe() { throw Error("Control surface cannot receive events"); }};
  window.ChromaNative = Object.fromEntries(methods.map(key => [key, payload => delivered.push([key,payload])]));
  vm.runInNewContext(source("bridge_transport.js"), {window});
  const bridge = window.KomaBridge;
  assert.equal(bridge.platform,platform);
  assert(bridge.post("ready",{action:"invalid",protocol:999}));
  assert.equal(sent[0].action,"ready");
  assert.equal(sent[0].protocol,1);
  const origin = platform === "windows" ? "https://koma.local" : "chromafilm://app";
  assert.equal(bridge.url("/__thumb", {id:"a &/b",v:0}), origin + "/__thumb?id=a%20%26%2Fb&v=0");
  const send = data => receiver ? receiver({data}) : bridge.receive(data);
  for (const method of methods) send({method,protocol:1,payload:"照片"});
  assert.deepEqual(delivered,methods.map(key => [key,"照片"]));
  for (const method of ["selectRecipe","toString","__proto__",undefined,"onMissing"]) send({method});
  send({method:"onError",protocol:123});
  assert.equal(delivered.length,methods.length);
  console.log("PASS",platform,methods.length,"events, action routing, protocol guard and asset paths");
}

const status = {dataset:{},addEventListener(_,fn) {this.click=fn;}};
const window = {};
const sends = [];
let timer=0;
const timers=new Map();
vm.runInNewContext(source("save_queue.js"),{window,
  setTimeout(fn){timers.set(++timer,fn); return timer;}, clearTimeout(id){timers.delete(id);}});
const saves = window.KomaSaves.create({status, post:(action, data) => sends.push({action,data}),language:()=>"en"});
saves.markDirty();
const first = {photoId:"1",request:"a",edit:{exposure:1}};
saves.submit(first);
first.edit.exposure=2;
saves.submit({...first,photoId:"2",request:"b"});
assert.equal(saves.barrier()[0].edit.exposure,1);
saves.acknowledge({photoId:"1",request:"b",state:"saved"});
assert.equal(saves.barrier().length,2);
saves.acknowledge({photoId:"1",request:"a",state:"saved"});
assert.equal(status.dataset.state,"saving");
for (const fn of [...timers.values()]) fn();
assert.equal(status.dataset.state,"failed");
status.click();
assert.equal(sends[2].data.request,"b");
saves.acknowledge({photoId:"2",request:"b",state:"failed",durable:true});
assert(saves.pending() && !status.disabled && !status.hidden);
saves.acknowledge({state:"recovered"});
assert(!saves.pending() && status.disabled);
console.log("PASS immutable in-flight edits, wrong photo, dropped response, retry and recovery");
