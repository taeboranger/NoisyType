import assert from 'node:assert/strict';
import { readFileSync, existsSync } from 'node:fs';
const read = file => readFileSync(file, 'utf8');
const html = read('web/public/index.html');
const readme = read('README.md');
const ids = [...html.matchAll(/\bid="([^"]+)"/g)].map(m=>m[1]);
assert.equal(ids.length, new Set(ids).size, 'Duplicate id');
for (const [,link] of html.matchAll(/(?:src|href)="([^"]+)"/g)) {
  if (link.startsWith('#')) assert(ids.includes(link.slice(1)), link);
  if (link.startsWith('/')) assert(existsSync((/^\/(images|audio)\//.test(link)?'docs':'web/public')+link),link);
}
const zip = readme.match(/https:\/\/github\.com\/taeboranger\/NoisyType\/releases\/download\/[^)]+\.zip/)[0];
assert(html.includes('href="'+zip+'"'), 'Update website download to match README');
const peaks=JSON.parse(read('web/public/peaks.json'));
for (const [,name] of html.matchAll(/data-track="(\w+)"/g)) {
  assert(existsSync('docs/audio/v6-'+name+'.mp3'),name);
  assert(peaks[name]?.length && peaks[name].every(x=>x>=0 && x<=100), name);
}
for (const [metric] of readme.matchAll(/\d+\.\d+%/g)) assert(html.includes(metric),metric);
console.log('Checked files, section links, download, audio and reported metrics.');
