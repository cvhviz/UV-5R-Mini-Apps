// WX ALERT sent to the shelf as the website's installer does it (byte 32 = 1, lib/updater.js install), on the 1.25 image;
// after the restart: listed with id 1, opens from UTILITIES and from a key set to it, deleted, and sent again.
//   node <this folder>/tests/install_emu.mjs [--old DIR_OF_A_1.24_BUILD]   (from the Bandit tree, after make; WX_ALERT = this folder)
//   With --old: Bandit 1.24 refuses it as app 1.
import { spawn } from 'node:child_process';
import { createInterface } from 'node:readline';
const T = process.cwd();
const { LineLink } = await import(T + '/web/lib/remote.js');
const { radioInfo, askRadio, waitMenu, install } = await import(T + '/web/lib/updater.js');
const { forShelf, checkApp } = await import(T + '/web/lib/userapp.js');
const { readConf, readSection, readOptions, putSetting } = await import(T + '/web/lib/settings.js');
const { buildWxAlert, wxAlertCode } = await import(T + '/tests/userbuild.mjs');
const { PYTHON, ISA } = await import(T + '/tests/python.mjs');

let bad = 0;
const check = (ok, what) => { bad += !ok; console.log((ok ? 'ok    ' : 'FAIL  ') + what); return ok; };
const EXT = 'build/tmp/wx1_ext.bin';
class Emu extends LineLink {
  constructor(ext, more = []) {
    super();
    this.p = spawn(PYTHON, ['emu/boot_chain.py', '--isa', ISA, '--serve', '--calib', ...more, ...(ext ? ['--ext', ext] : [])], { stdio: ['pipe', 'pipe', 'inherit'] });
    createInterface({ input: this.p.stdout }).on('line', l => {
      if (/OUTSIDE/.test(l)) check(false, l);
      else if (l !== '.' && l[0] !== '#') this.gotText(l + '\n');
    });
  }
  async write(b) { const t = new TextDecoder().decode(b).replace(/\r\n/, '\n'); this.p.stdin.write(t + '\n\n' + (t.startsWith('!up state') ? 'KEY 5\n' + '\n'.repeat(30) : '')); }
  cmd(c) { return super.cmd(c, 300000); }
  async state() { return (await this.cmd('state'))[0]; }
  async up() { return Number(/up_ms (\d+)/.exec(await this.state())[1]); }
  async wait(ms) { const t = await this.up(); while (await this.up() - t < ms) for (let i = 0; i < 20; i++) await this.cmd('ping'); }
  async key(k, ms = 70) { await this.cmd(`key ${k} ${ms}`); await this.wait(ms + 150); }
  async home() { for (let i = 0; i < 6 && !(await this.state()).includes('screen MAIN'); i++) await this.key('EXIT'); }
  async rows() { const out = []; for (const s of (await readConf(this)).sections) out.push(...await readSection(this, s.id)); return out; }
  say(l) { this.p.stdin.write(l + '\n'); }
  end() { this.p.stdin.write('QUIT\n'); this.p.kill(); }
}
const send = async (r, have, mods, removes = []) => {
  await askRadio(r, false, mods.length + removes.length, 'TEST', []);
  check(await waitMenu(r) === 'go', 'MENU on the radio');
  const line = r.cmd.bind(r);
  r.cmd = async c => c === 'up done' ? [] : line(c);
  let why = '';
  try { await install(r, have, null, { system: false, mods, removes }); } catch (e) { why = e.message; }
  check(!why, 'the radio took it' + (why ? ': ' + why : ''));
  r.cmd = line;
  r.say('EXT ' + EXT);
  await r.cmd('ping');
  r.end();
  r = new Emu(EXT);
  return [r, await radioInfo(r)];
};
// the installer's way: the catalog's build, byte 32 set to 1
const asOne = (b, have) => {
  const m = forShelf(b.data, have, b.name, wxAlertCode());
  const d = m.data.slice(); d[32] = 1;
  return { ...checkApp(d, m.at, 1, m.room / 4096), ext: true, gone: m.gone };
};
const b = await buildWxAlert();
check(b.name === 'WX ALERT', 'the catalog build is named "WX ALERT": ' + b.name);
let r = new Emu();
let have = await radioInfo(r);
check(!have.mods.some(m => m.id === 1) && !have.ext.some(m => m.id === 1), 'Bandit 1.25 has no app numbered 1: ' + have.mods.map(m => m.id + ' ' + m.name).join(', '));
const m = asOne(b, have);
check(m.id === 1, 'sent with id 1');
[r, have] = await send(r, have, [m]);
const x = have.ext.find(e => e.name === 'WX ALERT');
check(x?.id === 1, 'after the restart it is on the shelf with id 1: ' + JSON.stringify(have.ext.map(e => [e.id, e.name])));
// UTILITIES lists it; MENU 4, then down to it
await r.key('MENU'); await r.key('4'); await r.wait(500);
const scr = (await r.cmd('screen')).join('\n');
check(/WX ALERT/.test(scr), 'UTILITIES lists it');
await r.home();
// a key set to it opens it
const row = (await r.rows()).find(y => y.name === 'LAMP PRESS'), o = await readOptions(r, row);
check(o.includes('WX ALERT'), 'BUTTON MAP offers it');
await putSetting(r, row.id, o.indexOf('WX ALERT'));
await r.key('LAMP'); await r.wait(2500);
const st = await r.state(), shown = (await r.cmd('screen')).join('\n');
check(st.includes('app WX_ALERT'), 'LAMP opens it: ' + st);
check(/WX1/.test(shown) && /\* BEST +MENU +ALERTS/.test(shown), 'its main screen drawn, on WX1 (no signal: the first of the seven):\n' + shown);
await r.home();
// deleted, as the page does, and sent again (the installer's case of a user who deleted it)
[r, have] = await send(r, have, [], have.ext.filter(e => e.name === 'WX ALERT'));
check(!have.ext.some(e => e.id === 1), 'deleted: no app numbered 1');
[r, have] = await send(r, have, [asOne(b, have)]);
check(have.ext.find(e => e.name === 'WX ALERT')?.id === 1, 'sent again: id 1');
r.end();
// Bandit 1.24 (--old DIR): WEATHER is its own app 1; the radio refuses another app 1 ("not for this system")
const OLD = process.argv.includes('--old') ? process.argv[process.argv.indexOf('--old') + 1] : null;
if (OLD) {
  r = new Emu(null, ['--dir', OLD]);
  have = await radioInfo(r);
  check(have.mods.some(m => m.id === 1 && m.name === 'WEATHER'), 'Bandit 1.24 has WEATHER as app 1');
  const { gone, ...m1 } = m;
  await askRadio(r, false, 1, 'TEST', []);
  check(await waitMenu(r) === 'go', 'MENU on the radio');
  const line = r.cmd.bind(r);
  r.cmd = async c => c === 'up done' ? [] : line(c);
  let why = '';
  try { await install(r, have, null, { system: false, mods: [m1] }); } catch (e) { why = e.message; }
  check(!!why, 'Bandit 1.24 refuses WX ALERT as app 1: ' + (why || 'taken'));
  r.cmd = line;
  r.end();
}
console.log(bad ? `${bad} FAILED` : 'all ok');
process.exit(bad ? 1 : 0);
