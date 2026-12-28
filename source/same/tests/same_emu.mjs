// WX ALERT 1.1 (WEATHER and the alerts, id 1) in the emulator, end to end, on a radio without the receive-audio wire: the sound
// comes from the DAC's output through HEAR (SYS_FEATURE_HEAR, Bandit 1.25). It opens on the strongest channel as WEATHER did, and
// Bandit Control's Listen gets the station's sound while it is open. A tornado warning made by tests/same_host.c is played into the converter
// (emu/boot_chain.py --listen out --same); the app shows it, beeps, and keeps it; a second alert and the list; EXIT leaves
// it listening as the main screen's mode, which hears a third; a new frequency ends that, and Listen and the key beeps are
// the radio's again. Last, on Bandit 1.24 (no HEAR) the app says it needs 1.25 and does nothing else.
// Pictures of the screens go to OUTDIR.
//   cd Open-UV5R-Mini-Bandit
//   UV5R_APPS=<the folder with same/ in it> node <this> OUTDIR [--old DIR_OF_A_1.24_BUILD]
import { spawn, execFileSync } from 'node:child_process';
import { createInterface } from 'node:readline';
import { mkdirSync, writeFileSync, existsSync } from 'node:fs';
import { deflateSync } from 'node:zlib';
import { pathToFileURL, fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';

const R = process.cwd();
const HERE = dirname(dirname(fileURLToPath(import.meta.url)));
const imp = p => import(pathToFileURL(`${R}/${p}`).href);
const { LineLink } = await imp('web/lib/remote.js');
const { decodeLine } = await imp('web/lib/audio.js');
const { buildExtra, extImage } = await imp('tests/userbuild.mjs');
const { readConf, readSection, putSetting, readOptions } = await imp('web/lib/settings.js');
const { PYTHON, ISA } = await imp('tests/python.mjs');
const OUT = resolve(process.argv[2] || 'build/tmp/same');
const OLD = process.argv.includes('--old') ? process.argv[process.argv.indexOf('--old') + 1] : null;
mkdirSync(OUT, { recursive: true });
mkdirSync('build/tmp', { recursive: true });

let bad = 0;
const check = (ok, what) => { bad += !ok; console.log((ok ? 'ok    ' : 'FAIL  ') + what); return ok; };
const DRIVEN = '266E739C', FREE = '244E739C';

// the alerts as sound: tests/same_host.c --wav
const WAV = {};
for (const [k, a] of [['tor', []], ['svr', ['--alert', '2']]]) {
  WAV[k] = `${HERE}/build/${k}.wav`;
  execFileSync(PYTHON, [`${HERE}/tests/same_host.py`, '--wav', WAV[k], ...a], { stdio: 'inherit' });
}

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
  constructor(ext, more = []) {
    super();
    this.shown = []; this.pins = []; this.got = 0; this.lcd = null; this.ends = [];
    this.p = spawn(PYTHON, ['emu/boot_chain.py', '--isa', ISA, '--serve', '--calib', '--lcd', '--shown', '--ext', ext, ...more], { stdio: ['pipe', 'pipe', 'inherit'] });
    this.p.on('exit', c => { if (!this.ended) { console.log('FAIL  the emulator ended: ' + c); process.exit(2); } });
    createInterface({ input: this.p.stdout }).on('line', l => {
      if (l.startsWith('#shown ')) { this.shown.push(l.slice(7).split(' ').slice(2).join(' ')); return; }
      if (l.startsWith('#pin ')) { const [, , con1, , mux, , timer, , ch] = l.split(' '); this.pins.push({ con1, mux, timer, ch }); return; }
      if (l.startsWith('#same ')) { this.ends.push(+l.slice(6)); return; }
      if (l.startsWith('#lcd ')) { const w = l.split(' '); if (w[2] !== 'same') this.lcd = w[2]; this.gotLcd?.(); return; }
      if (l[0] === '%' || l[0] === '&') { const x = decodeLine(l.slice(1)); if (x) this.got += x.samples.length; return; }
      if (l !== '.' && l[0] !== '#' && l[0] !== '~') this.gotText(l + '\n');
    });
  }
  async write(b) { this.p.stdin.write(new TextDecoder().decode(b).replace(/\r\n/, '\n') + '\n\n'); }
  cmd(c) { return super.cmd(c, 300000); }
  async state() { return (await this.cmd('state'))[0]; }
  async up() { return Number(/up_ms (\d+)/.exec(await this.state())[1]); }
  async wait(ms) { const t = await this.up(); while (await this.up() - t < ms) for (let i = 0; i < 20; i++) await this.cmd('ping'); }
  async until(f, ms, why) { const t = await this.up(); while (!f() && await this.up() - t < ms) for (let i = 0; i < 10; i++) await this.cmd('ping'); return check(!!f(), why); }
  async key(k, ms = 70) { await this.cmd(`key ${k} ${ms}`); await this.wait(250); }
  play(file, level = 150) { this.p.stdin.write(`SAME ${file} ${level}\n`); }
  signal(f) { this.p.stdin.write(`RX ${f}\n`); }
  saw(t, from = 0) { return this.shown.slice(from).some(s => s.includes(t)); }
  get pin() { return this.pins[this.pins.length - 1]; }
  async screen() {
    const got = new Promise(res => { this.gotLcd = res; });
    this.p.stdin.write('LCD\n');
    await this.cmd('ping'); await got; this.gotLcd = null;
    return this.lcd;
  }
  async shot(name, file = `${OUT}/${name}.png`, scale = 3) {
    await this.wait(300);
    png(await this.screen(), file, scale);
    console.log('shot  ' + file);
  }
  // pixels in a box that are not the color at (bx, by)
  async inked(x0, y0, x1, y1, bx = 2, by = 100) {
    const px = Buffer.from(await this.screen(), 'hex'), at = (x, y) => px.readUInt16BE((y * 128 + x) * 2);
    let n = 0;
    for (let y = y0; y <= y1; y++) for (let x = x0; x <= x1; x++) n += at(x, y) !== at(bx, by);
    return n;
  }
  async rows() { const out = []; for (const s of (await readConf(this)).sections) out.push(...await readSection(this, s.id)); return out; }
  async set(n, what) {
    const r = (await this.rows()).find(x => x.name === n), o = await readOptions(this, r);
    check(o.includes(what), `${n} can be ${what}`);
    await putSetting(this, r.id, o.indexOf(what));
  }
  async home() { for (let i = 0; i < 5 && !(await this.state()).includes('screen MAIN'); i++) await this.key('EXIT'); }
  async open() {
    await this.home();
    await this.set('LAMP PRESS', 'WX ALERT');
    await this.key('LAMP');
    await this.wait(1200);
    return check((await this.state()).includes('app WX_ALERT'), 'LAMP opens WX ALERT');
  }
  end() { this.ended = true; this.p.stdin.write('QUIT\n'); this.p.kill(); }
}

const app = await buildExtra('same');
check(app.api === (1 << 16 | 212) && app.id === 1 && Buffer.from(app.data)[32] === 1,
      `built: ${app.size} bytes, interface 1.${app.api & 0xFFFF}, id ${app.id} (WEATHER's)`);
const FILE = extImage([app], 'build/tmp/same_ext.bin', null, true);
// for Bandit 1.24, which takes no app at id 1 (updater.c shelf_id): the same app at a people's id, to see its notice
const FILE_OLD = extImage([{ ...app, data: Buffer.from(app.data), id: 30 }], 'build/tmp/same_ext_old.bin', null, true);

// ---------------------------------------------------------------- Bandit 1.25, no wire: the DAC's output
let r = new Emu(FILE, ['--listen', 'out', '--same']);
await r.cmd('ping');
await r.cmd('events 1');
for (const x of await r.rows()) if (x.name === 'DUAL WATCH') await putSetting(r, x.id, 0);
await r.home();
await r.wait(1500);
r.signal(16247500);                                   // a station on WX3, 162.475: the strongest
let from = r.shown.length;
await r.open();
await r.until(() => r.pin && r.pin.mux === '71', 3000, 'it hears');
check(r.pin && r.pin.con1 === FREE && r.pin.mux === '71' && r.pin.ch === '15' && r.pin.timer === '1',
      'from the DAC\'s output (no wire in this radio), let go of and read on channel 15: ' + JSON.stringify(r.pin));
check(r.saw('162.475', from) && r.saw('NOAA / CANADA', from), 'as WEATHER: it opens on the strongest, WX3 162.475');
from = r.shown.length;
await r.key('UP');
check(r.saw('162.425', from), 'UP: the next one, WX4 162.425');
from = r.shown.length;
await r.key('7');
check(r.saw('162.525', from), '7: WX7 162.525');
from = r.shown.length;
await r.key('*');
await r.wait(800);
check(r.saw('162.475', from), '*: the strongest again, WX3');
await r.shot('same-1-listening');

// Bandit Control's Listen while it is open: the same sound
const a0 = (await r.cmd('audio 1'))[0];
r.got = 0;
await r.wait(1500);
check(r.got > 3000 && r.pin.mux === '71', `Listen gets the station's sound while WX ALERT hears (${a0}; ${r.got} samples)`);

// a tornado warning, with Listen on
from = r.shown.length;
let pfrom = r.pins.length;
r.got = 0;
r.play(WAV.tor);
await r.until(() => r.saw('TORNADO WARNING', from), 30000, 'the tornado warning is decoded and shown');
check(r.got > 30000, `and Listen had it all the while, at 6 kHz (${r.got} samples)`);
await r.cmd('audio 0');
check(r.saw('WARNING', from) && r.saw('WEATHER SERVICE', from) && r.saw('KCLE/NWS', from), 'its level, who sent it, and the sender');
check(r.saw('DAY 159 18:29Z', from), 'issued day 159 at 18:29 UTC');
check(r.saw('0:30 TO 18:59Z', from), 'for 30 minutes, to 18:59 UTC');
check(r.saw('OH 173 OH 051', from) || r.shown.slice(from).some(s => /OH 173/.test(s) && /OH 051/.test(s)), 'the areas: Ohio 173 and 051');
check(r.shown.slice(from).some(s => /OH 069\/NW/.test(s)), 'and a part of Ohio 069 (its northwest)');
check(!r.pins.slice(pfrom).some(x => x.con1 === DRIVEN), 'no beep yet: the station\'s own tone is to come');
await r.shot('same-2-alert');
await r.shot('same', `${HERE}/same.png`, 4);           // the app's picture
const endedBefore = await r.inked(84, 16, 124, 23);
await r.until(() => r.saw('1050 HZ ALERT TONE', from), 15000, 'the 1050 Hz attention tone is told');
await r.until(() => r.pins.slice(pfrom).some(x => x.con1 === DRIVEN), 8000, 'after the tone, it beeps (the beeps take the output)');
await r.until(() => r.saw('END OF MESSAGE', from), 25000, 'the end of message is told');
await r.until(() => r.ends.length >= 1, 25000, 'the sound has all been heard');
await r.wait(1500);
check(r.pin.con1 === FREE, 'after the beeps the output is let go of again');
const endedAfter = await r.inked(84, 16, 124, 23);
check(endedBefore < 20 && endedAfter > 150, `the alert is marked ENDED (a badge drawn: ${endedBefore} then ${endedAfter} pixels)`);
check(r.shown.slice(from).filter(s => s.includes('TORNADO WARNING')).length >= 1, 'one alert, not three');
await r.shot('same-3-alert-ended');

// a second, a severe thunderstorm warning in Texas, then the list
await r.key('EXIT');
from = r.shown.length;
r.play(WAV.svr);
await r.until(() => r.saw('SEVERE THUNDERSTORM', from), 30000, 'a second alert, a severe thunderstorm warning');
check(r.saw('TX 201', from) && r.saw('KHGX/NWS', from), 'in Texas (FIPS 48), from Houston');
await r.until(() => r.ends.length >= 2, 25000, 'its sound has all been heard');
await r.wait(800);
await r.key('MENU');
await r.wait(500);
from = r.shown.length;
await r.key('UP');
check(r.saw('ALERTS HEARD', from) && r.saw('SEVERE THUNDERS', from) && r.saw('TORNADO WARNING', from), 'MENU: both on the list, newest first');
await r.shot('same-4-list');
await r.key('DOWN');
await r.key('MENU');
from = r.shown.length;
await r.wait(400);
check(r.saw('TORNADO WARNING') && (await r.state()).includes('app WX_ALERT'), 'MENU opens the one chosen');
await r.key('EXIT');
await r.key('EXIT');

// EXIT: it stays on the side as the main screen's mode, and hears there
await r.key('EXIT');
await r.wait(2500);
let s = await r.state();
check(s.includes('screen MAIN') && /mode WX_ALERT/.test(s), 'EXIT: the main screen, WX ALERT as its mode: ' + s);
check(/freq 162\.475 /.test(s), 'the side on the channel, 162.475');
check(r.pin.con1 === FREE && r.pin.mux === '71', 'the mode hears from the output too');
const a1 = (await r.cmd('audio 1'))[0];
r.got = 0;
await r.wait(1500);
check(r.got > 3000 && r.pin.mux === '71', `with the squelch open, Listen gets the mode's sound (${a1}; ${r.got} samples)`);
await r.cmd('audio 0');
await r.shot('same-5-main-mode');
const line = async () => (await r.screen()).slice(112 * 256);   // the bottom line, as pixels
const before = await line();
pfrom = r.pins.length;
r.play(WAV.tor);
await r.until(() => r.pins.slice(pfrom).some(x => x.con1 === DRIVEN), 30000, 'closed, it still hears: an alert beeps on the main screen');
check(await line() !== before, 'and the bottom line says it (the main screen\'s own font: see same-6-main-alert.png)');
await r.shot('same-6-main-alert');
await r.until(() => r.ends.length >= 3, 25000, 'its sound has all been heard');

// a new frequency ends it; Listen and the beeps are the radio's again
for (const c of '145520') await r.key(c);
await r.wait(3000);
s = await r.state();
check(!/mode WX_ALERT/.test(s), 'a new frequency: it no longer stays: ' + s);
check(r.pin.con1 === DRIVEN, 'HEAR stopped: the output is the DAC\'s again');
r.signal(1);
await r.wait(500);
check(/^audio 1 out \d at 6$/.test((await r.cmd('audio 1'))[0]), 'Listen starts ("audio 1 out ... at 6")');
r.got = 0;
await r.wait(1500);
check(r.got > 3000 && r.pin.con1 === FREE && r.pin.mux === '71', `Listen's sound comes from the output (${r.got} samples)`);
pfrom = r.pins.length;
await r.key('UP');
await r.wait(800);
check(r.pins.slice(pfrom).some(x => x.con1 === DRIVEN) && r.pin.con1 === FREE, 'a key beep takes the output and gives it back to Listen');
await r.cmd('audio 0');
r.signal(0);

// the list was kept: the app opened again has the three, and the mode's alert on top
await r.home();
await r.key('LAMP');
await r.wait(1500);
from = r.shown.length;
await r.key('MENU');
await r.key('UP');
check(r.saw('TORNADO WARNING', from) && r.saw('SEVERE THUNDERS', from) && r.shown.slice(from).includes('3'),
      'opened again: three on the list, the one the mode heard on top');

// 0 off: EXIT closes it, and the radio's sound is its own at once
await r.key('EXIT');
from = r.shown.length;
await r.key('0');
check(r.saw('CLOSES ON EXIT', from), '0: it closes on EXIT');
await r.key('EXIT');
await r.wait(2500);
s = await r.state();
check(s.includes('screen MAIN') && !/mode WX_ALERT/.test(s), 'EXIT closes it: ' + s);
check(r.pin.con1 === DRIVEN, 'closed: the output is the DAC\'s again');
r.signal(1);
await r.wait(500);
await r.cmd('audio 1');
r.got = 0;
await r.wait(1500);
check(r.got > 3000, `Listen's sound comes (${r.got} samples)`);
await r.cmd('audio 0');
r.end();

// ---------------------------------------------------------------- the same app on Bandit 1.24: no HEAR
if (OLD && existsSync(`${OLD}/firmware.elf`)) {
  r = new Emu(FILE_OLD, ['--dir', OLD, '--listen', 'out']);
  await r.cmd('ping');
  for (const x of await r.rows()) if (x.name === 'DUAL WATCH') await putSetting(r, x.id, 0);
  await r.home();
  await r.wait(1500);
  from = r.shown.length;
  await r.open();
  await r.wait(800);
  check(r.saw('NEEDS BANDIT 1.25', from), 'Bandit 1.24: it says NEEDS BANDIT 1.25');
  check(!r.pins.some(x => x.mux === '71'), 'and reads nothing from the output');
  check(!(await r.state()).includes('freq 162'), 'nor tunes anything: ' + await r.state());
  await r.shot('same-7-needs-125');
  await r.key('EXIT');
  await r.wait(1500);
  s = await r.state();
  check(s.includes('screen MAIN') && !/mode WX_ALERT/.test(s), 'EXIT: closed, not staying');
  r.end();
} else
  console.log('skip  Bandit 1.24 (no --old DIR given)');

console.log(bad ? bad + ' FAILED' : 'same emu: all passed');
process.exit(bad ? 1 : 0);
