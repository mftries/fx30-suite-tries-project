/* Gera fx30_suite/fx30_og_extras_tables.h a partir dos designs JSON (argv[2] = pasta) e confere cada byte com extracted/cpapp-b.bin. */
const fs = require('fs'), path = require('path'), crypto = require('crypto');
const dir = process.argv[2] || path.join(__dirname, 'fx30_suite_src', 'og_extras');
const img = fs.readFileSync(path.join(__dirname, 'extracted', 'cpapp-b.bin')), BASE = 0x108000;
const sha = crypto.createHash('sha256').update(img).digest('hex');
const J = f => JSON.parse(fs.readFileSync(path.join(dir, f)));
const hd = J('hdmi32_fx30_601.json'), cv = J('ddxbase_fx30_cave_v1.json'), cm = J('ddxbase_fx30_commit_v1.json');
const at = (a, n) => img.subarray(a - BASE, a - BASE + n);
for (const d of [hd, cv, cm]) {
  if (d.artifact_sha256 !== sha) throw new Error(d.design + ': firmware diferente');
  for (const s of d.sites) { const o = Buffer.from(s.old, 'hex'); if (!at(+s.ram_address, o.length).equals(o) || s.new.length !== s.old.length) throw new Error('site ' + s.ram_address); }
  for (const g of d.guards) { const o = Buffer.from(g.bytes, 'hex'); if (!at(+g.ram_address, o.length).equals(o)) throw new Error('guard ' + g.ram_address); }
}
const c0 = +cv.sites[0].ram_address;
cv.sites.forEach((s, i) => { if (+s.ram_address !== c0 + i * 4 || s.old !== '00000000') throw new Error('cave nao contigua'); });
const arr = h => '{ ' + [...Buffer.from(h, 'hex')].map(x => '0x' + x.toString(16).padStart(2, '0')).join(', ') + ' }';
const site = s => `    { ${s.ram_address}u, ${s.old.length / 2}u, ${arr(s.old)}, ${arr(s.new)} },`;
const guard = g => `    { ${g.ram_address}u, ${g.bytes.length / 2}u, ${arr(g.bytes)} },`;
const cave = cv.sites.map(s => s.new).join('');
/* A tabela de encaixe entra antes do desvio que passa a consulta-la. As guardas HDMI repetem bytes dos proprios sites: ex_check ja confere site a site. */
const order = ['0x1e2d40', '0x1e2cec', '0x1e322a', '0x1284e6', '0x128c9c', '0x129462'];
const hs = order.map(a => hd.sites.find(s => s.ram_address === a));
if (hs.some(s => !s) || hs.length !== hd.sites.length) throw new Error('sites HDMI');
/* Cada guarda HDMI vira so os bytes que nenhum site altera. */
const inSite = a => hd.sites.some(s => a >= +s.ram_address && a < +s.ram_address + s.old.length / 2);
const hg = [];
for (const g of hd.guards) {
  const b = Buffer.from(g.bytes, 'hex'); let i = 0;
  while (i < b.length) {
    if (inSite(+g.ram_address + i)) { i++; continue; }
    let j = i; while (j < b.length && !inSite(+g.ram_address + j)) j++;
    hg.push({ ram_address: '0x' + (+g.ram_address + i).toString(16), bytes: b.subarray(i, j).toString('hex') }); i = j;
  }
}
fs.writeFileSync(path.join(__dirname, 'fx30_suite', 'fx30_og_extras_tables.h'), `/* SPDX-License-Identifier: GPL-3.0-only
 * Gerado por gen_og_extras.js. Nao editar.
 * Dados de https://github.com/ArcaneLantern/fx30-open-gate-test (Copyright (C) 2026 Arcane Lantern; termos em NOTICE):
 *   hdmi32_fx30_601, por gudelgado1 (PR 38)
 *   ddxbase_fx30_v1, por Maximapple (PR 35)
 * Alvo: ILME-FX30 6.01, cpapp-b.bin sha256 ${sha} */
#pragma once
#include <stdint.h>
struct ex_site  { uint32_t address; uint32_t len; uint8_t stock[44], changed[44]; };
struct ex_guard { uint32_t address; uint32_t len; uint8_t bytes[16]; };
#define DDX_CAVE_ADDR ${'0x' + c0.toString(16)}u
#define DDX_CAVE_LEN  ${cave.length / 2}u
static const uint8_t ddx_cave[DDX_CAVE_LEN] = ${arr(cave)};
static const struct ex_guard ddx_guards[] = {
${[...cv.guards, ...cm.guards].map(guard).join('\n')}
};
static const struct ex_site ddx_commit[] = {
${cm.sites.map(site).join('\n')}
};
static const struct ex_guard hdmi32_guards[] = {
${hg.map(guard).join('\n')}
};
static const struct ex_site hdmi32_sites[] = {
${hs.map(site).join('\n')}
};
`);
console.log('OK', 'cave', cave.length / 2, 'B, commits', cm.sites.length, ', hdmi', hs.length, 'sites /', hg.length, 'guardas');
