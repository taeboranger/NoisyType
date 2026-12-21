import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { readFileSync, existsSync } from 'node:fs';
const read = file => readFileSync(file, 'utf8');
const html = read('web/public/index.html');
const readme = read('README.md');
const ids = [...html.matchAll(/\bid="([^"]+)"/g)].map(m=>m[1]);
assert.equal(ids.length, new Set(ids).size, 'Duplicate id');
for (const [,link] of html.matchAll(/(?:src|href)="([^"]+)"/g)) {
  if (link.startsWith('#')) assert(ids.includes(link.slice(1)), link);
  if (link.startsWith('/')) {
    const path=link.split('?')[0];
    assert(existsSync((/^\/(images|audio)\//.test(path)?'docs':'web/public')+path),link);
  }
}
for (const file of ['app.js','style.css']) {
  const hash=createHash('sha256').update(read('web/public/'+file).replace(/\r\n/g,'\n')).digest('hex').slice(0,10);
  assert(html.includes('/'+file+'?v='+hash), 'Update cached asset URL to /'+file+'?v='+hash);
}
const zips = [...readme.matchAll(/https:\/\/github\.com\/taeboranger\/NoisyType\/releases\/download\/[^)]+\.zip/g)].map(m=>m[0]);
assert.equal(new Set(zips).size,2);
const downloads = [...html.matchAll(/href="(https:\/\/github\.com\/[^"]+)"/g)].map(m=>m[1]);
assert.deepEqual(new Set(downloads), new Set(zips), 'Only the two README downloads should link to GitHub');
for (const host of ['obs','fs']) {
  const url=zips.find(url=>url.includes('FreecShotPlus')===(host==='fs'));
  assert(html.includes('data-download="'+host+'" href="'+url+'"'));
  assert(html.includes('data-host="'+host+'"'));
  assert(html.split('data-for="'+host+'"')[1].split('</div>')[0].includes(url));
  assert(read('build.ps1').includes(url.split('/').pop()));
}
for (const image of ['obs-filter.svg','freecshot-filter.svg']) {
  assert(html.includes('/images/'+image) && readme.includes('docs/images/'+image));
}
for(const text of [html, readme]) {
  assert(text.includes('44.1 kHz') && text.includes('자동으로 인식'), 'Explain automatic sample rates');
  assert(!/48 kHz(?:<\/strong>|\*\*)?로 맞추/.test(text), 'Remove mandatory 48 kHz step');
}
const peaks=JSON.parse(read('web/public/peaks.json'));
for (const [,name] of html.matchAll(/data-track="(\w+)"/g)) {
  assert(existsSync('docs/audio/v6-'+name+'.mp3'),name);
  assert(peaks[name]?.length && peaks[name].every(x=>x>=0 && x<=100), name);
}
for (const [metric] of readme.matchAll(/\d+\.\d+%/g)) assert(html.includes(metric),metric);
console.log('Checked files, section links, download, audio and reported metrics.');
