// Writes Source/Presets.h's table from the site's public/dsp/mince-presets.js: node Tests/tools/presets.mjs <site public dir>
import { pathToFileURL } from 'node:url';
import path from 'node:path';
const load = (f) => import(pathToFileURL(path.join(path.resolve(process.argv[2]), 'dsp', f)).href);
const { presets } = await load('mince-presets.js'), { starts } = await load('mince-core.js');
const names = ['Repeat', 'Reverse', 'Stop', 'Half', 'Gate', 'Duck', 'Filter', 'Crush', 'Ring', 'Phaser', 'Mod', 'Echo', 'Verb'];
let out = '', group = '';
for (const p of presets) {
  if (p.group !== group && group) out += '\n';
  group = p.group;
  out += `        { "${p.name}", "${p.group}", ${p.rate}, ${p.swing}, ${p.mix}, {\n`;
  for (const list of p.patterns) {
    let line = '            {';
    for (const b of list) {
      const v = b.v.slice(); while (v.length && v[v.length - 1] === starts[b.l][v.length - 1]) v.pop(); // the rest are the lane's own
      const item = ` block(${[names[b.l], b.at, b.len, ...v].join(', ')}),`;
      if (line.length + item.length > 170) { out += line + '\n'; line = '             '; }
      line += item;
    }
    out += line.replace(/,$/, '') + ' },\n';
  }
  out += '        } },\n';
}
process.stdout.write(out);
