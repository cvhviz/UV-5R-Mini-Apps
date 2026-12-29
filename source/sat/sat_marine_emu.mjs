// SAT and MARINE in the built image in the emulator: what the keys do, what is tuned and shown, and the radio after EXIT.
// PART=sat|marine UV5R_APPS=<folder with sat/ and marine/> node <this> [OUTDIR], in Open-UV5R-Mini-Bandit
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
const OUT = process.argv[2], PART = process.env.PART || 'sat';   // PART=sat or PART=marine: which app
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
  async shot(name) {
    if (!OUT) return;
    const g = new Promise(res => { this.gotLcd = res; });
    this.raw('LCD'); await this.cmd('ping'); await g;
    png(this.lcd, `${OUT}/${name}.png`);
    if (name === PART + '-2') png(this.lcd, `${OUT}/${PART}.png`, 4);
  }
  end() { this.ended = true; this.raw('QUIT'); this.p.kill(); }
}


const NAME = PART.toUpperCase(), app = await buildExtra(PART);
check(app.name === NAME, `${NAME} builds: ${app.size} bytes, interface 1.${app.api & 0xFFFF}`);
const r = new Emu(extImage([app], `build/tmp/${PART}_ext.bin`, null, true));
await r.cmd('ping'); await r.cmd('events 1');
for (const x of await r.rows()) if (x.name === 'DUAL WATCH') await putSetting(r, x.id, 0);
await r.home();
for (const c of '145565') await r.key(c);
await r.wait(1700);
r.raw('FLOOR 76');
await r.set('LAMP PRESS', NAME);
await r.key('LAMP'); await r.wait(500);
let n = 0;
const did = async (k, text, what) => { n = r.shown.length; await r.key(k); await r.wait(100); check([].concat(text).every(t => r.saw(t, n)), what + (process.env.V ? ' ' + r.shown.slice(n).join('|') : '')); };
const tuned = async () => ((await r.reg('39')) * 65536 + await r.reg('38')) / 1e5;
const heard = async () => (await r.reg('47') >> 8 & 15) !== 0;           // the receive audio on
// what the receiver reads from now on: dBm, and REG_65's noise (a radio: 60 and more on noise alone, low on a signal)
let trk = 0;
const air = (dbm, noise) => { const f = `build/tmp/${PART}_track${trk++}.json`; writeFileSync(f, JSON.stringify([[0, (dbm + 160) * 2, noise, noise > 50 ? 200 : 10, 0, 0]])); r.raw('TRACK ' + f); };
async function squelch(key) { const f0 = PART === 'sat' ? 437.808 : 161.8;                                             // the app at its default level
  air(-118, 70); await r.wait(1500);
  check(!await heard(), 'noise: the speaker is off');
  air(-100, 70); await r.wait(1500);
  check(!await heard(), 'loud noise, no carrier: still off');
  check(Math.abs(await tuned() - f0) < .003, 'quiet for a while, and still on the frequency: ' + await tuned());
  air(-90, 20); await r.wait(500);
  check(await heard(), 'a signal: the speaker is on');
  await r.shot(PART + '-2');
  air(-118, 70); await r.wait(700);
  check(!await heard(), 'it is gone: off again');
  for (let i = PART === 'sat' ? 1 : 2; i <= 5; i++) await r.key(key);   // SAT starts at 1, MARINE at 2
  check(await heard(), 'SQ OFF: always on, as before');
}
if (PART === 'marine') {
  check(r.saw('CH 16') && r.saw('156.800'), 'it opens on channel 16');
  await r.shot('marine-1');
  await did('2', 'CH 2_', 'a digit waits for the next'); await did('4', ['CH 24', '157.200'], 'channel 24, the ship side');
  await did('EQ', '161.800', '= is the coast side');
  check(Math.abs(await tuned() - 161.8) < .003, 'the chip is there: ' + await tuned());
  await squelch('MENU'); await r.shot('marine-3');
  await did('UP', ['CH 25', '161.850'], 'UP is the next'); await did('EQ', '157.250', '= is the ship again');
  await did('*', ['CH 16', 'DISTRESS'], '* is channel 16');
  await r.key('2'); await did('9', 'CH 16', 'there is no channel 29: it stays');
  await did('DOWN', ['CH 15', '156.750'], 'DOWN is the one before');
} else {
  check(r.saw('ISS FM') && r.saw('PO-101') && r.saw('45 DEG'), 'it opens on the list, 45 degrees');
  await r.shot('sat-1');
  await did('6', '50 DEG', '6: a higher pass'); await did('4', '45 DEG', '4: a lower one');
  await did('DOWN', 'ISS APRS', 'DOWN is the next satellite'); check(Math.abs(await tuned() - 145.828) < .002, 'tuned there: ' + await tuned());
  await did('DOWN', 'SO-50', 'and the next'); await r.shot('sat-4'); await r.key('UP'); await did('UP', 'ISS FM', 'UP the one before');
  await did('MENU', 'LEFT 10:1', 'MENU starts the pass');
  for (let i = 0; i < 40; i++) await r.key('1');
  n = r.shown.length; await r.wait(8000);
  const el = +(/(\d+) DEG/.exec([...r.shown].reverse().find(x => / DEG$/.test(x)))[1]);
  check(el > 5 && el < 45, 'moved on 200 s: ' + el + ' degrees');
  const f = await tuned(); check(f > 437.8 && f < 437.812, 'the chip follows: ' + f);
  await squelch('*'); await r.shot('sat-3');
  await did('3', 'LEFT', '3 puts it 5 s later');
  await did('EXIT', 'START WHEN IT RISES', 'EXIT stops the pass'); check((await r.state()).includes('app SAT'), 'and stays in SAT');
}
r.raw('TRACK 0');
await r.key('EXIT'); await r.home(); await r.wait(300);
check((await r.state()).includes('freq 145.565'), 'after EXIT the side is as it was: ' + await r.state());
check(Math.abs(await tuned() - 145.565) < .003, 'and so is the chip: ' + await tuned());
await r.key('LAMP'); await r.wait(500);
r.raw('FLOOR 76'); await r.wait(500);
check(await heard(), 'the squelch chosen, OFF, is kept');
await r.shot(PART + '-5');
r.end(); console.log(bad ? `${PART}: ${bad} failed` : `${PART}: all passed`); process.exit(bad ? 1 : 0);
