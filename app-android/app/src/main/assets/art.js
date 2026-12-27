// Desenhos e ícones das telas, tirados do layout aprovado pelo Cléo (27/12/2026).
"use strict";
const paths={
menu:'M12 5h.01M12 12h.01M12 19h.01',
pen:'M4 20l1-5L16 4l4 4L9 19l-5 1',
logo:'M3 10v4M8 5v14M13 2v20M18 6v12M23 10v4',
grid:'M3 3h7v7H3zM14 3h7v7h-7zM3 14h7v7H3zM14 14h7v7h-7z',
phone:'M7 2h10q2 0 2 2v16q0 2-2 2H7q-2 0-2-2V4q0-2 2-2M11 19h2',
expand:'M4 10V4h6M14 4h6v6M20 14v6h-6M10 20H4v-6',
moon:'M21 14A9 9 0 0 1 10 3a9 9 0 1 0 11 11Z',
arrow:'M4 12h16m-7-7 7 7-7 7',back:'M20 12H4m7-7-7 7 7 7',next:'m9 5 7 7-7 7',
clock:'M21 12a9 9 0 1 1-18 0 9 9 0 1 1 18 0M12 7v5l3 2',
air:'M3 4h18q1 0 1 2v6q0 1-1 1H3q-1 0-1-1V6q0-2 1-2M5 10h14M8 16q0 4-3 4M12 16v5m4-5q0 4 3 4',
wifi:'M2 8a16 16 0 0 1 20 0M5 12a11 11 0 0 1 14 0M8 16a6 6 0 0 1 8 0M12 20h.01',
upload:'M12 16V3m-5 5 5-5 5 5M3 15v4q0 2 2 2h14q2 0 2-2v-4',
search:'M17 10a7 7 0 1 1-14 0 7 7 0 1 1 14 0m-2 5 6 6',
check:'m5 12 5 5L20 7',plus:'M5 12h14M12 5v14',minus:'M5 12h14',
refresh:'M21 4v6h-6m-12 10v-6h6M4 9a9 9 0 0 1 17 1M3 14a9 9 0 0 0 17 1',
key:'M10 14a5 5 0 1 1-2-2L18 2h4v4l-2 2h-3v3h-3Z',
eye:'M2 12Q12-3 22 12 12 27 2 12M15 12a3 3 0 1 1-6 0 3 3 0 1 1 6 0',
file:'M5 2h9l5 5v15H5zM14 2v6h5M9 13h6M9 17h4',
warn:'M11 4q1-2 2 0l9 15q1 2-1 2H3q-2 0-1-2ZM12 10v4m0 3h.01',
door:'M5 21V3h14v18M2 21h20M15 12h.01',press:'M12 15a3 3 0 1 0 0-6 3 3 0 0 0 0 6M21 12a9 9 0 1 1-18 0 9 9 0 1 1 18 0',
bt:'m7 7 10 10-5 4V3l5 4L7 17',
timer:'M20 14a8 8 0 1 1-16 0 8 8 0 1 1 16 0M10 2h4m-2 0v4m6 2 2-2m-8 8 3-3'
}
const ic=(k,w=20,cls='')=>`<svg class="${cls}" width="${w}" height="${w}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="${k=='logo'?3.1:1.85}" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="${paths[k]}"/></svg>`,icon=k=>`<span class="icon">${ic(k,22)}</span>`;
const brand=`<div class="brand">${ic('logo',26)}EchoFi</div>`

function scene(open=false){
let a=open?'#ffbf6c':'#60fcd5',id=open?'o':'c'
return `<svg role="img" aria-label="Porta ${open?'aberta':'fechada'}" width="${open?184:346}" height="${open?184:296}" viewBox="${open?'0 0 340 278':'0 0 340 278'}">
<defs>
<radialGradient id="g${id}"><stop stop-color="${a}" stop-opacity=".27"/><stop offset="1" stop-color="${a}" stop-opacity="0"/></radialGradient>
<linearGradient id="d${id}" x2=".9" y2="1"><stop stop-color="${open?'#50858a':'#4ba6a3'}"/><stop offset="1" stop-color="#17364a"/></linearGradient>
<linearGradient id="f${id}" x2="0" y2="1"><stop stop-color="${a}" stop-opacity=".52"/><stop offset="1" stop-color="${a}" stop-opacity="0"/></linearGradient>
</defs>
<ellipse cx="170" cy="140" rx="166" ry="135" fill="url(#g${id})"/>
<g fill="none" stroke="${a}" opacity=".14"><circle cx="170" cy="137" r="123" stroke-dasharray="3 6"/><circle cx="170" cy="137" r="102"/></g>
<path d="M12 222H328M39 232H300M69 245H278" stroke="#406071" opacity=".6"/>
<path fill="url(#f${id})" d="M119 222H221L277 271H${open?116:63}Z"/>
<path fill="#0a1b28" stroke="#69949a" stroke-width="1.5" d="M110 222V42h120v180Z"/>
<path fill="url(#d${id})" d="M110 222V42h120l-7 7H117v173Z"/>
<path fill="${open?'#ffda90':'#102b39'}" d="M119 51h102v171H119z"/>
${open?'<path fill="#ffedbd" d="M120 51h101v32L120 200Z"/>':''}
<g transform="${open?'matrix(.69 .22 0 1 37 -26)':''}">
<path fill="url(#d${id})" stroke="#7bcabe" d="M120 52h100v168H120Z"/>
<path d="M132 65h76v63h-76zM132 141h76v66h-76z" fill="#0c2735" opacity=".35" stroke="#8bdfd2"/>
<path d="M133 127V66h74m-74 140v-64h74" fill="none" stroke="#123844" stroke-width="3"/>
<circle cx="204" cy="135" r="6" fill="#0b2534"/><path d="M204 134h-15" stroke="#e1fffa" stroke-width="5" stroke-linecap="round"/>
</g>
<g transform="translate(216 65)"><circle r="33" fill="url(#g${id})"/><rect x="-6" y="-11" width="12" height="23" rx="4" fill="#e0f6ef"/><circle r="2.5" fill="#05af91"/><path d="M14-8q7 8 0 16M20-14q13 14 0 28M26-20q19 20 0 40" stroke="${a}" fill="none" stroke-width="2.5" stroke-linecap="round"/></g>
<g fill="#398b83"><path d="M74 198Q42 169 47 149Q74 159 74 198"/><path fill="#56b8a5" d="M74 199Q61 157 79 134Q94 157 74 199"/><path d="M73 198Q76 169 100 164Q98 188 73 198"/><path fill="#26655f" d="M75 200Q64 177 40 179Q46 199 75 200"/></g>
<path fill="url(#d${id})" d="M55 194h37l-5 28H60Z"/><path stroke="#8bc5bf" d="M55 194h37"/>
<path fill="#bdece7" d="M62 69q-3 20 18 18A15 15 0 1 1 62 69M268 138l2 6 6 2-6 2-2 6-2-6-6-2 6-2ZM91 32l1 4 4 1-4 1-1 4-1-4-4-1 4-1Z"/>
<g fill="${a}"><circle cx="91" cy="107" r="2"/><circle cx="263" cy="45" r="2"/><circle cx="296" cy="114" r="1.5"/><circle cx="49" cy="116" r="1.5"/></g></svg>`}
function batteries(){return `<svg width="346" height="175" viewBox="0 0 346 175" aria-label="Duas pilhas" role="img"><defs><radialGradient id="halo"><stop stop-color="#34ecbd" stop-opacity=".24"/><stop offset="1" stop-color="#34ecbd" stop-opacity="0"/></radialGradient><linearGradient id="metal"><stop stop-color="#376273"/><stop offset=".36" stop-color="#88afbd"/><stop offset="1" stop-color="#284653"/></linearGradient><linearGradient id="top"><stop stop-color="#168d83"/><stop offset=".36" stop-color="#8affd8"/><stop offset="1" stop-color="#209785"/></linearGradient></defs>
<ellipse cx="173" cy="85" rx="156" ry="88" fill="url(#halo)"/>
<g fill="none" stroke="#5de9c3" stroke-linecap="round"><circle opacity=".22" cx="173" cy="85" r="79" stroke-dasharray="3 6"/><path stroke-width="2.5" d="M99 112Q78 66 121 32m-16 1 16-1-3 16m130 10q20 46-23 80m16-1-16 1 3-16"/></g>
${[0,1].map(i=>`<g transform="rotate(18 173 85) translate(${i?180:127} ${i?39:21})"><rect x="14" width="17" height="12" rx="4" fill="#c3e1e5"/><rect y="8" width="44" height="106" rx="7" fill="url(#metal)"/><path fill="url(#top)" d="M0 16q0-8 8-8h28q8 0 8 8v30H0Z"/><path stroke="#183c46" stroke-width="3" d="M15 27h14m-7-7v14M15 98h14"/><path stroke="#123542" stroke-width="4" d="M0 46h44"/></g>`).join('')}</svg>`}
function pairing(){return `<svg width="346" height="150" viewBox="0 0 346 150" role="img" aria-label="Celular pareando com o sensor"><defs><radialGradient id="ph"><stop stop-color="#34ecbd" stop-opacity=".24"/><stop offset="1" stop-color="#34ecbd" stop-opacity="0"/></radialGradient><linearGradient id="pb" x2=".9" y2="1"><stop stop-color="#4ba6a3"/><stop offset="1" stop-color="#17364a"/></linearGradient></defs>
<ellipse cx="173" cy="75" rx="160" ry="75" fill="url(#ph)"/>
<rect x="62" y="18" width="62" height="114" rx="12" fill="url(#pb)" stroke="#7bcabe"/><rect x="69" y="30" width="48" height="88" rx="5" fill="#0c2735"/><path d="M87 125h12" stroke="#e1fffa" stroke-width="2.5" stroke-linecap="round"/><path d="m86 67 14 14-7 6V61l7 6-14 14" fill="none" stroke="#60fcd5" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round"/>
<path d="M144 75h58" stroke="#5de9c3" stroke-width="3" stroke-dasharray="1 11" stroke-linecap="round"/>
<path d="M214 52q-12 23 0 46M204 42q-18 33 0 66" fill="none" stroke="#5de9c3" stroke-width="2.5" stroke-linecap="round" opacity=".75"/>
<rect x="230" y="32" width="40" height="86" rx="12" fill="#e0f6ef"/><circle cx="250" cy="75" r="8" fill="#05af91"/><path d="M244 50h12" stroke="#9cc4bc" stroke-width="3" stroke-linecap="round"/><rect x="276" y="44" width="14" height="62" rx="5" fill="#88afbd"/></svg>`}
