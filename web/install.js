import {ESPLoader,Transport} from 'esptool-js';
const $=s=>document.querySelector(s);
const status=msg=>$('#status').textContent=msg;
const supported=!!(window.isSecureContext && navigator.serial && crypto.subtle);
let busy=false;
function sync(){
  const mode=$('input[name=mode]:checked')?.value;
  $('#start').textContent=mode==='first'?'Select port & install':mode==='update'?'Select port & upgrade':'Choose an option above';
  $('#start').disabled=busy||!supported||!mode||!$('#consent').checked;
  document.querySelectorAll('input').forEach(input=>input.disabled=busy);
}
document.addEventListener('change',event=>{
  if(event.target.name==='mode') $('#consent').checked=false;
  sync();
});
status(supported?'Ready for USB. Select your serial port when prompted.':'Use desktop Chrome or Edge over HTTPS or localhost.');
sync();

const layout=[['bootloader.bin',8192,24576],['partitions.bin',32768,4096],['boot_app0.bin',57344,8192],['firmware.bin',65536,6553600]];
async function get(name){
  const r=await fetch('./'+name,{cache:'no-store'});
  if(!r.ok) throw Error('Missing release file: '+name);
  return r;
}
async function files(){
  const manifest=await (await get('manifest.json')).json();
  if(manifest.version!=='0.20.0') throw Error('Version mismatch. Reload this page.');
  return Promise.all(layout.map(async ([name,address,max])=>{
    const data=new Uint8Array(await (await get(name)).arrayBuffer());
    const digest=new Uint8Array(await crypto.subtle.digest('SHA-256',data));
    const hash=Array.from(digest,x=>x.toString(16).padStart(2,'0')).join('');
    if(!data.length||data.length>max||data.length%4||hash!==manifest[name].sha256)
      throw Error('Image integrity check failed for '+name);
    return {data,address,md5:manifest[name].md5};
  }));
}
$('#start').onclick=async()=>{
  if(busy||!supported||!$('#consent').checked)return;
  const mode=$('input[name=mode]:checked')?.value;
  if(mode!=='first' && mode!=='update')return;
  const first=mode==='first';
  busy=true;sync();
  let transport;
  $('progress').value=0;
  try{
    const port=await navigator.serial.requestPort();
    status('Checking the release files…');
    const images=await files();
    transport=new Transport(port,false);
    const loader=new ESPLoader({transport,baudrate:460800,terminal:{clean(){},write(){},writeLine(){}}});
    status('Identifying the board…');
    await loader.main();
    if(loader.chip.CHIP_NAME!=='ESP32-C5')throw Error('Only ESP32-C5 is supported.');
    const security=await loader.getSecurityInfo();
    if(security.flashCryptCnt!==0||security.parsedFlags.SECURE_BOOT_EN||security.parsedFlags.SECURE_DOWNLOAD_ENABLE)
      throw Error('Security settings prevent this installation.');
    if(await loader.detectFlashSize()!=='16MB') throw Error('Expected 16 MB flash.');
    if(!first && await loader.flashMd5sum(32768,images[1].data.length)!==images[1].md5)
      throw Error('Upgrade stopped. The partition layout differs. Verify your board and backup before choosing New / fresh install.');
    const parts=first?images:[images[3]];
    status('Writing firmware. Keep the USB cable connected.');
    await loader.writeFlash({fileArray:parts,flashMode:'keep',flashFreq:'keep',flashSize:'keep',
      eraseAll:false,compress:true,reportProgress:(i,n,total)=>$('progress').value=90*(i+n/total)/parts.length});
    status('Verifying flash…');
    for(const p of parts) if(await loader.flashMd5sum(p.address,p.data.length)!==p.md5)
      throw Error('Flash verification failed. Keep the cable connected and retry.');
    // esptool-js 0.7.1 HardReset only releases RTS. Pulse EN with BOOT released.
    const wait=ms=>new Promise(resolve=>setTimeout(resolve,ms));
    try {
      await transport.setDTR(false);
      try {
        await transport.setRTS(true);
        await wait(120);
      } finally {
        await transport.setRTS(false);
      }
      await wait(350);
    } catch {
      $('progress').value=100;
      status('Verified. Automatic reset failed. Unplug and reconnect USB to start the board.');
      return;
    }
    $('progress').value=100;
    status('Verified. Follow the touchscreen instructions. If the screen stays black, unplug and reconnect USB.');
  }catch(e){status(e.name==='NotFoundError'?'No port selected.':'Stopped. '+e.message)}
  finally{if(transport)await transport.disconnect().catch(()=>{});busy=false;$('#consent').checked=false;sync()}
};
