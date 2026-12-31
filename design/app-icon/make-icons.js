// Draws the BurrTools icon and writes every file a system or site wants.
//   node make-icons.js            (needs playwright-core and Google Chrome)
// The drawing is the six-piece burr of burr.js, seen along its diagonal; change
// colours, line widths or plates here and run it again.
const fs = require('fs'), path = require('path'), zlib = require('zlib');
const { chromium } = require('playwright-core');
const B = require('./burr');
const OUT = __dirname, ROOT = path.join(__dirname, '../..');   // the drawings; the program's files, where it uses them

const EDGE = '#1b140a';
// [top, left, right side]; X, Y and Z are the directions of the three pairs
const COLOURS = {
  X: ['#ffc24d', '#f0a832', '#c47d14'],
  Y: ['#ff6fb0', '#e8388a', '#a81f62'],
  Z: ['#4fdcae', '#1fb488', '#0f7a5e'],
};
const FACE = { z: 0, y: 1, x: 2 };

// The burr's paths, centred on (cx, cy) and size high. seam: line width in cubes
function mark(boxes, seam, cx, cy, size) {
  const f = B.faces(boxes), ys = f.outline.flat().map(p => B.xy(p)[1]), xs = f.outline.flat().map(p => B.xy(p)[0]);
  const top = Math.min(...ys), left = Math.min(...xs), h = Math.max(...ys) - top, w = Math.max(...xs) - left;
  const s = size / (Math.max(h, w) + 2 * seam), n = v => +v.toFixed(1);
  const d = loops => loops.map(l => 'M' + l.map(q => { const [x, y] = B.xy(q); return n(cx + (x - left - w / 2) * s) + ' ' + n(cy + (y - top - h / 2) * s); }).join('L') + 'Z').join('');
  const line = n(seam * s);
  return `  <path fill="${EDGE}" stroke="${EDGE}" stroke-width="${2 * line}" stroke-linejoin="round" d="${d(f.outline)}"/>\n` +
    `  <g stroke="${EDGE}" stroke-width="${line}" stroke-linejoin="round">\n` +
    f.faces.map(q => `    <path fill="${COLOURS[q.id[0]][FACE[q.dir]]}" d="${d(q.loops)}"/>\n`).join('') + '  </g>\n';
}
const six = (cx, cy, size) => mark(B.burr(6), 0.13, cx, cy, size);         // six pieces, from 48 px
const three = (cx, cy, size) => mark(B.burr(6, false), 0.05, cx, cy, size); // three pairs, up to 32 px
const svg = (size, body) => `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${size} ${size}">\n  <title>BurrTools</title>\n${body}</svg>\n`;
const shade = (a, b) => `  <defs><linearGradient id="p" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="${a}"/><stop offset="1" stop-color="${b}"/></linearGradient></defs>\n`;

const tile = m => svg(1024, shade('#3a3020', '#16130f') +
  '  <rect x="100" y="100" width="824" height="824" rx="186" fill="url(#p)"/>\n' +
  '  <rect x="103" y="103" width="818" height="818" rx="183" fill="none" stroke="#fff" stroke-opacity=".1" stroke-width="6"/>\n' + m);
const sheet = m => svg(1024, shade('#ffffff', '#efe8da') +
  '  <path d="M232 60H640L840 260V924a40 40 0 0 1-40 40H232a40 40 0 0 1-40-40V100a40 40 0 0 1 40-40Z" fill="url(#p)" stroke="#8d8471" stroke-width="10" stroke-linejoin="round"/>\n' +
  '  <path d="M640 60V220a40 40 0 0 0 40 40H840Z" fill="#d6cbb4" stroke="#8d8471" stroke-width="10" stroke-linejoin="round"/>\n' + m);

// The sheet up to 32 px, drawn for its size: edges on whole pixels, one pixel
// wide, as high as the icon, and the burr as wide as the sheet lets it be.
const smallSheet = px => {
  const w = Math.round(px * 0.8 / 2) * 2, x = (px - w) / 2, c = Math.round(px * 0.28), r = x + w - 0.5, b = px - 0.5, l = x + 0.5;
  const size = w - 2, at = v => +(v * 64).toFixed(1);
  return svg(px * 64, shade('#ffffff', '#efe8da') +
    `  <path d="M${at(l)} 32H${at(r - c)}L${at(r)} ${at(c + 0.5)}V${at(b)}H${at(l)}Z" fill="url(#p)" stroke="#8d8471" stroke-width="64" stroke-linejoin="round"/>\n` +
    `  <path d="M${at(r - c)} 32V${at(c + 0.5)}H${at(r)}Z" fill="#d6cbb4" stroke="#8d8471" stroke-width="64" stroke-linejoin="round"/>\n` +
    three(at(px / 2), at(px - 1.5 - size / 2), at(size)));
};

const SVG = {
  'burrtools.svg': svg(512, six(256, 256, 492)),
  'burrtools-small.svg': svg(512, three(256, 256, 508)),
  'burrtools-macos.svg': tile(six(512, 512, 640)),
  'burrtools-macos-small.svg': tile(three(512, 512, 700)),
  'burrtools-avatar.svg': svg(1024, shade('#3a3020', '#16130f') + '  <rect width="1024" height="1024" fill="url(#p)"/>\n' + six(512, 512, 760)),
  'burrtools-document.svg': sheet(six(516, 590, 500)),
  ...Object.fromEntries([16, 20, 22, 24, 32].map(px => [`burrtools-document-${px}.svg`, smallSheet(px)])),
};

// ---------- file formats ----------

function rgba(png) {                       // 8-bit RGB or RGBA, as Chrome writes them
  let p = 8, w, h, bpp; const parts = [];
  while (p < png.length) {
    const n = png.readUInt32BE(p), type = png.toString('latin1', p + 4, p + 8), d = png.subarray(p + 8, p + 8 + n); p += n + 12;
    if (type === 'IHDR') { w = d.readUInt32BE(0); h = d.readUInt32BE(4); bpp = { 2: 3, 6: 4 }[d[9]]; if (d[8] !== 8 || !bpp || d[12]) throw Error('unexpected PNG'); }
    if (type === 'IDAT') parts.push(d);
  }
  const raw = zlib.inflateSync(Buffer.concat(parts)), row = w * bpp, px = Buffer.alloc(h * row), out = Buffer.alloc(w * h * 4, 255);
  for (let y = 0; y < h; y++) for (let i = 0; i < row; i++) {
    const f = raw[y * (row + 1)], v = raw[y * (row + 1) + 1 + i];
    const a = i >= bpp ? px[y * row + i - bpp] : 0, b = y ? px[(y - 1) * row + i] : 0, c = y && i >= bpp ? px[(y - 1) * row + i - bpp] : 0;
    const q = a + b - c, pa = Math.abs(q - a), pb = Math.abs(q - b), pc = Math.abs(q - c);
    px[y * row + i] = v + [0, a, b, (a + b) >> 1, pa <= pb && pa <= pc ? a : pb <= pc ? b : c][f];
  }
  for (let i = 0; i < w * h; i++) px.copy(out, i * 4, i * bpp, i * bpp + bpp);
  return { w, h, px: out };
}

function ico(pngs) {                       // bitmaps, and PNG for 256: what every Windows reads
  const images = pngs.map(png => {
    const { w, h, px } = rgba(png);
    if (w >= 256) return { w, data: png };
    const head = Buffer.alloc(40), mask = Math.ceil(w / 32) * 4, body = Buffer.alloc(w * h * 4), and = Buffer.alloc(mask * h);
    head.writeUInt32LE(40, 0); head.writeInt32LE(w, 4); head.writeInt32LE(2 * h, 8); head.writeUInt16LE(1, 12); head.writeUInt16LE(32, 14); head.writeUInt32LE(body.length + and.length, 20);
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
      const s = ((h - 1 - y) * w + x) * 4, t = (y * w + x) * 4;
      body[t] = px[s + 2]; body[t + 1] = px[s + 1]; body[t + 2] = px[s]; body[t + 3] = px[s + 3];
      if (px[s + 3] < 128) and[y * mask + (x >> 3)] |= 128 >> (x & 7);
    }
    return { w, data: Buffer.concat([head, body, and]) };
  });
  const dir = Buffer.alloc(6 + 16 * images.length); dir.writeUInt16LE(1, 2); dir.writeUInt16LE(images.length, 4);
  let at = dir.length;
  images.forEach(({ w, data }, i) => { const o = 6 + 16 * i; dir[o] = dir[o + 1] = w & 255; dir.writeUInt16LE(1, o + 4); dir.writeUInt16LE(32, o + 6); dir.writeUInt32LE(data.length, o + 8); dir.writeUInt32LE(at, o + 12); at += data.length; });
  return Buffer.concat([dir, ...images.map(i => i.data)]);
}

function argb(png) {                       // icns 16 and 32 px: 'ARGB', each channel run-length coded
  const { w, h, px } = rgba(png), out = [Buffer.from('ARGB')];
  for (const c of [3, 0, 1, 2]) {
    const v = Array.from({ length: w * h }, (_, i) => px[i * 4 + c]); let i = 0, lit = [];
    const flush = () => { while (lit.length) { const l = lit.splice(0, 128); out.push(Buffer.from([l.length - 1, ...l])); } };
    while (i < v.length) { let n = 1; while (n < 130 && v[i + n] === v[i]) n++; if (n >= 3) { flush(); out.push(Buffer.from([n + 125, v[i]])); i += n; } else lit.push(v[i++]); }
    flush();
  }
  return Buffer.concat(out);
}
function icns(at) {                        // at(px): the PNG of that size; types as iconutil writes them
  const parts = [['ic12', at(64)], ['ic07', at(128)], ['ic13', at(256)], ['ic08', at(256)], ['ic04', argb(at(16))], ['ic14', at(512)], ['ic09', at(512)], ['ic05', argb(at(32))], ['ic11', at(32)], ['ic10', at(1024)]]
    .map(([t, d]) => { const h = Buffer.alloc(8); h.write(t, 'latin1'); h.writeUInt32BE(d.length + 8, 4); return Buffer.concat([h, d]); });
  const body = Buffer.concat(parts), h = Buffer.alloc(8); h.write('icns', 'latin1'); h.writeUInt32BE(body.length + 8, 4);
  return Buffer.concat([h, body]);
}

(async () => {
  const browser = await chromium.launch({ channel: 'chrome' }), page = await browser.newPage(), made = {};
  const write = (f, d) => { const to = path.resolve(OUT, f); fs.mkdirSync(path.dirname(to), { recursive: true }); fs.writeFileSync(to, d); };
  const draw = async (name, px) => {
    if (made[name + px]) return made[name + px];
    await page.setViewportSize({ width: px, height: px });
    await page.setContent(`<style>*{margin:0}svg{display:block;width:${px}px;height:${px}px}</style>${SVG[name]}`);
    return made[name + px] = await page.screenshot({ omitBackground: true });
  };
  const pick = (big, px) => draw(px > 32 ? big : big.replace('.svg', /document/.test(big) ? `-${px}.svg` : '-small.svg'), px);
  const set = async (big, sizes) => { const m = new Map(); for (const s of sizes) m.set(s, await pick(big, s)); return m; };

  for (const [f, s] of Object.entries(SVG)) write('svg/' + f, s);

  const free = await set('burrtools.svg', [16, 20, 22, 24, 32, 40, 48, 64, 96, 128, 192, 256, 512, 1024]);
  write(ROOT + '/src/qtgui/burrtools.ico', ico([16, 20, 24, 32, 40, 48, 64, 96, 128, 256].map(s => free.get(s))));
  for (const s of [16, 22, 24, 32, 48, 64, 128, 256, 512]) write(`${ROOT}/linux/icons/hicolor/${s}x${s}/apps/burrtools.png`, free.get(s));
  write(ROOT + '/linux/icons/hicolor/scalable/apps/burrtools.svg', SVG['burrtools.svg']);

  const sheets = await set('burrtools-document.svg', [16, 20, 22, 24, 32, 40, 48, 64, 96, 128, 256, 512]);
  write(ROOT + '/src/qtgui/burrtools-document.ico', ico([16, 20, 24, 32, 40, 48, 64, 96, 128, 256].map(s => sheets.get(s))));
  for (const s of [16, 22, 24, 32, 48, 64, 128, 256, 512]) write(`${ROOT}/linux/icons/hicolor/${s}x${s}/mimetypes/application-x-burrtools-puzzle.png`, sheets.get(s));
  write(ROOT + '/linux/icons/hicolor/scalable/mimetypes/application-x-burrtools-puzzle.svg', SVG['burrtools-document.svg']);

  const mac = [16, 32, 64, 128, 256, 512, 1024];
  const app = await set('burrtools-macos.svg', mac), doc = await set('burrtools-document.svg', mac);
  write(ROOT + '/mac/BurrTools.icns', icns(s => app.get(s)));
  write(ROOT + '/mac/BurrToolsDoc.icns', icns(s => doc.get(s)));

  write('web/favicon.ico', ico([16, 32, 48].map(s => free.get(s))));
  write('web/favicon.svg', SVG['burrtools-small.svg']);
  write('web/icon-192.png', free.get(192)); write('web/icon-512.png', free.get(512));
  write('web/apple-touch-icon.png', await draw('burrtools-avatar.svg', 180));
  write('github/avatar.png', await draw('burrtools-avatar.svg', 1024));
  await browser.close();
})();
