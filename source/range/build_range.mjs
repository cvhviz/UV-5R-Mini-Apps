// Builds RANGE as the Apps page does (the site's WebAssembly toolchain in build/site and this checkout's sources), from the
// folder this file is in. Run from the Open-UV5R-Mini-Bandit checkout:
//   node <this folder>/build_range.mjs
// Exports rangeApp() for the emulator test and the previews.
import { readFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

export const HERE = dirname(fileURLToPath(import.meta.url));
const imp = p => import(pathToFileURL(join(process.cwd(), p)).href);

export async function rangeApp() {
  const { codeOf } = await imp('web/lib/ours.js');
  const { buildCode } = await imp('tests/userbuild.mjs');
  const manifest = JSON.parse(readFileSync(join(HERE, 'manifest.json'), 'utf8'));
  const files = manifest.sources.map(n => ({ name: n, text: readFileSync(join(HERE, n), 'utf8').replace(/\r/g, '') }));
  return buildCode(codeOf({ manifest, files }));
}

if (process.argv[1] && fileURLToPath(import.meta.url) === process.argv[1]) {
  const m = await rangeApp();
  const d = Buffer.from(m.data);
  console.log(`${m.name}: ${m.size} bytes, version ${m.ver >> 8}.${m.ver & 255}, needs interface ${d.readUInt16LE(4)}.${d.readUInt16LE(6)}, ` +
    `RAM ${d.readUInt32LE(28) - d.readUInt32LE(20)} bytes`);
}
