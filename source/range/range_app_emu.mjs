// RANGE in the built image in the emulator (emu/boot_chain.py --serve --calib), as text_emu.mjs does TEXT: what goes into
// the BK4819's modem FIFO ("#fsk" lines), packets heard ("FSK hex" into the modem), the app's own "#range" events, and the
// radio after EXIT. With --shots DIR it also saves the three screens as PNG (the emulator's --lcd, the LCD command).
// Run from the Open-UV5R-Mini-Bandit checkout, after make (build/fw) and with build/site:
//   node <this folder>/range_app_emu.mjs [--shots DIR [--picture FILE]]
import { spawn } from 'node:child_process';
import { createInterface } from 'node:readline';
import { mkdirSync, writeFileSync } from 'node:fs';
import { deflateSync } from 'node:zlib';
import { join } from 'node:path';
import { pathToFileURL } from 'node:url';
import { rangeApp } from './build_range.mjs';

const imp = p => import(pathToFileURL(join(process.cwd(), p)).href);
const { LineLink } = await imp('web/lib/remote.js');
const { extImage } = await imp('tests/userbuild.mjs');
const { readConf, readSection, readOptions, putSetting } = await imp('web/lib/settings.js');
const { PYTHON, ISA } = await imp('tests/python.mjs');

const SHOTS = process.argv.includes('--shots') ? process.argv[process.argv.indexOf('--shots') + 1] : null;
const PICTURE = process.argv.includes('--picture') ? process.argv[process.argv.indexOf('--picture') + 1] : null;   // with --shots: the LEAD at 4x
let bad = 0;
const check = (ok, what) => { bad += !ok; console.log((ok ? 'ok    ' : 'FAIL  ') + what); return ok; };

// ------------------------------------------------------------------ the packets, written here a second time (rangepkt.c)
const crc16 = b => { let c = 0xFFFF; for (const x of b) { c ^= x << 8; for (let i = 0; i < 8; i++) c = (c & 0x8000 ? c << 1 ^ 0x1021 : c << 1) & 0xFFFF; } return c; };
const whiten = p => { let l = 0x3C; return Buffer.from(p).map(b => { const v = b ^ l; l = (l << 1 ^ (l & 0x80 ? 0x1D : 0)) & 255; return v; }); };
const norm = s => s.toUpperCase().slice(0, 12).padEnd(12, ' ');
const tag = call => { let t = 0; for (const ch of norm(call)) { t ^= ch.charCodeAt(0); for (let k = 0; k < 8; k++) t = (t & 0x80 ? t << 1 ^ 7 : t << 1) & 255; } return t; };
function seal(type, seq, level, info, call) {
  const p = Buffer.alloc(16);
  p.set([0x52, 0x10 | type, seq, level, info]);
  let acc = 0n, bits = 0, at = 5;
  for (const ch of norm(call)) { acc = acc << 6n | BigInt(ch.charCodeAt(0) - 0x20); bits += 6; while (bits >= 8) { bits -= 8; p[at++] = Number(acc >> BigInt(bits) & 255n); } }
  const c = crc16(p.subarray(0, 14));
  p[14] = c >> 8; p[15] = c & 255;
  return whiten(p).toString('hex');
}
function open(hex) {
  const p = whiten(Buffer.from(hex, 'hex'));
  if (p.length !== 16 || p[0] !== 0x52 || p[1] >> 4 !== 1 || crc16(p.subarray(0, 14)) !== (p[14] << 8 | p[15])) return null;
  let acc = 0n, bits = 0, at = 5, call = '';
  while (call.length < 12) { if (bits < 6) { acc = acc << 8n | BigInt(p[at++]); bits += 8; } bits -= 6; call += String.fromCharCode(0x20 + Number(acc >> BigInt(bits) & 63n)); }
  return { type: p[1] & 15, seq: p[2], level: p[3], dbm: p[3] - 160, info: p[4], call: call.trimEnd() };
}

// RGB565 128x128 -> PNG, each pixel s x s
function png(hex, file, s = 3) {
  const px = Buffer.from(hex, 'hex'), W = 128 * s, raw = Buffer.alloc((W * 3 + 1) * W);
  for (let y = 0; y < W; y++)
    for (let x = 0; x < W; x++) {
      const v = px.readUInt16BE(((y / s | 0) * 128 + (x / s | 0)) * 2), o = y * (W * 3 + 1) + 1 + x * 3;
      raw[o] = (v >> 11 & 31) * 255 / 31; raw[o + 1] = (v >> 5 & 63) * 255 / 63; raw[o + 2] = (v & 31) * 255 / 31;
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
    this.air = []; this.ev = []; this.tx = []; this.order = []; this.lcd = null; this.bk = {};
    this.p = spawn(PYTHON, ['emu/boot_chain.py', '--isa', ISA, '--serve', '--calib', '--af', ...(SHOTS ? ['--lcd'] : []), '--ext', ext], { stdio: ['pipe', 'pipe', 'inherit'] });
    this.p.on('exit', c => { if (!this.ended) { console.log('FAIL  the emulator ended: ' + c); process.exit(2); } });
    createInterface({ input: this.p.stdout }).on('line', l => {
      if (l.startsWith('#fsk ')) { const [, f, pa, hex, r72] = l.split(' '); this.air.push({ f: +f, pa: +pa, hex, r72: +r72, pkt: open(hex), at: this.now }); this.order.push('F'); return; }
      if (l.startsWith('#range ')) { this.ev.push(l.slice(7)); return; }
      if (l.startsWith('#tx ')) { this.tx.push(+l.split(' ')[2]); this.order.push('T' + l.split(' ')[2]); return; }
      if (l.startsWith('#af ') || l.startsWith('#sig ')) return;
      if (l.startsWith('#bk ')) { const [, r, v] = l.split(' '); this.bk[r] = parseInt(v, 16); this.gotBk?.(); return; }
      if (l.startsWith('#lcd ')) { const w = l.split(' '); if (w[2] !== 'same') this.lcd = w[2]; this.gotLcd?.(); return; }
      if (l !== '.' && l[0] !== '#') this.gotText(l + '\n');
    });
  }
  async write(b) { this.p.stdin.write(new TextDecoder().decode(b).replace(/\r\n/, '\n') + '\n\n'); }
  cmd(c) { return super.cmd(c, 300000); }
  async state() { const s = (await this.cmd('state'))[0]; this.now = Number(/up_ms (\d+)/.exec(s)?.[1] || this.now); return s; }
  async up() { await this.state(); return this.now; }
  async wait(ms) { const t = await this.up(); while (await this.up() - t < ms) for (let i = 0; i < 10; i++) await this.cmd('ping'); }
  async until(f, ms, why) {
    const t = await this.up();
    for (let i = 1; !f(); i++) {
      await this.cmd('ping');
      if (i % 8 === 0 && await this.up() - t >= ms) break;
    }
    return check(!!f(), why);
  }
  async key(k, ms = 70) { await this.cmd(`key ${k} ${ms}`); await this.wait(200); }
  hear(hex) { this.p.stdin.write(`FSK ${hex}\n`); }
  raw(line) { this.p.stdin.write(line + '\n'); }
  async reg(r) { const got = new Promise(res => { this.gotBk = res; }); this.raw(`BK ${r}`); await this.cmd('ping'); await got; this.gotBk = null; return this.bk[r]; }
  async rows() { const out = []; for (const s of (await readConf(this)).sections) out.push(...await readSection(this, s.id)); return out; }
  async row(n) { return (await this.rows()).find(x => x.name === n); }
  async set(n, what) { const r = await this.row(n), o = await readOptions(this, r); await putSetting(this, r.id, o.indexOf(what)); }
  async home() { for (let i = 0; i < 5 && !(await this.state()).includes('screen MAIN'); i++) await this.key('EXIT'); }
  async shot(name) {
    if (!SHOTS) return;
    await this.wait(300);
    const got = new Promise(res => { this.gotLcd = res; });
    this.raw('LCD');
    await this.cmd('ping'); await got; this.gotLcd = null;
    png(this.lcd, join(SHOTS, name + '.png'));
    if (PICTURE && name === '1-lead') png(this.lcd, PICTURE, 4);
    console.log('shot  ' + name);
  }
  end() { this.ended = true; this.raw('QUIT'); this.p.kill(); }
}

if (SHOTS) mkdirSync(SHOTS, { recursive: true });
const app = await rangeApp();
check(app && app.name === 'RANGE', `RANGE builds: ${app.size} bytes, for interface ${Buffer.from(app.data).readUInt16LE(4)}.${Buffer.from(app.data).readUInt16LE(6)}`);
check(Buffer.from(app.data).readUInt16LE(6) <= 212, 'it needs no more than interface 1.212');
const FILE = 'build/tmp/range_ext.bin';
mkdirSync('build/tmp', { recursive: true });
extImage([app], FILE, null, true);

const r = new Emu(FILE);
await r.cmd('ping');
await r.cmd('events 1');
for (const x of await r.rows()) if (x.name === 'VIEW') await putSetting(r, x.id, 1); else if (x.name === 'DUAL WATCH') await putSetting(r, x.id, 0);
await r.home();
for (const c of '145520') await r.key(c);
await r.wait(1700);
await r.set('LAMP PRESS', 'RANGE');
// a receive tone on the side: RANGE replaces it while it is open (the speaker off for the packets) and puts it back
const toneRow = await r.row('RX TONE'), toneOpts = await readOptions(r, toneRow), tone = toneOpts.find(o => /100\.0/.test(o));
await putSetting(r, toneRow.id, toneOpts.indexOf(tone));
const tone0 = (await r.row('RX TONE')).value;
check(/100\.0/.test(tone0), 'the side has a receive tone: ' + tone0);
await r.wait(500);
const before = {};
for (const g of ['38', '39', '30', '51', '58', '59', '3F', '5A', '72']) before[g] = await r.reg(g);
const name0 = (await r.row('RADIO NAME')).value;
const power = (await r.row('TX POWER'))?.value;
check(/^[A-Z]{4} [A-Z]{4} [1-9]\d$/.test(name0), 'the radio has a made-up name: ' + name0);

// ------------------------------------------------------------------ a made-up name: the notice, nothing sent
r.raw('FLOOR 80');                        // what REG_67 reads with nothing there: -120 dBm (raw / 2 - 160)
await r.key('LAMP');
check((await r.state()).includes('app RANGE'), 'RANGE opens: ' + await r.state());
await r.until(() => r.ev.some(e => e.includes('NOTICE')), 2000, 'the notice: the name is no call sign (' + r.ev.join(' | ') + ')');
await r.shot('3-callsign-notice');
r.hear(seal(1, 3, 0, 5, 'K2LEAD'));
await r.until(() => r.ev.some(e => e.startsWith('HEARD 3')), 3000, 'a ping is still heard');
await r.wait(2500);
check(r.air.length === 0, 'and not answered, with no call sign: ' + r.air.length + ' sent');
await r.key('MENU');                       // takes the person to RADIO NAME
const inMenu = await r.state();
check(!inMenu.includes('app RANGE'), 'MENU on the notice leaves for the radio\'s menu: ' + inMenu);
check(r.air.length === 0, 'nothing was sent');
await r.home();
await putSetting(r, (await r.row('RADIO NAME')).id, 'W1TEST');
check((await r.row('RADIO NAME')).value === 'W1TEST', 'the name set to a call sign: W1TEST');

// ------------------------------------------------------------------ ECHO at the start: nothing sent by itself
r.ev = [];
await r.key('LAMP');
check((await r.state()).includes('app RANGE'), 'RANGE opens again');
await r.until(() => r.ev.includes('ROLE ECHO'), 2000, 'it starts as ECHO: ' + r.ev.join(' | '));
await r.wait(4000);
check(r.air.length === 0, 'ECHO sends nothing by itself in 4 s: ' + r.air.length);

// ECHO answers a ping it hears, with the level it heard it at
let t0 = await r.up();
r.hear(seal(1, 7, 0, 5, 'K2LEAD'));
await r.until(() => r.air.length > 0, 4000, 'ECHO answers a ping');
let a = r.air[0]?.pkt;
check(a && a.type === 2 && a.seq === 7, 'the answer is an echo of ping 7: ' + JSON.stringify(a));
check(a && a.call === 'W1TEST', 'with this radio\'s call sign: ' + a?.call);
check(a && a.dbm === -120, 'and the level it heard the ping at, -120 dBm: ' + a?.dbm);
check(a && a.info === tag('K2LEAD'), 'naming the LEAD it answers (its tag)');
check(r.air[0] && r.air[0].f === 14552000, 'on the side\'s own frequency (not the receiver\'s offset): ' + r.air[0]?.f);
check(r.air[0] && r.air[0].r72 === 4646, '450 baud (REG_72 4646), as TEXT\'s 5RM packets: ' + r.air[0]?.r72);
check(r.air[0] && Buffer.from(r.air[0].hex, 'hex').length === 16, '16 bytes in the FIFO');
check(r.air[0] && r.air[0].pa >> 8 === (/HIGH/.test(power) ? 100 : 40), `at the side's own power (TX POWER ${power}): ${r.air[0]?.pa >> 8}`);
check(r.air[0] && r.air[0].at - t0 < 2500, `answered ${r.air[0]?.at - t0} ms (the app's clock) after the ping was put in`);
await r.until(() => r.ev.includes('ANSWER 7'), 2000, 'the answer sent');
check(r.ev.some(e => e === 'HEARD 7 -120 K2LEAD') && r.ev.includes('ANSWER 7'), 'heard and answered: ' + r.ev.slice(-3).join(' | '));
check(!(await r.state()).includes(' TX '), 'receiving again after the answer');

// what is not a ping is not answered
let n = r.air.length;
const broken = Buffer.from(seal(1, 8, 0, 5, 'K2LEAD'), 'hex'); broken[6] ^= 4;
r.hear(broken.toString('hex'));
await r.wait(2500);
check(r.air.length === n, 'a damaged ping: no answer');
r.hear(seal(2, 8, 100, tag('W1TEST'), 'K2ECHO'));
await r.wait(2500);
check(r.air.length === n, 'an echo heard as ECHO: no answer');
r.hear('b5' + '00'.repeat(31));
await r.wait(2500);
check(r.air.length === n, 'one of TEXT\'s packets: no answer');
// two more pings, weaker and stronger: each answered with its own level
for (const [seq, floor] of [[8, 70], [9, 96]]) {
  r.raw('FLOOR ' + floor);
  await r.wait(300);
  n = r.air.length;
  r.hear(seal(1, seq, 0, 5, 'K2LEAD'));
  await r.until(() => r.air.length > n, 4000, 'ping ' + seq + ' answered');
  check(r.air[n]?.pkt?.seq === seq && r.air[n]?.pkt?.dbm === floor / 2 - 160, `with ${floor / 2 - 160} dBm: ${r.air[n]?.pkt?.dbm}`);
}
r.raw('FLOOR 80');
await r.until(() => r.ev.includes('ANSWER 9'), 2000, 'answered 9');
await r.shot('2-echo');
n = r.air.length;

// ------------------------------------------------------------------ LEAD: a ping every 5 s, echoes counted
r.ev = [];
await r.key('MENU');
await r.until(() => r.air.length > n, 3000, 'MENU: LEAD, and a ping goes out');
let p = r.air[n]?.pkt;
check(r.ev.includes('ROLE LEAD'), 'the role is LEAD');
check(p && p.type === 1 && p.seq === 1 && p.info === 5 && p.call === 'W1TEST' && p.level === 0, 'ping 1, every 5 s, from W1TEST: ' + JSON.stringify(p));
check(r.air[n] && r.air[n].f === 14552000, 'on 145.520: ' + r.air[n]?.f);
const ping1 = r.air[n]?.at;
r.hear(seal(2, 1, 160 - 101, tag('W1TEST'), 'K2ECHO'));  // heard there at -101 dBm
await r.until(() => r.ev.some(e => e.startsWith('OK 1')), 3000, 'the echo is counted: ' + r.ev.join(' | '));
check(r.ev.includes('OK 1 -120 -101 K2ECHO'), 'here -120 dBm, there -101 dBm, from K2ECHO');
n = r.air.length;
await r.until(() => r.air.length > n, 8000, 'the next ping');
const ping2 = r.air[n]?.at;
check(r.air[n]?.pkt?.seq === 2, 'ping 2');
check(ping2 - ping1 > 4500 && ping2 - ping1 < 6200, `${ping2 - ping1} ms after the first (5 s)`);
await r.until(() => r.ev.includes('MISS 2'), 4000, 'not answered: missed');
// an echo for another LEAD, or for an old ping, does not count
n = r.air.length;
await r.until(() => r.air.length > n, 8000, 'ping 3');
await r.key('DOWN');                       // 5 -> 2 s, from the next ping on
r.hear(seal(2, 3, 120, tag('K9OTHER'), 'K2ECHO'));
await r.wait(1200);
r.hear(seal(2, 2, 120, tag('W1TEST'), 'K2ECHO'));
await r.until(() => r.ev.includes('MISS 3'), 4000, 'echoes for another LEAD or another ping: ping 3 missed');
// more results for the picture, every 2 s now
await r.until(() => r.air.some(x => x.pkt?.seq === 4), 4000, 'ping 4');
check(r.air.find(x => x.pkt?.seq === 4)?.pkt.info === 2, 'every 2 s now: ' + r.air.find(x => x.pkt?.seq === 4)?.pkt.info);
check(r.air.find(x => x.pkt?.seq === 4)?.at - r.air.find(x => x.pkt?.seq === 3)?.at < 3200, 'ping 4 within about 2.5 s of ping 3');
for (let s = 4; s <= 9; s++) {
  await r.until(() => r.air.some(x => x.pkt?.seq === s && x.pkt.type === 1), 5000, 'ping ' + s);
  if (s !== 6) r.hear(seal(2, s, 160 - 100 - s, tag('W1TEST'), 'K2ECHO'));
  await r.until(() => r.ev.some(e => e.startsWith('OK ' + s + ' ') || e === 'MISS ' + s), 4000, 'ping ' + s + ': ' + (s === 6 ? 'not answered' : 'answered'));
}
const gaps = r.air.slice(-5).map((x, i, all) => i ? x.at - all[i - 1].at : 0).slice(1);
check(gaps.every(g => g >= 1500 && g < 3200), 'pings about 2 s apart (the app\'s clock, which does not count all of each transmission): ' + gaps.join(' '));
if (process.env.RANGE_EVENTS) console.log('      events: ' + r.ev.join(' | '));
await r.shot('1-lead');
check(r.ev.filter(e => e.startsWith('OK')).length === 6 && r.ev.filter(e => e.startsWith('MISS')).length === 3, '6 heard of 9 (1, 4, 5, 7, 8, 9): ' + r.ev.filter(e => /^(OK|MISS)/.test(e)).join(' | '));

// PTT while LEAD: no ping over it
n = r.air.length;
await r.until(() => r.air.length > n, 4000, 'a ping, then PTT held for 3 s over the time of the next');
const at0 = r.order.length;
r.raw('PTT a 3000');                       // read once the ping's transmission is over
await r.wait(3500);
const o = r.order.slice(at0), on = o.indexOf('T1'), off = o.indexOf('T0', on + 1);
check(on >= 0, 'PTT in the app transmits, as on the main screen (#tx 1): ' + o.join(' '));
check(on >= 0 && !o.slice(0, off < 0 ? o.length : off).includes('F'), 'no ping while PTT is held: ' + o.join(' '));
await r.wait(3000);
check(!(await r.state()).includes(' TX '), 'PTT let go: receiving');
check(r.air.filter(x => x.pkt).every(x => x.pa === r.air[0].pa), 'every packet at that power');
await r.until(() => r.air.length > n && r.air.at(-1).pkt, 5000, 'pings again after PTT');

// somebody on the channel: no ping over them
r.raw('RX 1');
await r.wait(1500);
n = r.air.length;
await r.wait(4000);
check(r.air.length === n, 'a carrier on the channel: no ping for 4 s');
r.raw('RX 0');
await r.until(() => r.air.length > n, 6000, 'the channel clear: pings again');

// back to ECHO: no more pings
await r.key('MENU');
await r.until(() => r.ev.includes('ROLE ECHO'), 2000, 'MENU: ECHO again');
await r.wait(1500);
n = r.air.length;
await r.wait(5000);
check(r.air.length === n, 'ECHO: no pings');

// ------------------------------------------------------------------ EXIT: the receiver as it was
await r.key('EXIT');
let s = await r.state();
check(s.includes('screen MAIN'), 'EXIT: the main screen: ' + s);
check(s.includes('freq 145.520') && s.includes(' RX '), 'on 145.520, receiving');
const after = {};
for (const g of Object.keys(before)) after[g] = await r.reg(g);
check(after['38'] === before['38'] && after['39'] === before['39'], `the chip on the side's frequency again (REG_38/39 ${after['38'].toString(16)} ${after['39'].toString(16)})`);
check(after['30'] === before['30'], 'the receiver on as before (REG_30 ' + after['30'].toString(16) + ')');
check(!(after['59'] & 0x1800) && after['58'] === before['58'], 'the modem off (REG_58 ' + after['58'].toString(16) + ', REG_59 ' + after['59'].toString(16) + ')');
check(after['51'] === before['51'], 'the receive tone\'s register as before (REG_51 ' + after['51'].toString(16) + ')');
check((await r.row('RX TONE')).value === tone0, 'the RX TONE setting is the side\'s own again: ' + (await r.row('RX TONE')).value);
check(r.ev.includes('LEFT'), 'leave() ran');

// ------------------------------------------------------------------ a frequency the radio may not send on: LEAD stops
for (const c of '150000') await r.key(c);
await r.wait(1700);
check((await r.state()).includes('freq 150.000'), 'tuned to 150.000');
r.ev = [];
n = r.air.length;
await r.key('LAMP');
await r.key('MENU');
await r.until(() => r.ev.some(e => e.startsWith('STOP')), 3000, 'LEAD on 150.000: refused, stopped');
check(r.ev.includes('STOP NO TX: NOT HAM BAND'), 'with the radio\'s own reason: ' + r.ev.join(' | '));
await r.wait(6000);
check(r.air.length === n, 'nothing sent on 150.000');
check(!r.ev.some(e => e.startsWith('PING')), 'no ping counted');
await r.shot('4-refused');
await r.key('EXIT');
s = await r.state();
check(s.includes('screen MAIN') && s.includes('freq 150.000'), 'EXIT: main screen on 150.000: ' + s);

// ------------------------------------------------------------------ a duplex side (an offset): not answered, LEAD refused
for (const c of '145520') await r.key(c);
await r.wait(1700);
const shift = await r.row('SHIFT'), shiftOpts = await readOptions(r, shift);
await putSetting(r, shift.id, shiftOpts.findIndex(o => o.includes('+')));
check((await r.row('SHIFT')).value.includes('+'), 'the side has a + shift: ' + (await r.row('SHIFT')).value);
r.ev = [];
n = r.air.length;
await r.key('LAMP');
r.hear(seal(1, 20, 0, 5, 'K2LEAD'));
await r.until(() => r.ev.some(e => e.startsWith('HEARD 20')), 3000, 'duplex: a ping is heard');
await r.wait(2000);
check(r.air.length === n, 'duplex: not answered');
await r.key('MENU');
await r.until(() => r.ev.includes('STOP SIMPLEX ONLY'), 3000, 'duplex: the LEAD stops, SIMPLEX ONLY');
check(r.air.length === n, 'duplex: nothing sent');
await r.key('EXIT');
await putSetting(r, shift.id, shiftOpts.indexOf(shift.value));
check((await r.row('SHIFT')).value === shift.value, 'the shift as it was: ' + shift.value);
r.end();
console.log(bad ? bad + ' FAILED' : 'range_app_emu: all passed');
process.exit(bad ? 1 : 0);
