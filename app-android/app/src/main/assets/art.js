// Desenhos e ícones das telas, tirados do desenho do Ecofy aprovado pelo Cléo (27/12/2026).
"use strict";
const paths = {
logo:'M3 10v4M8 5v14M13 2v20M18 6v12M23 10v4',
arrow:'M4 12h16m-7-7 7 7-7 7',back:'M20 12H4m7-7-7 7 7 7',next:'m9 5 7 7-7 7',
clock:'M21 12a9 9 0 1 1-18 0 9 9 0 1 1 18 0M12 7v5l3 2',
moon:'M21 14A9 9 0 0 1 10 3a9 9 0 1 0 11 11Z',phone:'M7 2h10q2 0 2 2v16q0 2-2 2H7q-2 0-2-2V4q0-2 2-2M11 19h2',
air:'M3 4h18q1 0 1 2v6q0 1-1 1H3q-1 0-1-1V6q0-2 1-2M5 10h14M8 16q0 4-3 4M12 16v5m4-5q0 4 3 4',
wifi:'M2 8a16 16 0 0 1 20 0M5 12a11 11 0 0 1 14 0M8 16a6 6 0 0 1 8 0M12 20h.01',
upload:'M12 16V3m-5 5 5-5 5 5M3 15v4q0 2 2 2h14q2 0 2-2v-4',
check:'m5 12 5 5L20 7',plus:'M5 12h14M12 5v14',minus:'M5 12h14',
refresh:'M21 4v6h-6m-12 10v-6h6M4 9a9 9 0 0 1 17 1M3 14a9 9 0 0 0 17 1',
key:'M10 14a5 5 0 1 1-2-2L18 2h4v4l-2 2h-3v3h-3Z',
eye:'M2 12Q12-3 22 12 12 27 2 12M15 12a3 3 0 1 1-6 0 3 3 0 1 1 6 0',
file:'M5 2h9l5 5v15H5zM14 2v6h5M9 13h6M9 17h4',
warn:'M11 4q1-2 2 0l9 15q1 2-1 2H3q-2 0-1-2ZM12 10v4m0 3h.01',
timer:'M20 14a8 8 0 1 1-16 0 8 8 0 1 1 16 0M10 2h4m-2 0v4m6 2 2-2m-8 8 3-3',
home:'M3 10l9-8 9 8v11h-6v-7H9v7H3Z',more:'M4 12h.5m7.2 0h.6m7.2 0h.5M6 12a2 2 0 1 1-4 0 2 2 0 1 1 4 0m8 0a2 2 0 1 1-4 0 2 2 0 1 1 4 0m8 0a2 2 0 1 1-4 0 2 2 0 1 1 4 0',
door:'M5 21V3h14v18M2 21h20m-7-9h.5',open:'M4 21V3h14v18m-14-18 10 3v16L4 20m7-7h.1M18 21h4',
bolt:'M14 2 4 14h7l-1 8 10-13h-7Z',battery:'M3 6h15q1 0 1 1v10q0 1-1 1H3q-1 0-1-1V7q0-1 1-1M22 10v4M6 10v4m4-4v4m4-4v4',
settings:'M3 6h5m4 0h9M3 18h10m4 0h4M8 3h4v6H8zM13 15h4v6h-4z',
info:'M21 12a9 9 0 1 1-18 0 9 9 0 1 1 18 0M12 11v5m0-9v.4',
edit:'M4 16 17 3l4 4L8 20l-5 1zM14 6l4 4',x:'M5 5l14 14M19 5 5 19',hub:'M3 18h18v4H3zM6 9q6-6 12 0m-9 3q3-3 6 0m-3 3h.01',
bluetooth:'M5 6l12 12-6 4V2l6 4L5 18'
};
const ic = (k, w = 20, cls = "") => `<svg class="${cls}" width="${w}" height="${w}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="${k === "logo" ? 3.1 : 1.85}" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="${paths[k]}"/></svg>`;
const brand = `<div class="brand"><svg width="29" height="29" viewBox="0 0 32 32" aria-hidden="true"><path d="M4 27Q-3 2 30 2Q32 30 8 28l13-17Z" fill="currentColor"/><path d="M3 30 20 12" stroke="currentColor" stroke-width="2.4" stroke-linecap="round"/></svg>Ecofy</div>`;

// casa (tela Casa) ou porta (tela do sensor; aberta mostra a luz pela fresta)
function art(door = false, open = false) {
  const plant = `<path d="M22 129Q-2 90 16 89Q30 92 30 126Q28 75 42 79T32 129Q52 87 51 106T32 134Z" fill="#a8d588"/><path d="M14 126h32l-4 24H18Z" fill="#ffcf8b"/>`;
  const leaf = open
    ? `<path d="M61 150V26h68v124" fill="#ffe4a6"/><path d="M61 150V26l40 14v122Z" fill="#629c7f" stroke="#aad4aa"/><path stroke="#fff2bf" stroke-width="5" stroke-linecap="round" d="M93 98l-9-3"/>`
    : `<path d="M61 150V26h68v124" fill="#629c7f"/><path d="M68 33h53v53H68zm0 63h53v46H68z" fill="#45846b" stroke="#aad4aa"/><path stroke="#fff2bf" stroke-width="5" stroke-linecap="round" d="M121 91h-12"/>`;
  const inside = door
    ? `<path d="M50 150V16h90v134" fill="#9ed5ad"/><path d="M57 150V23h76v127" fill="#16473c"/>${leaf}<path d="M12 150h165" stroke="#b2e2b0"/><rect x="${open ? 142 : 126}" y="29" width="10" height="22" rx="4" fill="#fcffed"/><circle cx="${open ? 147 : 131}" cy="35" r="2.2" fill="#149969"/><path d="M${open ? 160 : 145} 33q6 7 0 14m6-19q11 12 0 24" stroke="${open ? "#ffc98b" : "#b4ef9e"}" stroke-width="2" fill="none" stroke-linecap="round"/>${plant}`
    : `<circle cx="140" cy="49" r="20" fill="#ffda93"/><path d="M0 160Q90 62 121 80T184 55V160" fill="#508e71"/><path d="M26 160Q110 120 184 89V160" fill="#80b089"/><path d="M50 139V82l42-35 41 35v57" fill="#fff3ce"/><path d="M132 139V82L92 47h47l40 35v57" fill="#99c49d"/><path d="M39 86l53-46h47l51 46h-56L92 52 52 86Z" fill="#193f36"/><path d="M92 40h47l51 46h-50Z" fill="#427760"/><path d="M99 46h37l37 33h-39Z" fill="#285346" stroke="#85b39b"/><path d="M111 46l36 33m-23-33 36 33m-49-22h37m-26 11h39" fill="none" stroke="#85b39b"/><path d="M64 139V96h26v43M99 96h22v24H99zM142 95h24v26h-24z" fill="#1c5847"/><path d="M103 99h14v17h-14zM146 98h16v19h-16z" fill="#ffc877"/><circle cx="84" cy="118" r="2" fill="#ffd694"/><path d="M0 159Q95 123 184 140v20" fill="#77ac7d"/><path d="M0 160Q125 161 184 117V160" fill="#38775c"/><ellipse cx="32" cy="106" rx="15" ry="33" fill="url(#sun)"/><path d="M32 146v-42m0 18-8-8m8-1 6-6" stroke="#34694c" stroke-width="2"/><path d="M112 160q4-35 29-26 12-22 30-4 10-2 16 5v25" fill="#a5ce86"/><path d="M32 51q6-3 10 3 2-7 10-8m5-17q5-1 8 3 2-5 7-5" stroke="#eaf5d6" fill="none" stroke-width="2"/>`;
  return `<svg class="art" width="${door ? 153 : 184}" height="${door ? 169 : 154}" viewBox="0 0 184 160" aria-hidden="true"><defs><linearGradient id="sun" x2=".3" y2="1"><stop stop-color="#e3f5b8"/><stop offset="1" stop-color="#73b890"/></linearGradient></defs><circle cx="110" cy="92" r="79" fill="#ffffff08"/><circle cx="110" cy="92" r="67" fill="#ffffff0a"/>${inside}</svg>`;
}
function sensorArt() {
  return `<svg width="100%" height="250" viewBox="0 0 350 290" role="img" aria-label="Botão central do sensor"><defs><linearGradient id="sensor"><stop stop-color="#fff"/><stop offset="1" stop-color="#e1ebe6"/></linearGradient></defs><circle cx="175" cy="145" r="139" fill="var(--light)"/><circle cx="175" cy="145" r="114" fill="none" stroke="#6da387" stroke-dasharray="4 7"/><g transform="rotate(15 175 145)"><rect x="104" y="54" width="96" height="202" rx="30" fill="#96b5a6"/><rect x="108" y="44" width="96" height="202" rx="30" fill="url(#sensor)"/><rect x="218" y="85" width="35" height="122" rx="15" fill="#96b5a6"/><rect x="222" y="76" width="35" height="122" rx="15" fill="url(#sensor)"/><circle cx="156" cy="83" r="11" fill="#c3e3ff"/><circle cx="156" cy="83" r="5" fill="#2b83ff"/><circle cx="156" cy="147" r="38" fill="none" stroke="#159c6a" stroke-dasharray="5 4"/><circle cx="156" cy="147" r="27" fill="#fff" stroke="#b5cbbf"/><text x="156" y="154" font-size="19" fill="#155338" font-weight="650" text-anchor="middle">5 s</text></g></svg>`;
}
