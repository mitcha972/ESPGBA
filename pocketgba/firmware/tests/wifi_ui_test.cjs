const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const html = fs.readFileSync(require('node:path').join(__dirname, '../main/wifi.html'), 'utf8');
const source = html.match(/<script>([\s\S]*?)<\/script>/)[1];
const settle = () => new Promise(resolve => setImmediate(resolve));
async function page(overrides = {}) {
  const nodes = {}, events = {}, state = {data:{connected:false,ap:true,busy:false,ssid:'',ip:'192.168.4.1',notice:'Setup ready',profiles:[],networks:[],...overrides},requests:[],confirm:false};
  const node = id => ({value:'',checked:false,disabled:false,children:[],textContent:'',className:'',
    append(...items){this.children.push(...items);},replaceChildren(){this.children=[];},focus(){this.focused=true;},
    addEventListener(name,fn){if(id)events[id+':'+name]=fn;else this[name]=fn;}});
  for(const [,id] of html.matchAll(/id="([^"]+)"/g))nodes[id]=node(id);
  const context=vm.createContext({TextEncoder,confirm:()=>state.confirm,setInterval:()=>0,
    document:{getElementById:id=>nodes[id],createElement:()=>node()},
    fetch:async(url,options={})=>{assert.equal(url,'/api/wifi');state.requests.push({url,options});return {ok:true,json:async()=>state.data,text:async()=>'Accepted'};}});
  vm.runInContext(source,context);await settle();
  return {nodes,events,state,async submit(ssid,password){nodes.ssid.value=ssid;nodes.password.value=password;await events['join:submit']({preventDefault(){}});await settle();}};
}
test('Wi-Fi page shows connection address and contains no external dependencies',async()=>{
  const p=await page({connected:true,ssid:'ExampleNetwork',ip:'192.168.1.23'});
  assert.match(p.nodes.connection.textContent,/ExampleNetwork/);assert.equal(p.nodes.address.children[0].href,'http://192.168.1.23/');
  assert.doesNotMatch(html,/<script[^>]+src=|<link[^>]+https?:/);
  assert.match(html, /id="password"[^>]*type="text"/);
  assert.match(html, /id="show"[^>]*checked/);
});
test('scan results render as text and choose clears a previous password',async()=>{
  const p=await page({networks:[{ssid:'<img>',rssi:-40,open:false,supported:true},{ssid:'Enterprise',rssi:-50,supported:false}]});
  assert.match(p.nodes.networks.children[0].children[0].textContent,/<img>/);
  p.nodes.password.value='old-secret';p.nodes.networks.children[0].children[1].click();
  assert.equal(p.nodes.ssid.value,'<img>');assert.equal(p.nodes.password.value,'');assert.equal(p.nodes.password.focused,true);
  assert.equal(p.nodes.networks.children[1].children[1].disabled,true);
});
test('credential validation rejects truncation, short passwords and control bytes',async()=>{
  const p=await page();
  for(const [ssid,password] of [['','12345678'],['x'.repeat(33),'12345678'],['é'.repeat(17),'12345678'],['Home','short'],['Home','p'.repeat(64)],['Home','bad\npassword']])await p.submit(ssid,password);
  assert.equal(p.state.requests.filter(x=>x.options.method==='POST').length,0);
});
test('connecting sends the credentials once and clears the password after acceptance',async()=>{
  const p=await page();await p.submit('ExampleNetwork','Example123!');
  const post=p.state.requests.find(x=>x.options.method==='POST');
  assert.deepEqual(JSON.parse(post.options.body),{action:'connect',ssid:'ExampleNetwork',password:'Example123!'});
  assert.equal(p.nodes.password.value,'');assert.doesNotMatch(p.nodes.message.textContent,/Example123/);
});
test('saved networks connect without disclosing a password and forgetting requires confirmation',async()=>{
  const p=await page({profiles:['ExampleNetwork']});const row=p.nodes.saved.children[0];
  await row.children[1].click();await settle();
  let posts=p.state.requests.filter(x=>x.options.method==='POST');assert.deepEqual(JSON.parse(posts[0].options.body),{action:'saved',index:1});
  row.children[2].click();await settle();assert.equal(p.state.requests.filter(x=>x.options.method==='POST').length,1);
  p.state.confirm=true;row.children[2].click();await settle();posts=p.state.requests.filter(x=>x.options.method==='POST');
  assert.deepEqual(JSON.parse(posts[1].options.body),{action:'forget',index:1});
});
test('busy connections block duplicate joins while setup recovery remains available',async()=>{
  const p=await page({busy:true});assert.equal(p.nodes.connect.disabled,true);assert.equal(p.nodes.scan.disabled,true);
  await p.submit('Home','Example123!');assert.equal(p.state.requests.filter(x=>x.options.method==='POST').length,0);
  p.events['setup:click']();await settle();assert.equal(JSON.parse(p.state.requests.find(x=>x.options.method==='POST').options.body).action,'setup');
});
