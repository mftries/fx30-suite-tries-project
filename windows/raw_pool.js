#!/usr/bin/env node
/**
 * FX30 4.7K Internal RAW Pool Tool (Windows / Node.js)
 *   1) Prepare the recording pool:
 *      node raw_pool.js prep E: 32
 *      -> creates E:\FX3_RAW\RAW_POOL.FX3 (32 GB contiguous zeroed file; never touches other files!)
 *   2) Extract CinemaDNG clips from RAW_POOL.FX3:
 *      node raw_pool.js extract E:\FX3_RAW\RAW_POOL.FX3 C:\FX30_RAW_DNG
 */
const fs = require('fs');
const path = require('path');

const [,, cmd, arg1, arg2] = process.argv;

if (cmd === 'prep') {
  if (!arg1 || !arg2) {
    console.error('Uso: node raw_pool.js prep <DRIVE:> <SIZE_GB>  (ex: prep E: 32)');
    process.exit(1);
  }
  const drive = arg1.endsWith('\\') || arg1.endsWith('/') ? arg1 : arg1 + '\\';
  const gb = parseInt(arg2, 10);
  if (!(gb >= 4 && gb <= 512)) throw new Error('SIZE_GB deve ser entre 4 e 512');
  const dir = path.join(drive, 'FX3_RAW');
  fs.mkdirSync(dir, { recursive: true });
  const poolPath = path.join(dir, 'RAW_POOL.FX3');
  console.log(`Criando ${poolPath} (${gb} GB)...`);
  if (fs.existsSync(poolPath)) throw new Error('RAW_POOL.FX3 ja existe: extraia os clipes e apague o arquivo antes / already exists: extract the clips and delete it first');
  const fd = fs.openSync(poolPath, 'wx');
  const chunk = Buffer.alloc(16 * 1024 * 1024); // 16 MB zeros
  const totalChunks = gb * 64;
  for (let i = 0; i < totalChunks; i++) {
    fs.writeSync(fd, chunk, 0, chunk.length);
    if ((i + 1) % 64 === 0) process.stdout.write(`\r  ${(i + 1) / 64} / ${gb} GB`);
  }
  fs.closeSync(fd);
  console.log('\nPRONTO! / DONE!');
} else if (cmd === 'extract') {
  if (!arg1 || !arg2) {
    console.error('Uso: node raw_pool.js extract <RAW_POOL.FX3> <PASTA_SAIDA>');
    process.exit(1);
  }
  const fd = fs.openSync(arg1, 'r');
  const idx = Buffer.alloc(65536);
  fs.readSync(fd, idx, 0, 65536, 0);
  const magic = idx.subarray(0, 8).toString('ascii');
  if (magic !== 'FX3POOL3') {
    throw new Error(`Magic invalido: "${magic}" (esperado FX3POOL3 — nenhum clipe gravado ainda?)`);
  }
  const numClips = idx.readUInt32LE(12);
  console.log(`FX3POOL3 encontrado! Clipes gravados: ${numClips}`);
  fs.mkdirSync(arg2, { recursive: true });

  // struct fx3_pool_clip starts at offset 64 (8+4+4+8+8+4+28=64), stride = 128 bytes? Let's calculate exact C layout:
  // 0:clip_id(4), 4:w(4), 8:h(4), 12:active_w(4), 16:frame_bytes(4), 20:frames(4), 24:dropped(4),
  // 28:sv_num(4), 32:sv_den(4), 36:w_err(4), 40:start_off(8), 48:avg_fps(4), 52:avg_mbs(4), 56:info[72] -> total 128 B!
  const CLIP_BASE = 64;
  const CLIP_STRIDE = 128;

  for (let c = 0; c < numClips; c++) {
    const o = CLIP_BASE + c * CLIP_STRIDE;
    const clipId = idx.readUInt32LE(o + 0);
    const w = idx.readUInt32LE(o + 4);
    const h = idx.readUInt32LE(o + 8);
    const frameBytes = idx.readUInt32LE(o + 16);
    const frames = idx.readUInt32LE(o + 20);
    const dropped = idx.readUInt32LE(o + 24);
    const startOff = Number(idx.readBigUInt64LE(o + 40));
    const avgFps = idx.readFloatLE(o + 48);
    const avgMbs = idx.readFloatLE(o + 52);
    console.log(`  Clip ${String(clipId).padStart(3, '0')}: ${w}x${h}, ${frames} quadros (${dropped} drops), ${avgFps.toFixed(2)} fps @ ${avgMbs.toFixed(1)} MB/s`);

    const clipDir = path.join(arg2, `CLIP_${String(clipId).padStart(3, '0')}`);
    fs.mkdirSync(clipDir, { recursive: true });
    const fbuf = Buffer.alloc(frameBytes);
    for (let f = 0; f < frames; f++) {
      fs.readSync(fd, fbuf, 0, frameBytes, startOff + f * frameBytes);
      const fname = path.join(clipDir, `FX30_${String(clipId).padStart(3, '0')}_${String(f).padStart(6, '0')}.dng`);
      fs.writeFileSync(fname, fbuf);
    }
    console.log(`    -> Extraido para ${clipDir}`);
  }
  fs.closeSync(fd);
} else {
  console.log('Uso:');
  console.log('  node raw_pool.js prep <DRIVE:> <SIZE_GB>');
  console.log('  node raw_pool.js extract <RAW_POOL.FX3> <PASTA_SAIDA>');
}
