// AIRBAND and RAILROAD in the built image in the emulator (NRF: build/fw's firmware.bin; NRFB=<folder> with core/, and firmware.bin and .elf of NRFB).
// PART=airband|railroad UV5R_APPS=<folder with both> node <this> [OUTDIR], in Open-UV5R-Mini-Bandit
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
const OUT = process.argv[2], PART = process.env.PART || 'airband';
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
    this.p = spawn(PYTHON, ['emu/boot_chain.py', '--isa', ISA, '--serve', '--lcd', '--shown', '--calls', 'RADIO_Beep', '--ext', ext, ...(process.env.NRFB ? ['--dir', process.env.NRFB] : [])], { stdio: ['pipe', 'pipe', 'inherit'] });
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
    if (name === PIC) png(this.lcd, `${OUT}/${PART}.png`, 4);
  }
  end() { this.ended = true; this.raw('QUIT'); this.p.kill(); }
}



const PIC = { airband: '3-heard', railroad: '2-heard' }[PART];
const NAME = PART.toUpperCase(), app = await buildExtra(PART);
check(app.name === NAME, `${NAME} builds: ${app.size} bytes, interface 1.${app.api & 0xFFFF}`);
const r = new Emu(extImage([app], `build/tmp/${PART}${process.env.NRFB ? '_nrfb' : ''}_ext.bin`, null, true));
await r.cmd('ping'); await r.cmd('events 1');
for (const x of await r.rows()) if (x.name === 'DUAL WATCH') await putSetting(r, x.id, 0);
await r.home();
for (const c of '145565') await r.key(c);
await r.wait(1700);
r.raw('FLOOR 76');
await r.set('LAMP PRESS', NAME);
const was = {}; for (const x of ['47', '43', '73', '13', '7E', '31', '42', '2A', '2B']) was[x] = await r.reg(x);
let n = 0;
const did = async (k, text, what, ms = 100) => { n = r.shown.length; for (const c of [].concat(k)) await r.key(c); await r.wait(ms); check([].concat(text).every(t => r.saw(t, n)), what + (process.env.V ? ' ' + r.shown.slice(n).join('|') : '')); };
const tuned = async () => ((await r.reg('39')) * 65536 + await r.reg('38')) / 1e5;
const on = async f => { const t = await tuned(); return Math.abs(t - f) < .0021 || t; };
const heard = async () => (await r.reg('47') >> 8 & 15) !== 0;
const sig = (f, dbm) => r.raw(f ? `RX ${Math.round(f * 1e5)} ${(dbm + 160) * 2}` : 'RX 0');
const until = async (f, ms) => { const t = await r.up(); while (await r.up() - t < ms) { if (await f()) return true; await r.cmd('ping'); } return false; };
await r.key('LAMP'); await r.wait(400);

if (PART === 'airband') {
  check(r.saw('121.500') && r.saw('EMERGENCY') && r.saw('COMMON US'), 'it opens on the common list, at 121.5');
  check(await on(121.5) === true, 'the chip is there'); check(!await heard(), 'and quiet');
  await r.shot('1-quiet');
  await did('UP', ['122.750', 'PLANE TO PLANE'], 'UP is the next');
  // names and carriers
  for (const [typed, shown, f] of [['118005', '118.005', 118], ['118010', '118.010', 118.00833], ['118015', '118.015', 118.01667], ['132800', '132.800', 132.8], ['136975', '136.975', 136.975]]) {
    await did([...typed], [shown], 'typed ' + typed);
    const t = await tuned(); check(Math.abs(t - f) < .00002 || (await on(f)) === true, `   its carrier: ${t}`);
  }
  await did([...'11802'], '118.025', 'two decimals: 118.02 is 118.025', 2300);
  await did([...'118020'], 'NO SUCH CHANNEL', '118.020 is none');
  await did([...'140000'], '108 TO 137 MHZ ONLY', '140 MHz is refused');
  await did('5', 'STARTS WITH 1', 'and so is a 5');
  // a call, in AM
  await did([...'118300'], '118.300', 'a tower at 118.300');
  sig(118.3, -85); check(await until(heard, 1500), 'a signal is heard');
  if (process.env.NRFB) check((await r.reg('47') >> 8 & 15) === 1 && await r.reg('42') === 0x6F5C && await r.reg('2B') === 0x0500, 'as stock NRFB has its airband (REG_47 ' + (await r.reg('47')).toString(16) + ', REG_42 ' + (await r.reg('42')).toString(16) + ')');
  else check((await r.reg('47') >> 8 & 15) === 7, 'as AM on NRF (REG_47 ' + (await r.reg('47')).toString(16) + ')');
  await r.wait(400); await r.shot('2-typed');
  sig(0); check(await until(async () => !await heard(), 1500), 'and quiet after it');
  // save it
  await did('MENU', ['SQUELCH', 'SAVE 118.300'], 'MENU: the setup, at SAVE'); await r.shot('4-menu');
  await did('MENU', ['TOWER', 'APPROACH', 'AIRPORT 1'], 'where to save'); await r.shot('5-save');
  await did('MENU', 'AIRPORT NAME', 'saved as the tower, and a name is asked');
  await did(['5', '2', '#', '1', 'MENU'], ['JA1', '118.300', 'TOWER'], 'the airport has its name', 200);
  await did([...'121900'], '121.900', 'ground'); await did(['MENU', 'MENU', 'DOWN', 'MENU'], ['GROUND', 'JA1', '2/6'], 'saved as ground');
  await did('DOWN', ['118.300', 'TOWER', '1/6'], 'DOWN: the tower'); await did('DOWN', ['121.900', '2/6'], 'and round, over the empty places');
  await did('EQ', ['COMMON US', '121.500'], '= the common list'); await did('EQ', ['JA1', '118.300'], 'and the airport again');
  sig(118.3, -80); await until(heard, 1500); await r.wait(500); await r.shot('3-heard'); sig(0); await r.wait(1500);
  // the watch
  n = r.shown.length; const seen = new Set();
  await until(async () => { seen.add((await tuned()).toFixed(3)); return false; }, 4500);
  check(seen.has('121.500') && seen.has('118.300'), 'quiet, 121.5 is looked at: ' + [...seen]);
  check(!r.saw('121.500', n), 'without a word on the screen');
  sig(121.5, -80); check(await until(heard, 4000) && await on(121.5) === true, '121.5 is heard'); await r.wait(300);
  check(r.saw('WATCHED CHANNEL', n) && r.saw('EMERGENCY', n), 'and shown'); await r.shot('6-watch');
  sig(0); await r.wait(4000); check(await on(121.5) === true, 'it stays a while');
  n = r.shown.length; await r.wait(3000); check(r.saw('118.300', n), 'then back to the tower');
  sig(118.3, -80); await until(heard, 2500); await r.wait(300); const only = new Set();
  await until(async () => { only.add((await tuned()).toFixed(3)); return false; }, 3500);
  check(only.size === 1, 'nothing is cut out of a call: ' + [...only]); sig(0); await r.wait(1200);
  // the scan
  sig(121.9, -85); await r.key('*');
  check(await until(async () => await heard() && await on(121.9) === true, 4000), '* scans and stops on the ground'); await r.shot('7-scan');
  await r.wait(1000); check(await on(121.9) === true, 'and stays while it lasts');
  sig(118.3, -85); check(await until(async () => await heard() && await on(118.3) === true, 7000), 'then goes on, to the tower');
  sig(0); await r.wait(500); await r.key('EXIT'); check((await r.state()).includes('app AIRBAND'), 'EXIT ends the scan, not the app');
  // the UK list
  await did('EQ', 'COMMON US', 'the common list'); await did(['MENU', 'DOWN', 'DOWN', 'MENU'], 'UK', 'set to UK'); await did(['EXIT', 'UP'], ['COMMON UK', '135.480', 'SAFETYCOM'], 'SAFETYCOM');
  check(await on(135.475) === true, '   its carrier: ' + await tuned());
  await did(['MENU', 'UP', 'UP', 'UP', 'UP', 'UP'], 'SQUELCH', 'the setup, RENAME and ERASE not there'); check(!r.saw('ERASE', n), '   not for the common list');
  await r.key('EXIT');
} else {
  check(r.saw('SCAN') || r.saw('AAR 0'), 'it opens scanning'); await r.shot('1-scan');
  const f = 16021500 + (46 - 7) * 1500;
  sig(f / 1e5, -80); check(await until(async () => await heard() && await on(f / 1e5) === true, 15000), 'the scan stops on channel 046, ' + f / 1e5);
  await r.wait(500); check(r.saw('AAR 046') && r.saw('ROAD AND YARD'), 'and shows it'); await r.shot('2-heard');
  sig(0); await r.wait(4500); check(await on(f / 1e5) !== true, 'it goes on after the signal');
  await did(['0', '0', '7'], ['AAR 007', '160.215'], 'channel 007'); check(await on(160.215) === true, 'the chip is there'); check(!await heard(), 'quiet');
  await did('DOWN', ['AAR 006', '160.200', 'MOSTLY CANADA'], 'DOWN'); await did(['1', '0', '7'], ['AAR 107', '160.2225', 'BETWEEN CHANNELS'], 'channel 107'); await r.shot('3-splinter');
  await did(['1', '0', '0'], 'AAR 107', 'there is no 100');
  await did(['9', '7'], ['AAR 097', '161.565'], 'two digits and a wait', 1700);
  await r.cmd('key EQ 1800'); check(await until(heard, 2500), '= held is the monitor'); await r.wait(1500); check(!await heard(), 'and quiet when let go');
}
sig(0);
await r.key('EXIT'); await r.home(); await r.wait(400);
check((await r.state()).includes('freq 145.565'), 'after EXIT the side is as it was: ' + await r.state());
check(await on(145.565) === true, 'and so is the chip');
for (const x of ['43', '73', '13', '7E', '31', '42', '2A', '2B']) { const v = await r.reg(x); check(v === was[x], `REG_${x} as before (${v.toString(16)}, ${was[x].toString(16)})`); }
if (PART === 'airband') { n = r.shown.length; await r.key('LAMP'); await r.wait(500); check(r.saw('JA1', n) && r.saw('118.300', n), 'opened again: your airport'); }
r.end(); console.log(bad ? `${PART}: ${bad} failed` : `${PART}: all passed`); process.exit(bad ? 1 : 0);
