const {chromium}=require('playwright');
(async()=>{const b=await chromium.launch();const p=await b.newPage({viewport:{width:390,height:900},deviceScaleFactor:2});
const errs=[];p.on('pageerror',e=>errs.push(e.message));p.on('dialog',d=>{errs.push('DIALOG '+d.message());d.dismiss()});
await p.goto('http://127.0.0.1:'+(process.argv[2]||8090)+'/echofi');await p.waitForTimeout(500);
await p.click('#w-scan');await p.waitForSelector('#w-list .opt');
console.log('redes:',await p.$$eval('#w-list .opt b',e=>e.map(x=>x.textContent)));
await p.click('#w-list .opt:nth-child(2)');await p.fill('#w-pass','segredo');await p.click('#w-save');await p.waitForTimeout(200);
await p.click('#a-scan');await p.waitForSelector('#a-list .opt');await p.click('#a-list .opt:nth-child(2)');
await p.click('[data-k=wait_s][data-d="30"]');await p.click('[data-k=wait_s][data-d="30"]');await p.click('[data-k=max_tries][data-d="-1"]');
require('fs').writeFileSync('/tmp/echofi-test.pem','-----BEGIN CERTIFICATE-----\n'+'A'.repeat(1300)+'\n-----END CERTIFICATE-----\n');
await p.setInputFiles('#f-pem','/tmp/echofi-test.pem');await p.waitForTimeout(400);
await p.click('#a-test');await p.waitForTimeout(500);
await p.screenshot({path:'/tmp/echofi-portal.png',fullPage:true});
await p.click('#save');await p.waitForTimeout(400);
console.log('msg:',await p.textContent('#save-msg'));console.log('erros:',errs);await b.close()})()
