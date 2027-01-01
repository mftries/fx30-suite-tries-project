/* Gera <pasta>/fx30_q_tables.h (foco 3:2, Full HD do 6K, ruido, bitrate) a partir de fx30_suite_src/q1314 e confere cada byte no firmware 6.01. */
const fs=require('fs'),path=require('path'),crypto=require('crypto');const S=path.join(__dirname,'fx30_suite_src','q1314'),DST=path.join(__dirname,process.argv[2]);
const im=fs.readFileSync(path.join(__dirname,'extracted','cpapp-b.bin')),BASE=0x108000,at=(a,n)=>im.subarray(a-BASE,a-BASE+n),need=(c,m)=>{if(!c)throw new Error(m)};
need(crypto.createHash('sha256').update(im).digest('hex')==='2877ba56332e9157bfea7610b2ac8561e6edfbea9c26ff8bafa0531f8fe3a247','firmware');
const arr=b=>'{ '+[...b].map(x=>'0x'+x.toString(16).padStart(2,'0')).join(', ')+' }',hx=a=>'0x'+a.toString(16);
const site=([a,o,n])=>{need(o.length===n.length&&o.length<=44&&!o.equals(n),'site '+hx(a));need(at(a,o.length).equals(o),'fabrica '+hx(a));return `    { ${hx(a)}u, ${o.length}u, ${arr(o)}, ${arr(n)} },`};
const guard=([a,b])=>{need(b.length<=16&&at(a,b.length).equals(b),'guarda '+hx(a));return `    { ${hx(a)}u, ${b.length}u, ${arr(b)} },`};
const H=s=>Buffer.from(s,'hex');
/* foco 1: registros do controlador; junta palavras vizinhas em trechos de ate 44 bytes */
const z=JSON.parse(fs.readFileSync(S+'/zafrec.json')),zs=[];
for(const [a,o,n] of z.words){if(o===n)continue;const l=zs[zs.length-1];
 if(l&&a+4-l[0]<=44){const L=a+4-l[0],b=Buffer.from(at(l[0],L)),c=Buffer.from(b);l[2].copy(c);H(n).copy(c,L-4);l[1]=b;l[2]=c}else zs.push([a,H(o),H(n)])}
for(const [a,o,n] of z.words){const s=zs.find(s=>a>=s[0]&&a<s[0]+s[1].length);need(s?s[2].subarray(a-s[0],a-s[0]+4).equals(H(n)):o===n,'zafrec '+hx(a))}
/* foco 2: rotina no espaco livre + 3 desvios */
const cave=fs.readFileSync(S+'/focus.bin');need(cave.length===76&&at(0xb79bf0,92).every(x=>!x),'espaco livre');
const mk=(pc,to)=>{const i=to-pc-4,s=i<0?1:0,u=i>>>0,b=Buffer.alloc(4),j1=((u>>>23&1)^s)^1,j2=((u>>>22&1)^s)^1;b.writeUInt16LE(0xf000|s<<10|(u>>>12&0x3ff),0);b.writeUInt16LE(0x9000|j1<<13|j2<<11|(u>>>1&0x7ff),2);return b};
const cm=[[0x8f7fac,0xb79c00],[0x8f7eac,0xb79c24],[0x8f7f90,0xb79c38]].map(([a,to])=>[a,Buffer.from(at(a,4)),mk(a,to)]);
const bw=(w,pc)=>{const h=w.readUInt16LE(0),l=w.readUInt16LE(2),s=h>>10&1,j1=l>>13&1,j2=l>>11&1;need((h>>11)===0x1e&&(l&0xd000)===0x9000,'nao e b.w');let i=(s<<24)|((j1^s^1)<<23)|((j2^s^1)<<22)|((h&0x3ff)<<12)|((l&0x7ff)<<1);if(s)i-=1<<25;return pc+4+i};
need(mk(0xb79c32,0x8f7eb2).equals(cave.subarray(0x32,0x36))&&mk(0xb79c48,0x8f7f94).equals(cave.subarray(0x48,0x4c)),'codificador x montador');
need(bw(cm[0][2],0x8f7fac)===0xb79c00&&bw(cm[1][2],0x8f7eac)===0xb79c24&&bw(cm[2][2],0x8f7f90)===0xb79c38,'destino dos desvios');
need(bw(cave.subarray(0x32,0x36),0xb79c32)===0x8f7eb2&&bw(cave.subarray(0x48,0x4c),0xb79c48)===0x8f7f94,'volta dos desvios');
const cg=cm.flatMap(([a])=>[[a-8,at(a-8,8)],[a+4,at(a+4,8)]]).filter(([a,b])=>!cm.some(c=>c[0]<a+b.length&&a<c[0]+4));
/* Full HD do 6K (gudelgado1) e reducao de ruido (nr-menu) */
const hd=[0xa7c2b8,0xa7c2bc,0x46bd9c,0x46bda0].map((a,i)=>[a,H(i&1?'4ff43261':'4ff43266'),H(i&1?'4ff40261':'4ff40266')]);
const hg=[[0xcb57c0,at(0xcb57c0,12)],[0xa7c2a8,H('4ff402664ff40261')],[0x46bd78,H('4ff402664ff40261')]];
const nr=[[0x46c752,'032a','0122'],[0x343fe2,'f1b1','0121'],[0x3443a4,'8a5c','0022'],[0x491388,'515a','c9b2']].map(([a,o,n])=>[a,H(o),H(n)]);
const ng=nr.flatMap(([a])=>[[a-8,at(a-8,8)],[a+2,at(a+2,8)]]);
/* bitrate (Maximapple, PR 36): av-cam.bin */
const hb=JSON.parse(fs.readFileSync(S+'/hbr.json')),lo=0x390000,hi=0x3ce000;need(hb.patches.length===160,'hbr');
const val=[],vi=(o,n)=>{const k=o+n;let i=val.findIndex(v=>v[0]+v[1]===k&&v[0].length===o.length);if(i<0){i=val.length;val.push([o,n])}return i};
const hs=hb.patches.map(p=>{need(p.binary==='av-cam.bin'&&+p.file_off>=lo&&+p.file_off+p.old.length/2<=hi&&!p.code&&p.old.length===p.new.length,'hbr '+p.file_off);return[+p.file_off,vi(p.old,p.new)]}).sort((a,b)=>a[0]-b[0]);
/* guarda = valor cujo novo e igual ao de fabrica */
const hh=fs.readFileSync(S+'/expected_mp_hbr_fx30_v1.h','utf8');let ng2=0;
for(const m of hh.slice(0,hh.indexOf('mp_lm[')).matchAll(/\{\s*(0x[0-9a-f]+),\s*(\d+),\s*([01]),\s*\{([^}]*)\},\s*\{([^}]*)\}/g)){const L=+m[2],q=s=>s.match(/0x[0-9a-f]+/g).slice(0,L).map(x=>(+x).toString(16).padStart(2,'0')).join('');
 if(+m[3]){const s=hs.find(x=>x[0]===+m[1]);need(s&&val[s[1]][0]===q(m[4])&&val[s[1]][1]===q(m[5]),'hbr: header x json '+m[1]);continue}
 ng2++;for(let i=0;i<L;i+=8){const h=q(m[4]).slice(i*2,i*2+16);hs.push([+m[1]+i,vi(h,h)])}}
need(ng2===43,'guardas hbr '+ng2);hs.sort((a,b)=>a[0]-b[0]);need(val.length<256,'valores');
const pad=h=>{const b=Buffer.alloc(8);H(h).copy(b);return arr(b)};
fs.writeFileSync(path.join(DST,'fx30_q_tables.h'),`/* SPDX-License-Identifier: GPL-3.0-only
 * Gerado por gen_q1314.js. Nao editar.
 * Baseado no trabalho de Arcane Lantern, https://github.com/ArcaneLantern (Copyright (C) 2026; termos em NOTICE, secao 7). Modificado para esta suite:
 *   zafrec (Maximapple, Himpq) e focus32: foco no lugar certo em 3:2; hd1080pos: gudelgado1; nr-menu: Arcane Lantern; bitrate: Maximapple (PR 36) */
#pragma once
#include <stdint.h>
#define FOC_CAVE_ADDR 0xb79c00u
#define FOC_CAVE_LEN  76u
static const uint8_t foc_cave[FOC_CAVE_LEN] = ${arr(cave)};
static const struct ex_guard foc_guards[] = {
${[[0xb79bf0,Buffer.alloc(16)],...cg].map(guard).join('\n')}
};
static const struct ex_site foc_commit[] = {
${cm.map(site).join('\n')}
};
static const struct ex_guard zaf_guards[] = {
${z.guards.filter((g,i)=>z.guards.findIndex(h=>h[0]===g[0])===i).map(([a,b])=>guard([a,H(b)])).join('\n')}
};
static const struct ex_site zaf_sites[] = {
${zs.map(site).join('\n')}
};
/* a primeira guarda e a tabela do sensor em 16:9: so exigida para LIGAR */
static const struct ex_guard hd6_guards[] = {
${hg.map(guard).join('\n')}
};
static const struct ex_site hd6_sites[] = {
${hd.map(site).join('\n')}
};
static const struct ex_guard nr_guards[] = {
${ng.map(guard).join('\n')}
};
static const struct ex_site nr_sites[] = {
${nr.map(site).join('\n')}
};
struct hbr_val { uint8_t len, stock[8], changed[8]; };
static const struct hbr_val hbr_vals[] = {
${val.map(([o,n])=>`    { ${o.length/2}, ${pad(o)}, ${pad(n)} },`).join('\n')}
};
struct hbr_ref { uint32_t off; uint8_t v; };
static const struct hbr_ref hbr_sites[] = {
${hs.map(([a,v])=>`    { ${hx(a)}u, ${v} },`).join('\n')}
};
`);
fs.writeFileSync(path.join(S,'hbr_sites.json'),JSON.stringify(hs.map(([a,v])=>[a,...val[v]])));
console.log('zafrec',zs.length,'trechos | nr',nr.length,'| hd',hd.length,'| bitrate',hs.length,'sites,',val.length,'valores | guardas hbr:',ng2);
