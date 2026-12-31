// LOGBOOK 1.1 in the built image in the emulator (emu/boot_chain.py --serve --texts --pins --ext): the app is built from
// this folder as the Apps page builds it, put on the shelf with its two data sectors, and driven with keys and the cable.
// LOGBOOK 1.0 (the 1.0 folder) is built too, for a log made by it and then opened by 1.1.
//   cd Open-UV5R-Mini-Bandit; node <this folder>/logbook_emu.mjs [--shots DIR]
// (needs build/fw and build/site; PYTHON, PI32V2_TOOLS as for the tree's other *_emu.mjs tests)
//
//  0. 1.1 on an empty flash with the clock not set: it opens on the set-time screen, EXIT skips it, a contact then has
//     no time, and its cable line ends with the bar (name|note, both empty).
//  1. 1.0 makes a log of two (W1AW, K2BB/P with a note and a report); after EXIT, SDR takes the scratch RAM and 1.0's
//     own clock is gone when it opens again (what was seen on the radio).
//  2. The app updated to 1.1 with its data sectors kept (as an update on the shelf does), after a restart: the 1.0 log is
//     taken, both contacts as they were, saved in 1.1's layout at once; the set-time screen comes first with the last
//     date filled in, and four digits set the clock, the system's.
//  3. The system's !time sets the clock the contacts get, without !app time. A name typed with W1AW; W1AW again gets
//     it filled in; a call changed after that loses it. The list and the contact show the names; the lines carry them.
//  4. SLEEP at 1 MIN: the radio sleeps with LOGBOOK open, a key wakes it where it was; after EXIT it sleeps as before.
//  5. The clock after EXIT, SDR taking the scratch RAM, and opening again: still there. A contact, and a delete within 5 s
//     of its save: EXIT waits for it. The flash's record: format 2, the bytes as counted.
//  6. A restart: the set-time screen with the last date; the system's !time closes it by itself. Another restart: EXIT
//     skips it, a contact has no time. After EXIT, !app is an error (no hook left).
//  7. A full 1.0 log (127, written into the flash by this test in 1.0's layout): all 127 taken and saved in 4076 bytes;
//     full; one deleted leaves room for one without a name only, which the app says.
// --shots DIR: the emulator draws the screen (--lcd, slower) and pictures are written to DIR.
import { readFileSync, mkdirSync, writeFileSync } from 'node:fs';
import { spawn } from 'node:child_process';
import { createInterface } from 'node:readline';
import { deflateSync } from 'node:zlib';
import { dirname } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const R = process.cwd();
const imp = p => import(pathToFileURL(`${R}/${p}`).href);
const { LineLink } = await imp('web/lib/remote.js');
const { readConf, readSection, readOptions, putSetting } = await imp('web/lib/settings.js');
const { buildCode, extImage } = await imp('tests/userbuild.mjs');
const { codeOf } = await imp('web/lib/ours.js');
const { crc32 } = await imp('web/lib/patch.js');
const { PYTHON, ISA } = await imp('tests/python.mjs');

const HERE = dirname(fileURLToPath(import.meta.url));
const si = process.argv.indexOf('--shots');
const SHOTS = si > 0 ? process.argv[si + 1] : null;
if (SHOTS) mkdirSync(SHOTS, { recursive: true });

// With --shots the screen is drawn and --texts is left out (its hooks replace the drawing calls), so a check of what was
// printed is skipped then (null), not passed.
let bad = 0, skipped = 0;
const check = (ok, what) => {
  if (ok === null) { skipped++; console.log('skip  ' + what); return true; }
  bad += !ok; console.log((ok ? 'ok    ' : 'FAIL  ') + what); return ok;
};

// RGB565 128x128 -> PNG, each pixel s x s
function png(hex, file, s) {
  const px = Buffer.from(hex, 'hex'), W = 128 * s, raw = Buffer.alloc((W * 3 + 1) * W);
  for (let y = 0; y < W; y++) {
    raw[y * (W * 3 + 1)] = 0;
    for (let x = 0; x < W; x++) {
      const v = px.readUInt16BE(((y / s | 0) * 128 + (x / s | 0)) * 2), o = y * (W * 3 + 1) + 1 + x * 3;
      raw[o] = (v >> 11 & 31) * 255 / 31; raw[o + 1] = (v >> 5 & 63) * 255 / 63; raw[o + 2] = (v & 31) * 255 / 31;
    }
  }
  const T = []; for (let n = 0; n < 256; n++) { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ c >>> 1 : c >>> 1; T[n] = c >>> 0; }
  const crc = b => { let c = ~0; for (const x of b) c = T[(c ^ x) & 255] ^ c >>> 8; return ~c >>> 0; };
  const chunk = (t, d) => { const l = Buffer.alloc(4); l.writeUInt32BE(d.length); const td = Buffer.concat([Buffer.from(t), d]); const c = Buffer.alloc(4); c.writeUInt32BE(crc(td)); return Buffer.concat([l, td, c]); };
  const ih = Buffer.alloc(13); ih.writeUInt32BE(W, 0); ih.writeUInt32BE(W, 4); ih[8] = 8; ih[9] = 2;
  writeFileSync(file, Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', ih), chunk('IDAT', deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]));
}

class Emu extends LineLink {
  constructor(ext) {
    super();
    this.texts = []; this.lcd = null;
    this.panel = [];
    this.p = spawn(PYTHON, ['emu/boot_chain.py', '--isa', ISA, '--serve', '--pins', ...(SHOTS ? ['--lcd'] : ['--texts']), '--ext', ext],
      { stdio: ['pipe', 'pipe', 'inherit'] });
    this.p.on('exit', c => { if (!this.ended) { console.log('FAIL  the emulator ended: ' + c); process.exit(2); } });
    createInterface({ input: this.p.stdout }).on('line', l => {
      if (l.startsWith('#text ')) { this.texts.push(l.split(' ').slice(3).join(' ')); return; }
      if (l.startsWith('#lcd ')) { const w = l.split(' '); if (w[2] !== 'same') this.lcd = w[2]; this.gotLcd?.(); return; }
      if (l.startsWith('#panel ')) { const w = l.split(' '); this.panel.push({ t: +w[1], what: w[2], on: +w[3] }); return; }
      if (l.startsWith('EXT WRITE OUTSIDE')) { check(false, l); return; }
      if (l !== '.' && l[0] !== '#') this.gotText(l + '\n');
    });
  }
  async write(b) { this.p.stdin.write(new TextDecoder().decode(b).replace(/\r\n/, '\n') + '\n\n'); }
  cmd(c) { return super.cmd(c, 300000); }
  async state() { return (await this.cmd('state'))[0]; }
  async up() { return Number(/up_ms (\d+)/.exec(await this.state())[1]); }
  async wait(ms) { const t = await this.up(); while (await this.up() - t < ms) for (let i = 0; i < 10; i++) await this.cmd('ping'); }
  async key(k, ms = 70) { await this.cmd(`key ${k} ${ms}`); await this.wait(200); }
  saw(s) { return SHOTS ? null : this.texts.some(t => t.includes(s)); }
  async home() { for (let i = 0; i < 5 && !(await this.state()).includes('screen MAIN'); i++) await this.key('EXIT'); }
  async rows() { const out = []; for (const s of (await readConf(this)).sections) out.push(...await readSection(this, s.id)); return out; }
  async set(n, what) {
    const r = (await this.rows()).find(x => x.name === n);
    if (!r) throw new Error(`no setting ${n}`);
    const o = await readOptions(this, r), i = o.indexOf(what);
    if (i < 0) throw new Error(`${n} has no ${what}: ${o.join(', ')}`);
    await putSetting(this, r.id, i);
  }
  // a call sign or a note: digits by F, / by 1 (the call's own), letters by taps; the same key again waits for the tap to end
  async type(t, call = true) {
    const TAPS = [' 0', ".-/,?!'+#*()1", 'ABC2', 'DEF3', 'GHI4', 'JKL5', 'MNO6', 'PQRS7', 'TUV8', 'WXYZ9'];
    let last = -1;
    for (const c of t) {
      if (c >= '0' && c <= '9') { await this.key('#'); await this.key(c); await this.key('#'); last = -1; continue; }
      if (c === '/' && call) { await this.key('1'); last = -1; continue; }
      const k = TAPS.findIndex(s => s.includes(c)), n = TAPS[k].indexOf(c) + 1;
      if (k === last) await this.wait(1100);
      for (let i = 0; i < n; i++) await this.key(String(k));
      last = k;
    }
    await this.wait(1100);
  }
  async app(c) { try { return await this.cmd('app ' + c); } catch (e) { return { err: e.message }; } }
  async log() { const l = await this.app('log'); return l.err ? l : l.filter(x => x.startsWith('log ')).map(x => x.split(' ')); }
  async shot(name, scale = 3) {
    if (!SHOTS) return;
    await this.wait(300);
    const got = new Promise(res => { this.gotLcd = res; });
    this.p.stdin.write('LCD\n');
    await this.cmd('ping'); await got; this.gotLcd = null;
    png(this.lcd, `${SHOTS}/${name}.png`, scale);
    console.log('shot  ' + name);
  }
  async dump(file) { this.p.stdin.write(`EXT ${file}\n`); await this.cmd('ping'); }
  end() { this.ended = true; this.p.stdin.write('QUIT\n'); this.p.kill(); }
}

async function openApp(r, why) {
  await r.key('EQ');
  await r.wait(500);
  return check((await r.state()).includes('app LOGBOOK'), `${why}: ${await r.state()}`);
}
async function leave(r, why) {
  await r.key('EXIT');
  for (let i = 0; i < 40 && (await r.state()).includes('app LOGBOOK'); i++) await r.wait(250);
  return check((await r.state()).includes('screen MAIN'), `${why}: ${await r.state()}`);
}
// SDR opened from = and left: it takes the scratch RAM (memset at its start, src/app/sdr.c)
async function sdr(r) {
  await r.set('= PRESS', 'SDR');
  await r.home();
  await r.key('EQ');
  await r.wait(1500);
  const ok = (await r.state()).includes('app SDR');
  await r.home();
  await r.set('= PRESS', 'LOGBOOK');
  return ok;
}

// ------------------------------------------------------------------ the flash
const AT = 0x101000;
const dataAt = f => AT + (f[AT + 14] - 2) * 0x1000;
// the newest record of the app's two data sectors: { key, seq, len, rec } or null
function record(file) {
  const f = readFileSync(file), d = dataAt(f);
  let best = null;
  for (const s of [d, d + 0x1000]) {
    if (f.readUInt32LE(s) !== 0x31414441) continue;
    const h = { seq: f.readUInt32LE(s + 4), key: f.readUInt32LE(s + 8), crc: f.readUInt32LE(s + 12), len: f.readUInt16LE(s + 16) };
    h.rec = f.subarray(s + 20, s + 20 + h.len);
    if ((crc32(h.rec) >>> 0) !== h.crc) continue;
    if (!best || (h.seq - best.seq | 0) > 0) best = h;
  }
  return best;
}
// 1.0's layout (1.0/logcore.h): head 8 (gen, count, format 1), 32 bytes a contact
const CH = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,-/?!'+#*()=:;@&%\"<>$_";
const six = (s, n) => { const o = Buffer.alloc(Math.ceil(n * 6 / 8)); let acc = 0, bits = 0, k = 0;
  for (let i = 0; i < n; i++) { acc |= (i < s.length ? CH.indexOf(s[i]) + 1 : 0) << bits; bits += 6; while (bits >= 8) { o[k++] = acc & 255; acc >>>= 8; bits -= 8; } }
  if (bits) o[k] = acc; return o; };
function putRecord(f, rec, seq = 99) {
  const d = dataAt(f), h = Buffer.alloc(20);
  f.fill(0xFF, d, d + 0x2000);
  h.writeUInt32LE(0x31414441, 0); h.writeUInt32LE(seq, 4); h.writeUInt32LE(0x314B424C, 8); h.writeUInt32LE(crc32(rec) >>> 0, 12);
  h.writeUInt16LE(rec.length, 16);
  h.copy(f, d); rec.copy(f, d + 20);
}
// a new image with `app` on the shelf and the rest (settings) from `base`; data: the two data sectors to put after it
function onShelf(app, base, file, data = null) {
  const b = readFileSync(base);
  b.fill(0xFF, AT, AT + 0x10000);
  extImage([app], file, b, true);
  if (data) { const f = readFileSync(file); data.copy(f, dataAt(f)); writeFileSync(file, f); }
  return file;
}

// ------------------------------------------------------------------ build
async function build(dir) {
  const manifest = JSON.parse(readFileSync(`${dir}/manifest.json`, 'utf8'));
  return buildCode(codeOf({ manifest, files: manifest.sources.map(n => ({ name: n, text: readFileSync(`${dir}/${n}`, 'utf8') })) }));
}
const app = await build(HERE), app10 = await build(`${HERE}/1.0`);
check(app && app.name === 'LOGBOOK', `LOGBOOK 1.1 builds with the page's toolchain: ${app.size} bytes, interface ${app.api >>> 16}.${app.api & 0xFFFF}`);
check((app.api >>> 16) === 1 && (app.api & 0xFFFF) <= 212, 'it asks for no more than interface 1.212');
check(app10 && app10.name === 'LOGBOOK', `LOGBOOK 1.0 builds too: ${app10.size} bytes`);
mkdirSync('build/tmp', { recursive: true });
const F = n => `build/tmp/logbook_${n}.bin`;

const T0 = 1798466700;                               // 2026-12-28 14:05:00 UTC
const T1 = 1798471800;                               // 2026-12-28 15:30
const T2 = 1798473600;                               // 2026-12-28 16:00
const T3 = 1798534800;                               // 2026-12-29 09:00
const appTime = async r => Number(/^time (\d+)$/.exec((await r.app('time'))[0] || '')?.[1]);
const sysTime = async (r, t) => Number(/^time (\d+)$/.exec((await r.cmd(t ? `time ${t}` : 'time'))[0] || '')?.[1]);
const near = (v, t, most = 30) => v >= t && v < t + most;

// ------------------------------------------------------------------ 0: 1.1 on an empty flash, no clock
let r = new Emu(extImage([app], F('ext0'), null, true));
await r.cmd('ping');
for (const x of await r.rows()) if (x.name === 'DUAL WATCH') await putSetting(r, x.id, 0);
await r.home();
for (const c of '145520') await r.key(c);
await r.wait(1500);
await r.set('= PRESS', 'LOGBOOK');
await r.home();
check(await sysTime(r) === 0, 'after power-on the system clock is not set (!time: 0)');
r.texts = [];
await openApp(r, 'LOGBOOK opens from = (BUTTON MAP)');
check(r.saw('CLOCK NOT SET') && r.saw('YEAR MONTH DAY HOUR'), 'the clock not set: the set-time screen first, nothing filled in (no date known yet)');
let info = await r.app('info');
check(!info.err && /^info LOGBOOK 1\.4 count 0 max 127 room 99 clock 0 store flash unsaved 0$/.test(info[0]),
  `!app info on an empty log: ${JSON.stringify(info)}`);
r.texts = [];
await r.key('EXIT');
check(r.saw('NO CONTACTS YET') && r.saw('NO TIME ON CONTACTS'), 'EXIT skips it: the list, and it says contacts have no time');
check((await r.state()).includes('app LOGBOOK'), 'still in LOGBOOK');
await r.wait(2600);
await r.shot('0-empty');
await r.key('MENU');
await r.type('N0T');
await r.key('MENU');                                 // the call; the name
await r.key('MENU');                                 // no name; SAVE
await r.key('MENU');                                 // saved
let got = await r.app('log');
check(!got.err && got[0] === 'log 1 0 N0T 145520000 FM 59 59 |' && got[1] === 'end 1', `with no clock a contact has time 0, and the line ends with an empty name|note: ${JSON.stringify(got)}`);
got = await r.app('time 12345');
check(got.err, `!app time before 2020 is refused: ${got.err}`);
got = await r.app('bogus');
check(got.err, `an unknown command is an error: ${got.err}`);
await leave(r, 'EXIT');
await r.dump(F('base'));
r.end();

// ------------------------------------------------------------------ 1: a log made by 1.0; SDR takes the scratch RAM
r = new Emu(onShelf(app10, F('base'), F('ext10')));
await r.cmd('ping');
await r.home();
await openApp(r, '1.0 opens');
info = await r.app('info');
check(/^info LOGBOOK 1\.0 count 0 /.test(info[0] || ''), `it is 1.0, its log empty: ${info[0]}`);
got = await r.app(`time ${T0}`);
check(Array.isArray(got), `1.0's !app time ${T0}`);
await r.key('MENU');
await r.type('W1AW');
await r.key('MENU');
await r.key('MENU');
await r.key('MENU');
await r.type('K2BB/P');
await r.key('MENU');                                 // 1.0: on SAVE
await r.key('UP');                                   // NOTE
await r.key('MENU');
await r.type('PARK 1234', false);
await r.key('MENU');
await r.key('UP');                                   // RCVD
await r.key('MENU');
await r.key('5'); await r.key('7');
await r.key('MENU');
await r.key('DOWN'); await r.key('DOWN');
await r.key('MENU');
const log10 = (await r.app('log')).filter(x => x.startsWith('log '));
check(log10.length === 2 && /^log 1 \d+ W1AW 145520000 FM 59 59$/.test(log10[0]) && /^log 2 \d+ K2BB\/P 145520000 FM 59 57 PARK 1234$/.test(log10[1]),
  `1.0 logged two: ${JSON.stringify(log10)}`);
const t10 = log10.map(l => Number(l.split(' ')[2]));
check(t10.every(t => near(t, T0, 600)), `with times from its clock: ${t10.join(' ')}`);
await leave(r, '1.0: EXIT');
check(await sdr(r), 'SDR opened and left');
await openApp(r, '1.0 opened again');
check(await appTime(r) === 0, "1.0's own clock is gone after SDR took the scratch RAM: a contact now would have no time (as seen on the radio)");
await leave(r, '1.0: EXIT');
await r.dump(F('ext10b'));
r.end();

// ------------------------------------------------------------------ 2: updated to 1.1, restarted
{
  const f = readFileSync(F('ext10b')), d = dataAt(f);
  const old = Buffer.from(f.subarray(d, d + 0x2000));
  const before = record(F('ext10b'));
  check(before && before.key === 0x314B424C && before.rec[5] === 1 && before.len === 8 + 64, `the flash holds 1.0's record: format ${before?.rec[5]}, ${before?.len} bytes`);
  onShelf(app, F('ext10b'), F('ext11'), old);
}
r = new Emu(F('ext11'));
await r.cmd('ping');
await r.home();
r.texts = [];
await openApp(r, '1.1 opens on the 1.0 log');
check(r.saw('UPDATED: 2 KEPT'), 'it says the log was updated: UPDATED: 2 KEPT');
check(r.saw('CLOCK NOT SET') && r.saw('2026-12-28') && r.saw('TYPE THE UTC TIME,'), 'the set-time screen first, the last date known (2026-12-28) filled in');
info = await r.app('info');
check(/^info LOGBOOK 1\.4 count 2 max 127 room 97 clock 0 store flash unsaved 0$/.test(info[0] || ''), `saved at once in 1.1's layout: ${info[0]}`);
got = await r.app('log');
check(!got.err && got.length === 3 && got[0] === `log 1 ${t10[0]} W1AW 145520000 FM 59 59 |` && got[1] === `log 2 ${t10[1]} K2BB/P 145520000 FM 59 57 |PARK 1234`,
  `both contacts as 1.0 had them, times and all: ${JSON.stringify(got)}`);
await r.wait(2600);
await r.shot('5-set-time');
r.texts = [];
for (const d of '1530') await r.key(d);
await r.key('MENU');
check(r.saw('CLOCK SET'), 'four digits and MENU: CLOCK SET');
check(near(await sysTime(r), T1, 10), "it set the system's clock: !time is 2026-12-28 15:30");
check(near(await appTime(r), T1, 10), '!app time says the same');

// ------------------------------------------------------------------ 3: the system's clock, names
check(near(await sysTime(r, T2), T2, 3), `the system's !time ${T2} (16:00)`);
check(near(await appTime(r), T2, 5), 'the app has it without !app time');
r.texts = [];
await r.key('MENU');
check(r.saw('NAME'), 'the new contact has a NAME row');
await r.type('W1AW');
await r.key('MENU');                                 // the call: the name next, typed
await r.type('HIRAM', false);
await r.key('MENU');                                 // on SAVE
await r.key('MENU');
got = (await r.app('log')).filter(x => x.startsWith('log '));
check(got.length === 3 && new RegExp(`^log 3 (\\d+) W1AW 145520000 FM 59 59 HIRAM\\|$`).test(got[2]) && near(Number(got[2].split(' ')[2]), T2, 300),
  `W1AW with a name, at the system's time: ${got[2]}`);
r.texts = [];
await r.key('MENU');
await r.type('W1AW');
await r.key('MENU');
check(r.saw('HIRAM'), 'W1AW again: the name HIRAM filled in from the last contact');
await r.shot('1-new-contact');
await r.key('MENU');                                 // the name as it is
await r.key('MENU');                                 // saved
check(r.saw('SAVED. IT IS A DUPE'), 'saved, a dupe (W1AW on 2 m within the day)');
got = (await r.app('log')).filter(x => x.startsWith('log '));
check(/^log 4 \d+ W1AW 145520000 FM 59 59 HIRAM\|$/.test(got[3] || ''), `its line has the name: ${got[3]}`);
// K2BB/P: no name before (1.0's), one typed with . and a space, a note with a -, a report
await r.key('MENU');
await r.type('K2BB/P');
await r.key('MENU');
await r.type('AL B.', false);
await r.key('MENU');                                 // SAVE
await r.key('UP');                                   // NOTE
await r.key('MENU');
await r.type('POTA K-1234', false);
await r.key('MENU');
await r.key('UP');                                   // RCVD
await r.key('MENU');
await r.key('5'); await r.key('5');
await r.key('MENU');
await r.shot('2-new-contact-filled');
await r.key('DOWN'); await r.key('DOWN');            // SAVE
await r.key('MENU');
got = (await r.app('log')).filter(x => x.startsWith('log '));
check(/^log 5 \d+ K2BB\/P 145520000 FM 59 55 AL B\.\|POTA K-1234$/.test(got[4] || ''), `a typed name and a note: ${got[4]}`);
// a name filled in, then the call changed to one that has none: the name goes with it
await r.key('MENU');
await r.type('W1AW');
await r.key('MENU');                                 // HIRAM filled in, being typed
await r.key('EXIT');                                 // typing ended, the name kept
await r.key('UP');                                   // CALL
await r.key('MENU');
for (let i = 0; i < 4; i++) await r.key('*');
await r.type('N0T');
await r.key('MENU');                                 // N0T: the name filled for W1AW is taken away
await r.key('MENU');                                 // the name: empty
r.texts = [];
await r.key('MENU');                                 // saved
got = (await r.app('log')).filter(x => x.startsWith('log '));
check(/^log 6 \d+ N0T 145520000 FM 59 59 \|$/.test(got[5] || ''), `a call changed after the name was filled in: no name: ${got[5]}`);
check(r.saw('HIRAM') && r.saw('AL B.'), 'the list shows the names beside the calls');
await r.shot('3-list');
r.texts = [];
await r.key('DOWN');                                 // K2BB/P, AL B.
await r.key('1');
check(r.saw('AL B.') && r.saw('POTA K-1234') && r.saw('CONTACT 5 OF 6'), '1 opens it: the name, the note, CONTACT 5 OF 6');
await r.shot('4-contact');
await r.key('UP');
check(r.saw('NO NAME'), 'UP: N0T, with NO NAME');
await r.key('EXIT');
await r.key('UP');
await r.wait(5500);
await r.shot('logbook', 4);

// ------------------------------------------------------------------ 4: awake
await r.set('SLEEP', '1 MIN');
r.panel = [];
const tOpen = await r.up();
await r.wait(75000);
const dozed = r.panel.find(p => p.what === 'sleep' && p.on);
check(dozed && dozed.t - tOpen > 55000 && (await r.state()).includes('app LOGBOOK'),
  `SLEEP 1 MIN: with no key the panel sleeps ${dozed ? Math.round((dozed.t - tOpen) / 1000) : '-'} s after, and LOGBOOK is still open`);
r.panel = [];
await r.key('EXIT');                                 // the first key only wakes it
await r.wait(800);
check((await r.state()).includes('app LOGBOOK') && r.panel.some(p => p.what === 'sleep' && !p.on), 'a key wakes it, still in LOGBOOK');
await leave(r, 'EXIT');
r.panel = [];
const tLeft = await r.up();
await r.wait(75000);
const slept = r.panel.find(p => p.what === 'sleep' && p.on);
check(slept && slept.t - tLeft > 55000, `after EXIT the radio sleeps as before: the panel asleep ${slept ? Math.round((slept.t - tLeft) / 1000) : '-'} s after`);
await r.key('EXIT');                                 // awake again
await r.wait(500);
await r.set('SLEEP', 'OFF');
await r.home();

// ------------------------------------------------------------------ 5: the clock after SDR; delete; the wait for a save
check(await sdr(r), 'SDR opened and left (it takes the scratch RAM)');
r.texts = [];
await openApp(r, 'LOGBOOK opened again');
const tNow = await appTime(r);
check(tNow > T2 + 150 && tNow < T2 + 3000 && !r.saw('CLOCK NOT SET'), `the clock is still there, gone on (${tNow - T2} s after 16:00), no set-time screen`);
await r.key('MENU');
await r.type('K1');
await r.key('MENU');
await r.key('MENU');
await r.key('MENU');
got = (await r.app('log')).filter(x => x.startsWith('log '));
check(/^log 7 \d+ K1 /.test(got[6] || '') && Number(got[6].split(' ')[2]) >= tNow, `a contact now has the time: ${got[6]}`);
await r.wait(5500);
r.texts = [];
await r.key('*');
check(r.saw('DELETE') && r.saw('K1?'), 'asks: DELETE K1?');
await r.shot('7-delete');
await r.key('EXIT');
got = (await r.app('log')).filter(x => x.startsWith('log '));
check(got.length === 7, 'EXIT: nothing deleted');
await r.key('MENU');
await r.type('K7');
await r.key('MENU');
await r.key('MENU');
await r.key('MENU');
info = await r.app('info');
check(/count 8 .* unsaved 0$/.test(info[0] || ''), `K7 saved at once: ${info[0]}`);
await r.key('DOWN');                                 // K1, the second newest
r.texts = [];
await r.key('*');
await r.key('MENU');
check(r.saw('DELETED K1'), 'MENU: DELETED K1');
info = await r.app('info');
check(/count 7 .* unsaved 1$/.test(info[0] || ''), `the delete, within 5 s of K7's save, waits: ${info[0]}`);
r.texts = [];
const tExit = await r.up();
await r.key('EXIT');
check(r.saw('SAVING...') && (await r.state()).includes('app LOGBOOK'), 'EXIT says SAVING... and waits');
for (let i = 0; i < 40 && (await r.state()).includes('app LOGBOOK'); i++) await r.wait(250);
const waited = await r.up() - tExit;
check((await r.state()).includes('screen MAIN') && waited < 6500, `then leaves, ${waited} ms after EXIT`);
await r.dump(F('ext11b'));
r.end();
{
  const h = record(F('ext11b'));
  const n = h ? h.rec[4] : -1, last = h ? h.rec.readUInt32LE(8) : 0;
  check(h && h.key === 0x314B424C && h.rec[5] === 2 && n === 7 && h.len === 12 + 7 * 32 + 3 * 9,
    `the flash's record: format ${h?.rec[5]}, ${n} contacts, ${h?.len} bytes (12 + 7 x 32 + 3 names x 9)`);
  check(last >= tNow && last < tNow + 600, `it keeps the last time known: ${last}`);
}

// ------------------------------------------------------------------ 6: restarts: the set-time screen
r = new Emu(F('ext11b'));
await r.cmd('ping');
await r.home();
r.texts = [];
await openApp(r, 'opened after a restart');
check(r.saw('CLOCK NOT SET') && r.saw('2026-12-28'), 'the set-time screen, 2026-12-28 filled in');
r.texts = [];
check(near(await sysTime(r, T3), T3, 3), "the system's !time 2026-12-29 09:00 while it is shown");
await r.wait(600);
check(r.saw('CLOCK SET') && (await r.state()).includes('app LOGBOOK'), 'the set-time screen closes by itself: CLOCK SET, the list');
got = (await r.app('log')).filter(x => x.startsWith('log '));
check(got.length === 7 && /^log 7 \d+ K7 /.test(got[6]) && /^log 5 \d+ K2BB\/P .* AL B\.\|POTA K-1234$/.test(got[4]),
  `all seven kept, K7 the last: ${got.length}`);
check(near(await appTime(r), T3, 10), `!app time: ${await appTime(r)}`);
await leave(r, 'EXIT');
r.end();

r = new Emu(F('ext11b'));
await r.cmd('ping');
await r.home();
await openApp(r, 'opened after another restart');
r.texts = [];
await r.key('EXIT');
check(r.saw('NO TIME ON CONTACTS'), 'EXIT skips the set-time screen');
await r.key('MENU');
await r.type('K0X');
await r.key('MENU');
await r.key('MENU');
await r.key('MENU');
got = (await r.app('log')).filter(x => x.startsWith('log '));
check(got[7] === 'log 8 0 K0X 145520000 FM 59 59 |', `a contact then has no time: ${got[7]}`);
await leave(r, 'EXIT');
got = await r.app('log');
check(got.err, `after EXIT !app log is an error, no hook left: ${got.err}`);
got = await r.app('info');
check(got.err, '!app info too');
r.end();

// ------------------------------------------------------------------ 7: a full 1.0 log
{
  const rec = Buffer.alloc(8 + 127 * 32);
  rec.writeUInt32LE(127, 0); rec[4] = 127; rec[5] = 1;
  for (let i = 0; i < 127; i++) {
    const e = rec.subarray(8 + 32 * i);
    e.writeUInt32LE(T0 + 60 * i, 0);
    e.writeUInt32LE(14400000 + 100 * i | (i % 4) << 27, 4);
    e.writeUIntLE(59 | 59 << 12, 8, 3);
    six(`W${i}XYZ`, 12).copy(e, 11);
    six(i === 126 ? 'LAST ONE' : '', 16).copy(e, 20);
  }
  const f = readFileSync(F('ext11b'));
  check(f.toString('latin1', AT, AT + 4) === 'XAP1' && f.toString('latin1', AT + 24, AT + 31) === 'LOGBOOK', 'LOGBOOK is first on the shelf');
  putRecord(f, rec);
  writeFileSync(F('full'), f);
}
r = new Emu(F('full'));
await r.cmd('ping');
await r.home();
r.texts = [];
await openApp(r, 'opened with a full 1.0 log');
check(r.saw('UPDATED: 127 KEPT'), 'UPDATED: 127 KEPT');
await r.key('EXIT');
info = await r.app('info');
check(/^info LOGBOOK 1\.4 count 127 max 127 room 0 clock 0 store flash unsaved 0$/.test(info[0] || ''), `all 127, saved: ${info[0]}`);
got = await r.app('log');
check(!got.err && got.length === 128 && got[0] === `log 1 ${T0} W0XYZ 144000000 FM 59 59 |` &&
  got[126] === `log 127 ${T0 + 60 * 126} W126XYZ 144126000 AM 59 59 |LAST ONE` && got[127] === 'end 127',
  `!app log lists all 127 as 1.0 had them: ${got.length} lines, the last two: ${JSON.stringify(got.slice ? got.slice(-2) : got)}`);
r.texts = [];
await r.key('MENU');
check(r.saw('LOG FULL: DELETE ONE') && !r.saw('NEW CONTACT'), 'MENU on a full log: LOG FULL: DELETE ONE');
await r.shot('6-full');
await r.key('*');
await r.key('MENU');
info = await r.app('info');
check(/count 126 max 127 room 0 /.test(info[0] || ''), `one deleted: 32 bytes free, room 0 with a name: ${info[0]}`);
r.texts = [];
await r.key('MENU');
check(r.saw('NEW CONTACT'), 'MENU starts a new contact');
await r.type('K9X');
await r.key('MENU');
await r.type('AL', false);
await r.key('MENU');                                 // SAVE
await r.key('MENU');
check(r.saw('NO ROOM FOR A NAME'), 'with a name it does not fit: NO ROOM FOR A NAME');
await r.key('MENU');                                 // on NAME: typing it
await r.key('*'); await r.key('*');
await r.key('MENU');
await r.key('MENU');
got = (await r.app('log')).filter(x => x.startsWith('log '));
check(got.length === 127 && got[126] === 'log 127 0 K9X 145520000 FM 59 59 |',
  `without the name it is saved: ${got[126]}`);
await leave(r, 'EXIT');
await r.dump(F('full2'));
r.end();
{
  const h = record(F('full2'));
  check(h && h.rec[5] === 2 && h.rec[4] === 127 && h.len === 4076, `the flash: format ${h?.rec[5]}, ${h?.rec[4]} contacts, ${h?.len} bytes`);
}

console.log(bad ? `FAIL: ${bad}` : `logbook_emu: all passed${skipped ? `, ${skipped} checks of the printed text skipped (--shots)` : ''}`);
process.exit(bad ? 1 : 0);
