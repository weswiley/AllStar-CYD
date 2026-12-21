// Exercise the installer with synthetic serial responses. No serial port is opened.
const assert=require('node:assert/strict'),fs=require('node:fs'),vm=require('node:vm');
const code=fs.readFileSync('web/install.js','utf8').replace(/^import .*$/m,'');
async function run(mode,scenario='ok'){
 const el={'#start':{},'#status':{},'#consent':{checked:true},'progress':{},'input[name=mode]:checked':{value:mode}};
 const manifest=JSON.parse(fs.readFileSync('docs/manifest.json'));
 const hash=Object.values(manifest).slice(1).map(x=>x.md5);
 const writes=[];
 class ESPLoader{
  chip={CHIP_NAME:scenario==='chip'?'ESP32-S3':'ESP32-C5'};
  async main(){} async after(){}
  async getSecurityInfo(){return {flashCryptCnt:0,parsedFlags:{SECURE_BOOT_EN:scenario==='secure'}}}
  async detectFlashSize(){return scenario==='size'?'4MB':'16MB'}
  async flashMd5sum(addr){return scenario==='partition'?'bad':hash[[8192,32768,57344,65536].indexOf(addr)]}
  async writeFlash(opts){assert.equal(opts.eraseAll,false);for(const f of opts.fileArray)writes.push(f.address)}
 }
 const context={ESPLoader,Transport:class{async disconnect(){}},crypto:require('node:crypto').webcrypto,Uint8Array,
 window:{isSecureContext:true},navigator:{serial:{requestPort:async()=>({})}},
 document:{querySelector:q=>el[q],querySelectorAll:()=>[],addEventListener(){}},
 fetch:async path=>({ok:true,json:async()=>manifest,arrayBuffer:async()=>scenario==='corrupt'?new Uint8Array(8):fs.readFileSync('docs/'+path.slice(2))})};
 vm.runInNewContext(code,context);
 await el['#start'].onclick();
 assert.deepEqual(writes,scenario==='ok'?(mode==='first'?[8192,32768,57344,65536]:[65536]):[]);
 assert.match(el['#status'].textContent,scenario==='ok'?/^Verified/:/^Stopped/);
}
(async()=>{await run('first');await run('update');for(const s of ['chip','size','partition','secure','corrupt'])await run('update',s);console.log('7 simulated installer checks passed')})().catch(e=>{console.error(e);process.exitCode=1});
