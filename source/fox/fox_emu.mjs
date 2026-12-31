// FOX HUNT in the built image in the emulator (emu/boot_chain.py): a fox whose level is set here, the attenuator's registers,
// marks, a fox that sends now and then, the tone, and the radio after EXIT. The emulator does not model the chip's gain: with ATT
// on, the level that such a chip would read is set by hand.
//   cd Open-UV5R-Mini-Bandit; PYTHON=... PI32V2_TOOLS=... UV5R_APPS=<the folder with fox/ in it> node <this> [OUTDIR]
// OUTDIR: the screens as PNG, and fox.png (4x), the app's picture.
import { spawn } from 'node:child_process';
import { createInterface } from 'node:readline';
import { mkdirSync, writeFileSync } from 'node:fs';
import { deflateSync } from 'node:zlib';
import { pathToFileURL } from 'node:url';

const imp = p => import(pathToFileURL(`${process.cwd()}/${p}`).href);
const { LineLink } = await imp('web/lib/remote.js');
const { buildExtra, extImage } = await imp('tests/userbuild.mjs');
const { readConf, readSection, readOptions, putSetting } = await imp('web/lib/settings.js');
const { PYTHON, ISA } = await imp('tests/python.mjs');
const OUT = process.argv[2], PART = process.env.PART || '';   // PART=1 the meter and the attenuator, 2 the rest, 3 AM FIX; all at once is quicker
if (OUT) mkdirSync(OUT, { recursive: true });
mkdirSync('build/tmp', { recursive: true });
let bad = 0;
const check = (ok, what) => { bad += !ok; console.log((ok ? 'ok    ' : 'FAIL  ') + what); return ok; };

function png(hex, file, s = 3) {
  const px = Buffer.from(hex, 'hex'), W = 128 * s, raw = Buffer.alloc((W * 3 + 1) * W);
  for (let y = 0; y < W; y++) for (let x = 0; x < W; x++) {
    const v = px.readUInt16BE(((y / s | 0) * 128 + (x / s | 0)) * 2), o = y * (W * 3 + 1) + 1 + x * 3;
    raw[o] = (v >> 11 & 31) * 255 / 31; raw[o + 1] = (v >> 5 & 63) * 255 / 63; raw[o + 2] = (v & 31) * 255 / 31;
  }
  const T = []; for (let n = 0; n < 256; n++) { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ c >>> 1 : c >>> 1; T[n] = c >>> 0; }
  const crc = b => { let c = ~0; for (const x of b) c = T[(c ^ x) & 255] ^ c >>> 8; return ~c >>> 0; };
  const chunk = (t, d) => { const l = Buffer.alloc(4); l.writeUInt32BE(d.length); const td = Buffer.concat([Buffer.from(t), d]), c = Buffer.alloc(4); c.writeUInt32BE(crc(td)); return Buffer.concat([l, td, c]); };
  const ih = Buffer.alloc(13); ih.writeUInt32BE(W, 0); ih.writeUInt32BE(W, 4); ih[8] = 8; ih[9] = 2;
  writeFileSync(file, Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', ih), chunk('IDAT', deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]));
}

class Emu extends LineLink {
  constructor(ext) {
    super();
    this.shown = []; this.beeps = 0;
    this.p = spawn(PYTHON, ['emu/boot_chain.py', '--isa', ISA, '--serve', '--lcd', '--shown', '--calls', 'RADIO_Beep', '--ext', ext], { stdio: ['pipe', 'pipe', 'inherit'] });
    this.p.on('exit', c => { if (!this.ended) { console.log('FAIL  the emulator ended: ' + c); process.exit(2); } });
    createInterface({ input: this.p.stdout }).on('line', l => {
      if (l.startsWith('#shown ')) { this.shown.push(l.slice(7).split(' ').slice(2).join(' ')); return; }
      if (l.startsWith('#call RADIO_Beep')) { this.beeps++; return; }
      if (l.startsWith('#bk ')) { this.bk = parseInt(l.split(' ')[2], 16); this.gotBk?.(); return; }
      if (l.startsWith('#lcd ')) { const w = l.split(' '); if (w[2] !== 'same') this.lcd = w[2]; this.gotLcd?.(); return; }
      if (l !== '.' && l[0] !== '#') this.gotText(l + '\n');
    });
  }
  async write(b) { this.p.stdin.write(new TextDecoder().decode(b).replace(/\r\n/, '\n') + '\n\n'); }
  cmd(c) { return super.cmd(c, 300000); }
  raw(l) { this.p.stdin.write(l + '\n'); }
  async state() { return (await this.cmd('state'))[0]; }
  async up() { return Number(/up_ms (\d+)/.exec(await this.state())[1]); }
  async wait(ms) { const t = await this.up(); while (await this.up() - t < ms) for (let i = 0; i < 10; i++) await this.cmd('ping'); }
  async key(k) { await this.cmd(`key ${k} 70`); await this.wait(200); }
  async reg(r) { const g = new Promise(res => { this.gotBk = res; }); this.raw(`BK ${r}`); await this.cmd('ping'); await g; return this.bk; }
  saw(t, from = 0) { return this.shown.slice(from).some(s => s.includes(t)); }
  async rows() { const out = []; for (const s of (await readConf(this)).sections) out.push(...await readSection(this, s.id)); return out; }
  async set(n, what) { const r = (await this.rows()).find(x => x.name === n), o = await readOptions(this, r); await putSetting(this, r.id, o.indexOf(what)); }
  async home() { for (let i = 0; i < 5 && !(await this.state()).includes('screen MAIN'); i++) await this.key('EXIT'); }
  // a fox at so many dBm where the radio is; null: silent
  fox(dbm) { this.raw(dbm === null ? 'RX 0' : `RX 14556500 ${(dbm + 160) * 2}`); }
  async shot(name) {
    if (!OUT) return;
    const g = new Promise(res => { this.gotLcd = res; });
    this.raw('LCD'); await this.cmd('ping'); await g;
    png(this.lcd, `${OUT}/${name}.png`);
    if (name === '3-marked') png(this.lcd, `${OUT}/fox.png`, 4);
  }
  end() { this.ended = true; this.raw('QUIT'); this.p.kill(); }
}

const app = await buildExtra('fox');
check(app.name === 'FOX HUNT' && (app.api & 0xFFFF) <= 212, `FOX HUNT builds: ${app.size} bytes, interface 1.${app.api & 0xFFFF}`);
const r = new Emu(extImage([app], 'build/tmp/fox_ext' + PART + '.bin', null, true));
await r.cmd('ping'); await r.cmd('events 1');
for (const x of await r.rows()) if (x.name === 'DUAL WATCH') await putSetting(r, x.id, 0);
await r.home();
for (const c of '145565') await r.key(c);
await r.wait(1700);
r.raw('FLOOR 76');                       // -122 dBm of noise
await r.set('LAMP PRESS', 'FOX HUNT');
const g0 = await r.reg('13'), a0 = await r.reg('7E');

await r.key('LAMP');
check((await r.state()).includes('app FOX_HUNT'), 'LAMP opens it: ' + await r.state());
await r.wait(1000);
check(r.saw('145.565') && r.saw('WAIT') === false || r.saw('--'), 'nothing heard yet: no level');
check(r.beeps === 0, 'and no tone on noise');
await r.shot('1-waiting');

let n, b0, t0;
if (!PART || PART === '1') {
// the fox comes on, far away
n = r.shown.length;
r.fox(-100);
await r.wait(1200);
check(r.saw('-100', n), 'a fox at -100 dBm shows as -100');
check(r.saw('S7', n), 'as S7 (S8 is -99)');
b0 = r.beeps; t0 = await r.up();
await r.wait(10000);
const slow = (r.beeps - b0) / (await r.up() - t0) * 1000;
check(slow > 1.5 && slow < 3, `the tone, ${slow.toFixed(1)} a second`);
await r.shot('2-heard');
n = r.shown.length;
await r.key('MENU');
check(r.saw('MARK 1: -100', n), 'MENU marks this stop');

// nearer
n = r.shown.length;
r.fox(-78);
await r.wait(1000);
check(r.saw('STRONGER', n) && r.saw('+22 DB', n), 'nearer: STRONGER, +22 dB');
check(r.saw('PEAK -78', n), 'the highest is kept');
b0 = r.beeps; t0 = await r.up();
await r.wait(10000);
const fast = (r.beeps - b0) / (await r.up() - t0) * 1000;
check(fast > slow * 1.3, `the tone is faster: ${fast.toFixed(1)} a second`);
await r.shot('3-marked');

// close by: the attenuator
n = r.shown.length;
r.fox(-44);
await r.wait(1000);
check(r.saw('STRONG: UP ADDS ATT', n), 'near the top of the meter it says to add attenuation');
await r.shot('4-strong');
n = r.shown.length;
await r.key('UP'); await r.key('UP');
r.fox(-65);                              // what a chip with 21 dB less gain reads
await r.wait(1000);
const g2 = await r.reg('13'), a2 = await r.reg('7E');
check(a2 >> 12 === 0xB && (g2 & 0x3FF) === 0x33C, `UP twice: the gain is held (REG_7E ${a2.toString(16)}, REG_13 ${g2.toString(16)})`);
const att = r.shown.slice(n).filter(s => /^ATT \d/.test(s)).pop(), lvl = r.shown.slice(n).filter(s => /^-\d+$/.test(s)).pop();
console.log('      ' + att + ', level ' + lvl);
check(Math.abs(+lvl + 44) <= 2 && r.saw('EST', n), 'the level with the attenuator added back is the fox\'s again, marked EST');
await r.shot('5-attenuator');
for (let i = 0; i < 4; i++) await r.key('UP');
n = r.shown.length;
await r.key('UP');
check(r.saw('ALL OF IT IS ON', n), 'at the last step UP says so');
const gmax = await r.reg('13');
check((gmax & 0x3FF) === 0, 'all of it: REG_13 ' + gmax.toString(16));
for (let i = 0; i < 6; i++) await r.key('DOWN');
check(await r.reg('13') === g0 && await r.reg('7E') === a0, 'DOWN to OFF: both registers as they were');

}
if (!PART || PART === '2') {
// it goes quiet, and comes back: when is it due
r.fox(-100);
await r.wait(1000);
await r.key('MENU');
r.fox(-90);
await r.wait(1000);
n = r.shown.length;
r.fox(null);
await r.wait(1500);
b0 = r.beeps;
check(r.saw('HOLD', n) || r.saw('QUIET 0:0', n), 'quiet: the last level stays');
await r.wait(3500);
check(r.beeps === b0, 'and no tone');
check(r.saw('QUIET 0:04', n), 'it counts how long');
await r.shot('6-quiet');
n = r.shown.length;
r.fox(-88);
await r.wait(1000);
check(r.shown.slice(n).some(s => /^EVERY \d:\d\d$/.test(s)), 'back: how often it comes (' + r.shown.slice(n).find(s => s.startsWith('EVERY')) + ')');
n = r.shown.length;
r.fox(null);
await r.wait(1500);
check(r.shown.slice(n).some(s => /^NEXT \d:\d\d$/.test(s)), 'quiet again: when it is due (' + r.shown.slice(n).find(s => s.startsWith('NEXT')) + ')');
await r.shot('7-due');

// the keys that are left
n = r.shown.length;
r.fox(-90);
await r.key('*');
check(r.saw('TONE OFF', n), '* turns the tone off');
b0 = r.beeps;
await r.wait(3000);
check(r.beeps === b0, 'no tone then');
check(r.saw('NO TONE', n), 'and the screen says so');
await r.shot('8-no-tone');
await r.key('*');
n = r.shown.length;
r.fox(null); r.raw('FLOOR 110');         // a noisy place: -105 dBm
await r.wait(1500);
await r.key('1');
check(r.saw('HEARS OVER -99', n), '1 takes the noise here as the floor');
await r.wait(1200);
b0 = r.beeps;
await r.wait(1500);
check(r.beeps === b0, 'the noise makes no tone now');
n = r.shown.length;
await r.key('0');
check(r.saw('NEW HUNT', n) && r.saw('--', n), '0 begins a new hunt');

// left with the attenuator on
r.raw('FLOOR 76');
await r.key('UP'); await r.key('UP'); await r.key('UP');
check(await r.reg('13') !== g0, 'the attenuator on, then EXIT');
await r.key('EXIT');
await r.home();
check(await r.reg('13') === g0 && await r.reg('7E') === a0, 'the chip\'s gain is as it was after EXIT');
check((await r.state()).includes('freq 145.565'), 'and the side: ' + await r.state());
}
if (!PART || PART === '3') {
// AM FIX (1.26, NRF: build/fw's firmware.bin) has the gain: it is left alone
await r.home();
for (const on of ['ON', 'OFF']) {
  await r.set('AM FIX', on);
  await r.home();
  for (const c of '132800') await r.key(c);
  await r.wait(1700);
  r.raw(`RX 13280000 ${(-60 + 160) * 2}`);
  await r.wait(1000);
  const a = await r.reg('7E'), g = await r.reg('13');
  check((a >> 15 === 1) === (on === 'ON'), `airband, AM FIX ${on}: REG_7E ${a.toString(16)}, REG_13 ${g.toString(16)}`);
  n = r.shown.length;
  await r.key('LAMP');
  check((await r.state()).includes('app FOX_HUNT'), 'FOX HUNT opens');
  await r.wait(1000);
  await r.key('UP');
  if (on === 'ON') {
    check(r.saw('AM FIX SETS THE GAIN', n), 'UP says who sets the gain');
    check(!r.saw('EST', n), 'and no attenuation is claimed');
    await r.shot('9-am-fix');
  } else check(await r.reg('7E') >> 12 === 0xB && r.saw('EST', n), 'UP attenuates');
  await r.key('EXIT');
  await r.home();
  check(await r.reg('7E') === a && (on === 'ON' || await r.reg('13') === g), 'after EXIT the gain control is as it was');
}
}
r.end();
console.log(bad ? `fox_emu: ${bad} failed` : 'fox_emu: all passed');
process.exit(bad ? 1 : 0);
