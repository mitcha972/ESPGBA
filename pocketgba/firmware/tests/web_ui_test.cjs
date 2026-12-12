const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const html = fs.readFileSync(require('node:path').join(__dirname, '../main/index.html'), 'utf8');
const source = html.match(/<script>([\s\S]*?)<\/script>/)[1];
const settle = () => new Promise(resolve => setImmediate(resolve));
async function page(overrides = {}) {
  const nodes = {}, events = {};
  function node(id = '') {
    return {files:[], disabled:false, value:0, textContent:'', children:[],
      append(...items) { this.children.push(...items); },
      replaceChildren() { this.children = []; },
      querySelectorAll() { return this.children.flatMap(row => row.children.filter(n => n.className === 'delete-button' || n.className === 'play-button')); },
      addEventListener(event, fn) { if (id) events[id + ':' + event] = fn; else this[event] = fn; }};
  }
  for (const [, id] of html.matchAll(/id="([^"]+)"/g)) nodes[id] = node(id);
  const state = {data:{games:[], capacity:8388608, used:0, free:8388608, largest_free:8388608,
    block_size:4096, max_games:16, locked:false, uploading:false, ...overrides}, uploads:[], requests:[], confirm:true};
  const context = vm.createContext({TextEncoder, confirm:() => state.confirm,
    document:{getElementById:id => nodes[id], createElement:() => node()},
    fetch:async (url, options) => { state.requests.push({url, options}); assert.ok(url === '/api/rom' || url === '/api/play');
      return {ok:true, json:async () => state.data, text:async () => 'Game removed.'}; },
    XMLHttpRequest:class {
      constructor() { this.upload = {}; this.headers = {}; state.uploads.push(this); }
      open(method, url) { this.method = method; this.url = url; }
      setRequestHeader(key, value) { this.headers[key] = value; }
      send(file) { this.file = file; }
    }});
  vm.runInContext(source, context); await settle();
  return {nodes, state, events, select(name, size) { nodes.rom.files = [{name,size}]; events['rom:change'](); }};
}
test('empty library reports storage and enables only a fitting selection', async () => {
  const p = await page(); assert.equal(p.nodes.upload.disabled, true);
  p.select('homebrew.gba', 3001); assert.equal(p.nodes.upload.disabled, false);
  assert.match(p.nodes['installed-meta'].textContent, /8.00 MiB free/);
});
test('space check uses free contiguous storage, including sector rounding', async () => {
  const p = await page({free:8192, largest_free:4096});
  p.select('fits.gba', 4096); assert.equal(p.nodes.upload.disabled, false);
  p.select('too-large.gba', 4097); assert.equal(p.nodes.upload.disabled, true);
  p.events['upload:click'](); assert.equal(p.state.uploads.length, 0);
  assert.match(p.nodes['selection-help'].textContent, /Not enough free storage/);
});
test('full library, duplicate names and unsafe files are blocked', async () => {
  const p = await page({games:[{id:1, name:'old.gba', size:3001}]});
  for (const [name,size] of [['OLD.GBA',3001],['._foo.gba',3001],['bad.zip',3001],['x.gba',176],['a'.repeat(93)+'.gba',3001],['../x.gba',3001]]) {
    p.select(name,size); assert.equal(p.nodes.upload.disabled,true,name);
  }
  p.state.data.max_games = 1; await p.events['refresh:click'](); await settle();
  p.select('new.gba',3001); assert.equal(p.nodes.upload.disabled,true);
});
test('filenames render as text and launch is an explicit separate action', async () => {
  const p = await page({games:[{id:1,name:'<img>.gba',size:3001}]});
  assert.equal(p.nodes.library.children[0].children[0].children[0].textContent,'<img>.gba');
  assert.match(html,/async function launchGame/); assert.doesNotMatch(html,/Upload &amp; start/);
});
test('successful upload returns to library and permits another upload', async () => {
  const p = await page(); p.select('first.gba',3001); p.events['upload:click']();
  const xhr = p.state.uploads[0]; assert.equal(xhr.url,'/api/rom');
  assert.equal(p.nodes.upload.disabled,true);
  xhr.upload.onprogress({lengthComputable:true,loaded:3001,total:3001});
  assert.match(p.nodes.message.textContent,/Verifying flash/);
  p.state.data.games = [{id:1,name:'first.gba',size:3001}];
  xhr.status=200; xhr.responseText='Saved'; xhr.onload(); await xhr.onloadend();
  assert.match(p.nodes.message.textContent,/Choose Play here/);
  assert.equal(p.nodes.rom.disabled,false);
  p.select('second.gba',3001); assert.equal(p.nodes.upload.disabled,false);
  assert.equal(p.state.requests.filter(r=>r.options?.method==='POST').length,0);
});
test('upload failure restores controls and keeps saved games visible', async () => {
  const p = await page({games:[{id:1,name:'saved.gba',size:3001}]});
  p.select('new.gba',3001); p.events['upload:click']();
  const xhr=p.state.uploads[0]; xhr.status=507; xhr.responseText='Storage full'; xhr.onload(); await xhr.onloadend();
  assert.equal(p.nodes.message.className,'error'); assert.equal(p.nodes.rom.disabled,false);
  assert.equal(p.nodes.library.children.length,1);
});
test('delete requires confirmation and sends only the selected ID', async () => {
  const p = await page({games:[{id:2,name:'saved.gba',size:3001}]});
  p.state.confirm=false; await p.nodes.library.children[0].children.find(n=>n.className==='delete-button').click();
  assert.equal(p.state.requests.length,1);
  p.state.confirm=true; await p.nodes.library.children[0].children.find(n=>n.className==='delete-button').click();
  const deletion=p.state.requests.find(r=>r.options?.method==='DELETE');
  assert.equal(deletion.options.headers['X-ROM-ID'],'2');
});
test('busy or unavailable library prevents requests', async () => {
  for (const overrides of [{locked:true},{uploading:true},{capacity:0}]) {
    const p=await page(overrides); p.select('new.gba',3001); p.events['upload:click']();
    assert.equal(p.state.uploads.length,0); assert.equal(p.nodes.upload.disabled,true);
  }
});

test('Play sends only the chosen ID and does not upload or delete a game', async () => {
  const p=await page({games:[{id:2,name:'saved.gba',size:3001,has_state:true}]});
  const row=p.nodes.library.children[0];
  const save=row.children.find(n=>n.className==='save-button'); assert.equal(save.href,'/api/save?id=2');
  await row.children.find(n=>n.className==='play-button').click(); await settle();
  const play=p.state.requests.find(r=>r.url==='/api/play');assert.equal(play.options.headers['X-ROM-ID'],'2');
  assert.equal(play.options.method,'POST');assert.equal(p.state.uploads.length,0);
  assert.equal(p.state.requests.some(r=>r.options?.method==='DELETE'),false);
  assert.equal(p.nodes.upload.disabled,true);
});
