const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const { execFileSync } = require('child_process');

const WORK = __dirname;
const DST = path.join(WORK, 'fx30_suite');
const ZIG = path.join(WORK, 'zig-windows-x86_64-0.13.0', 'zig.exe');
const ZIG_CACHE = path.join(WORK, '.zig-cache');
const ZIG_ENV = { ...process.env, ZIG_GLOBAL_CACHE_DIR: ZIG_CACHE, ZIG_LOCAL_CACHE_DIR: ZIG_CACHE };

// 1. Generate bt_scripts.h (exact 503B stock + exact 503B hooked)
const btStock = fs.readFileSync(path.join(DST, 'startBTCore.sh.stock'));
if (btStock.length !== 503) throw new Error('Expected 503B stock startBTCore.sh');
const shaStock = crypto.createHash('sha256').update(btStock).digest();
if (shaStock.toString('hex') !== 'e3fabc3c31bafb472b5f3e83d36c2e0c0fa5d1c717e7de64ca75b9ab0f9117b1') {
  throw new Error('Unexpected stock SHA: ' + shaStock.toString('hex'));
}
const hookBody = [
  '#!/bin/sh',
  '[ -x /setting/fx30_suited ] && /setting/fx30_suited --from-boot </dev/null >/dev/null 2>&1 &',
  '/usr/bin/btproperty.elf &',
  'while :',
  'do',
  '    pidof btproperty.elf > /tmp_bt/bsa_s_pid',
  '    invalid=`cat /tmp_bt/bsa_s_pid | grep -c "\\s"`',
  '    if [ "$invalid" = "0" ];',
  '    then',
  '        if [ -s /tmp_bt/bsa_s_pid ];',
  '        then',
  '            break',
  '        else',
  '\t    :',
  '        fi',
  '    else',
  '        :',
  '    fi',
  'done',
  '#',
].join('\n');
if (hookBody.length + 1 > 503) throw new Error('hookBody too long: ' + hookBody.length);
const btHooked = Buffer.from(hookBody + ' '.repeat(503 - hookBody.length - 1) + '\n', 'utf8');
if (btHooked.length !== 503) throw new Error('Expected 503B hooked script');
const shaHooked = crypto.createHash('sha256').update(btHooked).digest();

const hexArr = (b) => [...b].map(x => '0x' + x.toString(16).padStart(2, '0')).join(', ');
fs.writeFileSync(path.join(DST, 'bt_scripts.h'), [
  '#pragma once',
  '#include <stdint.h>',
  '#define BT_LEN 503u',
  `static const uint8_t BT_STOCK[BT_LEN] = { ${hexArr(btStock)} };`,
  `static const uint8_t SHA_BT_STOCK[32] = { ${hexArr(shaStock)} };`,
  `static const uint8_t BT_HOOKED[BT_LEN] = { ${hexArr(btHooked)} };`,
  `static const uint8_t SHA_BT_HOOKED[32] = { ${hexArr(shaHooked)} };`,
].join('\n') + '\n');
console.log(`BT_STOCK  503B sha256=${shaStock.toString('hex')}`);
console.log(`BT_HOOKED 503B sha256=${shaHooked.toString('hex')}`);

// 2. Build fx30_suited daemon
const binPath = path.join(DST, 'fx30_suited');
execFileSync(ZIG, [
  'cc', '-target', 'aarch64-linux-gnu.2.17', '-std=gnu11', '-Oz',
  '-ffunction-sections', '-fdata-sections',
  '-fno-asynchronous-unwind-tables', '-fno-unwind-tables', '-fno-ident',
  '-Wall', '-Wextra',
  '-Wl,-s', '-Wl,--gc-sections', '-Wl,-z,max-page-size=4096',
  '-Wl,--dynamic-linker=/lib/ld-linux-aarch64.so.1',
  `-I${DST}`,
  path.join(DST, 'fx30_suited.c'),
  path.join(DST, 'og_usb_ssd.c'),
  path.join(DST, 'fx30_raw_mod.c'),
  '-lpthread', '-ldl', '-o', binPath,
], { stdio: 'inherit', env: ZIG_ENV });

const rawBuf = fs.readFileSync(binPath);
console.log(`BUILT fx30_suited: ${rawBuf.length} B`);

function lzssCompress(src) {
  const out = []; let i = 0;
  while (i < src.length) {
    const fi = out.length; out.push(0); let fl = 0;
    for (let bit = 0; bit < 8 && i < src.length; bit++) {
      let bl = 0, bd = 0;
      const ml = Math.min(18, src.length - i), mp = Math.max(0, i - 4096);
      if (ml >= 3) {
        const b0 = src[i], b1 = src[i + 1], b2 = src[i + 2];
        for (let p = i - 1; p >= mp; p--) {
          if (src[p] === b0 && src[p + 1] === b1 && src[p + 2] === b2) {
            let l = 3; while (l < ml && src[p + l] === src[i + l]) l++;
            if (l > bl) { bl = l; bd = i - p; if (l === ml) break; }
          }
        }
      }
      if (bl >= 3) { fl |= (1 << bit); const t = ((bd - 1) << 4) | (bl - 3); out.push(t & 0xff, (t >>> 8) & 0xff); i += bl; }
      else out.push(src[i++]);
    }
    out[fi] = fl;
  }
  return Buffer.from(out);
}

const comp = lzssCompress(rawBuf);
console.log(`LZSS compressed: ${rawBuf.length} -> ${comp.length} B`);
const rows = [];
for (let i = 0; i < comp.length; i += 16)
  rows.push('  ' + [...comp.subarray(i, Math.min(i + 16, comp.length))].map(x => '0x' + x.toString(16).padStart(2, '0')).join(', '));
fs.writeFileSync(path.join(DST, 'suited_payload.h'),
  `#pragma once\n#include <stdint.h>\n#define SUITED_LEN ${rawBuf.length}u\n#define SUITED_LZSS_LEN ${comp.length}u\n` +
  `static const uint8_t SUITED_LZSS[SUITED_LZSS_LEN] = {\n` + rows.join(',\n') + '\n};\n');

// 3. Build all 3 guarded .so loaders
function buildSo(srcFile, outName, extraFlags = []) {
  const soPath = path.join(DST, outName);
  execFileSync(ZIG, [
    'cc', '-target', 'aarch64-linux-gnu.2.17', '-std=gnu11', '-Oz',
    '-fPIC', '-shared', '-nostdlib', '-ffreestanding',
    '-fno-stack-protector', '-fno-asynchronous-unwind-tables',
    '-Wall', '-Wextra',
    '-Wl,-s', '-Wl,-z,max-page-size=4096',
    `-I${DST}`, ...extraFlags,
    path.join(DST, srcFile), '-o', soPath,
  ], { stdio: 'inherit', env: ZIG_ENV });
  const sb = fs.readFileSync(soPath);
  if (sb.length > 65520) throw new Error(`${outName} too large: ${sb.length}`);
  const sha = crypto.createHash('sha256').update(sb).digest('hex');
  console.log(`BUILT ${outName}: ${sb.length} B (<= 65,520 B) sha256=${sha}`);
  return sha;
}

const hashes = {
  preflightSha: buildSo('fx30_suite_preflight.c', 'libJit_fx30_suite_preflight.so'),
  installSha:   buildSo('fx30_suite_install.c',   'libJit_fx30_suite_install.so',   ['-DMODE_UNINSTALL=0']),
  uninstallSha: buildSo('fx30_suite_install.c',   'libJit_fx30_suite_uninstall.so', ['-DMODE_UNINSTALL=1']),
};
fs.writeFileSync(path.join(DST, 'hashes.json'), JSON.stringify(hashes, null, 2));
