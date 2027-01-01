// SSTV in the built image in the emulator, on a radio without the receive-audio wire: a whole Robot 36 picture made by sstv_wav.py is played
// into the converter and the app decodes it onto the display; the setup in the middle of it; a picture that is cut off; typing.
// PART 4 and 5: a phone takes the picture, 128 and 320 points (they need an emulator with PHONE, as run on 2027-01-01).
//   UV5R_APPS=<folder with sstv/> [NRFB=<build folder>] [PART=1|2|3|4|5|6] [BEEP=OFF] node <this> OUTDIR, in Open-UV5R-Mini-Bandit
import { spawn, execFileSync } from 'node:child_process';
import { createInterface } from 'node:readline';
import { mkdirSync, writeFileSync } from 'node:fs';
import { deflateSync } from 'node:zlib';
import { pathToFileURL, fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';

const HERE = dirname(fileURLToPath(import.meta.url));
const imp = p => import(pathToFileURL(`${process.cwd()}/${p}`).href);
const { LineLink } = await imp('web/lib/remote.js');
const { buildExtra, extImage } = await imp('tests/userbuild.mjs');
const { readConf, readSection, putSetting, readOptions } = await imp('web/lib/settings.js');
const { PYTHON, ISA } = await imp('tests/python.mjs');
const OUT = resolve(process.argv[2] || 'build/tmp/sstv'), PART = process.env.PART || '12';
mkdirSync(OUT, { recursive: true }); mkdirSync('build/tmp', { recursive: true });
let bad = 0;
const check = (ok, what) => { bad += !ok; console.log((ok ? 'ok    ' : 'FAIL  ') + what); return ok; };
const wav = (name, ...a) => { const f = `${OUT}/${name}.wav`; execFileSync(PYTHON, [`${HERE}/sstv_wav.py`, f, ...a], { stdio: 'inherit' }); return f; };

// RGB565 128x128 -> PNG, each pixel s x s
function png(hex, file, s = 3) {
  const px = Buffer.from(hex, 'hex'), W = 128 * s, raw = Buffer.alloc((W * 3 + 1) * W);
  for (let y = 0; y < W; y++) {
    raw[y * (W * 3 + 1)] = 0;
    for (let x = 0; x < W; x++) {
      const v = px.readUInt16BE(((y / s | 0) * 128 + (x / s | 0)) * 2), o = y * (W * 3 + 1) + 1 + x * 3;
      raw[o] = (v >> 11 & 31) * 255 / 31; raw[o + 1] = (v >> 5 & 63) * 255 / 63; raw[o + 2] = (v & 31) * 255 / 31;
    }
  }
  const crcT = []; for (let n = 0; n < 256; n++) { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ c >>> 1 : c >>> 1; crcT[n] = c >>> 0; }
  const crc = b => { let c = ~0; for (const x of b) c = crcT[(c ^ x) & 255] ^ c >>> 8; return ~c >>> 0; };
  const chunk = (t, d) => { const l = Buffer.alloc(4); l.writeUInt32BE(d.length); const td = Buffer.concat([Buffer.from(t), d]); const c = Buffer.alloc(4); c.writeUInt32BE(crc(td)); return Buffer.concat([l, td, c]); };
  const ih = Buffer.alloc(13); ih.writeUInt32BE(W, 0); ih.writeUInt32BE(W, 4); ih[8] = 8; ih[9] = 2;
  writeFileSync(file, Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', ih), chunk('IDAT', deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]));
}

class Emu extends LineLink {
  constructor(ext) {
    super(); this.shown = []; this.ends = 0; this.air = [];
    this.p = spawn(PYTHON, ['emu/boot_chain.py', '--isa', ISA, '--serve', '--lcd', '--shown', '--listen', 'out', '--same', '--ext', ext, ...(process.env.NRFB ? ['--dir', process.env.NRFB] : [])], { stdio: ['pipe', 'pipe', 'inherit'] });
    this.p.on('exit', c => { if (!this.ended) { console.log('FAIL  the emulator ended: ' + c); process.exit(2); } });
    createInterface({ input: this.p.stdout }).on('line', l => {
      if (l.startsWith('#shown ')) { this.shown.push(l.slice(7).split(' ').slice(2).join(' ')); return; }
      if (l.startsWith('#acl ')) { this.air.push(Buffer.from(l.slice(5), 'hex')); return; }
      if (l.startsWith('#pin ') || l.startsWith('#T ')) { if (process.env.PINS) console.log('      ' + l); return; }
      if (l.startsWith('#same ')) { this.ends++; return; }
      if (l.startsWith('#bk ')) { this.bk = parseInt(l.split(' ')[2], 16); this.gotBk?.(); return; }
      if (l.startsWith('#lcd ')) { const w = l.split(' '); if (w[2] !== 'same') this.lcd = w[2]; this.gotLcd?.(); return; }
      if (l !== '.' && !'#~%&'.includes(l[0])) this.gotText(l + '\n');
    });
  }
  async write(b) { this.p.stdin.write(new TextDecoder().decode(b).replace(/\r\n/, '\n') + '\n\n'); }
  cmd(c) { return super.cmd(c, 300000); }
  raw(l) { this.p.stdin.write(l + '\n'); }
  async state() { return (await this.cmd('state'))[0]; }
  async up() { return Number(/up_ms (\d+)/.exec(await this.state())[1]); }
  async wait(ms) { const t = await this.up(); while (await this.up() - t < ms) for (let i = 0; i < 20; i++) await this.cmd('ping'); }
  async until(f, ms, why) { const t = await this.up(); while (!f() && await this.up() - t < ms) for (let i = 0; i < 10; i++) await this.cmd('ping'); return check(!!f(), why); }
  async key(k) { await this.cmd(`key ${k} 70`); await this.wait(250); }
  async reg(r) { const g = new Promise(res => { this.gotBk = res; }); this.raw(`BK ${r}`); await this.cmd('ping'); await g; return this.bk; }
  saw(t, from = 0) { return this.shown.slice(from).some(s => s.includes(t)); }
  async rows() { const o = []; for (const s of (await readConf(this)).sections) o.push(...await readSection(this, s.id)); return o; }
  async shot(name) { const g = new Promise(res => { this.gotLcd = res; }); this.raw('LCD'); await this.cmd('ping'); await g; if (name) png(this.lcd, `${OUT}/${name}.png`); }
  px(x, y) { const v = Buffer.from(this.lcd, 'hex').readUInt16BE((y * 128 + x) * 2); return [(v >> 11) * 255 / 31 | 0, (v >> 5 & 63) * 255 / 63 | 0, (v & 31) * 255 / 31 | 0]; }
  play(f) { this.raw(`SAME ${f} 130`); }
  end() { this.ended = true; this.raw('QUIT'); this.p.kill(); }
}
const runs = async () => { await r.key('MENU'); for (let i = 0; i < 4; i++) await r.key('DOWN'); await r.key('MENU'); await r.wait(1200); console.log('      ' + r.shown.slice(-16).join(' | ')); await r.key('EXIT'); await r.key('EXIT'); await r.wait(2500); await r.shot(); };
// the frames of sstv_proto.h in what the app notified
function frames(air) {
  const raw = Buffer.concat(air.filter(p => p[6] === 4 && p[8] === 0x1B && p[9] === 6).map(p => p.subarray(11))), out = [];
  let f = []; const end = () => {
    const d = []; for (let i = 0; i < f.length; i++) d.push(f[i] === 0xDB ? (f[++i] === 0xDC ? 0xC0 : 0xDB) : f[i]);
    f = []; if (!d.length) return;
    let c = 0xFFFF; for (const b of d.slice(0, -2)) { c ^= b; for (let k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0x8408 : c >> 1; }
    out.push({ ok: d.length > 2 && (~c & 0xFFFF) === (d.at(-2) | d.at(-1) << 8), type: d[0], d: d.slice(1, -2) });
  };
  for (const b of raw) b === 0xC0 ? end() : f.push(b);
  return out;
}
const near = (a, b, d = 48) => a.every((v, i) => Math.abs(v - b[i]) <= d);
const BARS = [[255, 255, 255], [255, 255, 0], [0, 255, 255], [0, 255, 0], [255, 0, 255], [255, 0, 0], [0, 0, 255], [40, 40, 40]];
const app = await buildExtra('sstv');
check(app.name === 'SSTV', `SSTV builds: ${app.size} bytes`);
const r = new Emu(extImage([app], `build/tmp/sstv${PART}_${process.env.NRFB ? 'b' : 'a'}.bin`, null, true));
await r.cmd('ping'); await r.cmd('events 1');
for (const x of await r.rows()) {
  if (x.name === 'BEEP' && process.env.BEEP) { const o = await readOptions(r, x); await putSetting(r, x.id, o.indexOf(process.env.BEEP)); }
  if (x.name === 'DUAL WATCH') await putSetting(r, x.id, 0);
  if (x.name === 'LAMP PRESS') await putSetting(r, x.id, (await readOptions(r, x)).indexOf('SSTV'));
}
for (let i = 0; i < 5 && !(await r.state()).includes('screen MAIN'); i++) await r.key('EXIT');
r.raw('FLOOR 76');
const was = {}; for (const x of ['47', '43', '2B', '48', '39', '38']) was[x] = await r.reg(x);
const freq = async () => ((await r.reg('39')) * 65536 + await r.reg('38')) / 1e5;
await r.key('LAMP'); await r.wait(900);
check((await r.state()).includes('app SSTV') && r.saw('SPACE STATION, UHF') && r.saw('437.55000'), 'it opens on the space station, 437.550');
check(Math.abs(await freq() - 437.55) < 1e-4, 'and the receiver is there: ' + await freq());
check(r.saw('NO PICTURE YET') && !r.saw('NO SOUND: BUSY', r.shown.length - 3), 'it hears'); await r.shot('1-waiting');
if (PART.includes('1')) {
  r.play(wav('robot', 'robot36'));
  await r.until(() => r.saw('ROBOT'), 9000, 'a Robot 36 picture is seen to begin');
  await r.until(() => r.shown.some(s => /ROBOT (4[5-9]|5\d)%/.test(s)), 30000, 'half of it');
  check(r.shown.some(s => /0:(1\d|2[0-2]) LEFT/.test(s)), 'with the time that is left'); await r.shot('2-half');
  // the setup in the middle, and back: the picture is there again and goes on
  await r.key('MENU'); check(r.saw('PHONE PICTURE'), 'MENU: the setup'); await r.shot('4-setup-rx');
  await r.key('EXIT'); await r.wait(1500); await r.shot('3-again');
  check(near(r.px(36, 40), BARS[2]) && near(r.px(84, 40), BARS[5]), 'back from it the picture is drawn again: ' + [r.px(36, 40), r.px(84, 40)].join(' / '));
  await r.until(() => r.saw('* CLEAR'), 30000, 'the picture ends'); await r.wait(1200); await r.shot('5-done');
  { const rows = []; for (let y = 16; y < 72; y++) if (!near(r.px(24, y), BARS[1], 60) || !near(r.px(88, y), BARS[5], 60)) rows.push(y - 12); console.log('      rows with a fault: ' + (rows.join(' ') || 'none') + ', BEEP ' + (process.env.BEEP || 'as it comes')); }
  for (let i = 0; i < 8; i++) check(near(r.px(8 + 16 * i, 45), BARS[i]), `   bar ${i + 1}: ${r.px(8 + 16 * i, 45)}`);
  check(near(r.px(64, 95), [128, 128, 128]) && near(r.px(30, 95), [60, 60, 60]), '   the gray ramp: ' + [r.px(30, 95), r.px(64, 95)].join(' / '));
  check(r.saw('NOT ON PHONE') && !r.saw('SENT TO PHONE'), 'and it is not said to be on a phone that is not there');
  let n = r.shown.length; await r.key('*'); check(r.saw('NO PICTURE YET', n), '* clears it'); await r.shot('6-cleared');
  await r.key('MENU'); for (let i = 0; i < 4; i++) await r.key('DOWN'); await r.key('MENU'); await r.wait(1200);
  check(r.saw('SAMPLES') && r.saw('SOUND LOST'), 'HOW IT RUNS'); await r.shot('7-runs'); console.log('      ' + r.shown.slice(-16).join(' | '));
  if (process.env.RAW) check(r.shown.filter(s => / \/S$/.test(s)).some(s => { const v = parseInt(s); return v > 23700 && v < 24300; }), 'about 24000 samples a second');
  await r.key('EXIT'); await r.key('EXIT');
}
if (PART.includes('2')) {
  let n = r.shown.length;
  await r.key('UP'); await r.key('UP'); await r.key('UP');
  check(r.saw('TUNED +7.5 KHZ', n) && Math.abs(await freq() - 437.5575) < 1e-4, 'UP three times: 7.5 kHz up, ' + await freq()); await r.shot('1-tuned');
  n = r.shown.length; await r.key('VM'); check(r.saw('SPACE STATION, VHF', n) && Math.abs(await freq() - 145.8) < 1e-4, 'V/M: 145.800, ' + await freq());
  n = r.shown.length; await r.key('VM'); check(r.saw('YOUR VFO', n), 'V/M: the VFO');
  n = r.shown.length; await r.key('VM'); check(r.saw('SPACE STATION, UHF', n), 'V/M: no typed one yet, so the first');
  for (const c of '1458') await r.key(c); await r.shot('8-type'); check(r.saw('145.8__'), 'typing');
  n = r.shown.length; await r.key('EXIT'); check(r.saw('SPACE STATION, UHF', n), 'EXIT drops the digits');
  for (const c of '600000') await r.key(c); check(r.saw('600.000') && Math.abs(await freq() - 437.55) < 1e-4, '600 MHz is refused'); await r.shot('9-refused');
  n = r.shown.length; for (const c of '144500') await r.key(c);
  check(r.saw('TYPED FREQUENCY', n) && Math.abs(await freq() - 144.5) < 1e-4, '144.500 after it is taken, ' + await freq());
  await r.key('MENU'); n = r.shown.length; await r.shot('4-setup');
  await r.key('MENU'); check(r.saw('ISS 437', n), 'the setup changes the station');
  await r.key('DOWN'); await r.key('MENU'); check(r.saw('FLAT', n) && (await r.reg('2B') & 0x700) === 0x700, 'FILTERS FLAT: REG_2B');
  await r.key('DOWN'); await r.key('MENU'); check(r.saw('LARGE', n), 'PHONE PICTURE LARGE');
  await r.key('DOWN'); await r.key('MENU'); check(r.saw('-6 DB', n) && (await r.reg('48') >> 10 & 3) === 1, 'SOUND LEVEL: REG_48'); await r.shot('4-setup-changed');
  // cut off, in LARGE
  await r.key('EXIT'); r.play(wav('cut', 'robot36', '90')); await r.until(() => r.saw('ROBOT 2'), 20000, 'a picture comes');
  await r.until(() => r.saw('* CLEAR'), 25000, 'a signal that is lost ends it'); await r.wait(600); await r.shot('10-cut');
}
if (PART.includes('3')) {
  r.play(wav('pd120', 'pd120')); await r.until(() => r.saw('PD120 1'), 30000, 'a PD120 picture comes');
  await r.until(() => r.saw('* CLEAR'), 140000, 'and ends'); await r.wait(1500); await r.shot('pd120');
  await runs();
  for (let i = 0; i < 8; i++) check(near(r.px(8 + 16 * i, 45), BARS[i]), `   bar ${i + 1}: ${r.px(8 + 16 * i, 45)}`);
  check(near(r.px(64, 100), [128, 128, 128]), '   the gray ramp: ' + r.px(64, 100));
}
if (PART.includes('6')) { // the Doppler shift followed in a picture: no beep, so nothing of it is lost
  r.play(wav('keys', 'robot36')); await r.until(() => r.saw('ROBOT 1'), 20000, 'a picture comes');
  for (let i = 0; i < 3; i++) { await r.key('DOWN'); await r.wait(900); }
  check(r.saw('TUNED -7.5 KHZ') && Math.abs(await freq() - 437.5425) < 1e-4, 'DOWN three times in it: 7.5 kHz down, ' + await freq());
  await r.until(() => r.saw('* CLEAR'), 45000, 'it ends'); await r.wait(900); await r.shot('tuned-in-it');
  const o = []; for (let y = 16; y < 72; y++) if (!near(r.px(24, y), BARS[1], 60) || !near(r.px(88, y), BARS[5], 60)) o.push(y - 12);
  check(!o.length, 'no row of it has a fault: ' + (o.join(' ') || 'none'));
  const n = r.shown.length; await r.key('UP'); check(r.saw('TUNED -5.0 KHZ', n), 'after it UP tunes as before');
}
for (const [part, large] of [['4', false], ['5', true]]) if (PART.includes(part)) {
  r.raw('PHONE 1'); await r.until(() => r.saw('PHONE OK') || r.air.length, 3000, 'a phone joins'); await r.wait(600); await r.shot('phone');
  if (large) { for (const k of ['MENU', 'DOWN', 'DOWN', 'MENU', 'EXIT']) await r.key(k); }
  r.air.length = 0; r.play(wav('phone', 'robot36')); await r.until(() => r.saw('ROBOT'), 9000, 'a picture comes');
  if (!large) { // the phone goes away in the middle and comes again: it gets the kept picture from its first row
    await r.until(() => r.saw('ROBOT 3'), 30000, 'a third of it'); r.raw('PHONE 0'); await r.wait(3000); r.air.length = 0; r.raw('PHONE 1'); await r.wait(300); }
  await r.until(() => r.saw('* CLEAR'), 45000, 'and ends'); await r.until(() => r.saw('SENT TO PHONE'), 30000, 'SENT TO PHONE'); await r.wait(500); await r.shot('sent');
  const f = frames(r.air), start = f.filter(x => x.type === 1).at(-1)?.d, end = f.filter(x => x.type === 3).at(-1)?.d;
  check(f.filter(x => !x.ok).length <= 1, `   ${f.length} frames, ${f.filter(x => !x.ok).length} broken (the first may be a piece)`);
  const w = large ? 320 : 128, h = large ? 240 : 96;
  check(start && start[1] === 3 && (start[2] | start[3] << 8) === w && (start[4] | start[5] << 8) === h, `   START: Robot 36, ${w} x ${h}`);
  check(end && (end[1] | end[2] << 8) === (large ? 120 : 96) && !end[3], '   END: every row, no fault: ' + end);
  const Y = new Map(), id = start[0];
  for (const { d, type } of f.filter(x => x.ok && x.type === 2)) { if (d[0] !== id) continue; const row = d[1] | d[2] << 8, x = d[4] | d[5] << 8; (Y.get(`${row}/${d[3]}`) || Y.set(`${row}/${d[3]}`, []).get(`${row}/${d[3]}`)).push([x, d.slice(6)]); }
  if (!large) {
    let same = 0, n = 0;
    for (let y = 0; y < 96; y++) for (const [x, b] of Y.get(`${y}/0`) || []) for (let i = 0; i < b.length; i += 2) { const v = b[i] | b[i + 1] << 8; n++; same += near([(v >> 11) * 255 / 31, (v >> 5 & 63) * 255 / 63, (v & 31) * 255 / 31], r.px(x + i / 2, 12 + y), 60); }
    check(n === 96 * 128, `   every point came: ${n}`); check(same > .9 * n, `   and it is the picture on the radio: ${same} of ${n} alike`);
  } else {
    const ST = [0, 4, 10, 19, 32, 50, 78, 120], got = [...Y.keys()].length;
    check(got === 480, `   every row of each plane came: ${got} of 480`);
    const line = []; for (const [x, b] of Y.get('40/0')) { let v = b[0]; for (let i = 1; i < b.length; i++) for (const k of [b[i] & 15, b[i] >> 4]) { v = Math.min(255, Math.max(0, v + (k & 8 ? -1 : 1) * ST[k & 7])); line[x + (i - 1) * 2 + (k === b[i] >> 4 && line[x + (i - 1) * 2] !== undefined ? 1 : 0)] = v; } }
    const lum = BARS.map(([a, b, c]) => .299 * a + .587 * b + .114 * c);
    check(lum.every((v, i) => Math.abs(line[20 + 40 * i] - v) < 20), '   the bars in a row of it: ' + lum.map((_, i) => line[20 + 40 * i]));
  }
}
for (let i = 0; i < 4 && (await r.state()).includes('app SSTV'); i++) await r.key('EXIT');
check((await r.state()).includes('screen MAIN'), 'EXIT leaves'); await r.wait(300);
for (const x in was) check(await r.reg(x) === was[x], `   REG_${x} as before`);
if (PART.includes('2')) { const n = r.shown.length; await r.key('LAMP'); await r.wait(700); await r.key('MENU'); check(r.saw('FLAT', n) && r.saw('LARGE', n), 'opened again, the settings are kept'); }
r.end(); console.log(bad ? `${bad} FAILED` : 'all passed'); process.exit(bad ? 1 : 0);
