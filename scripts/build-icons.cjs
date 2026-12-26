// Only needed when the vector artwork changes. From the repository root run
// npm install --prefix build/icons --ignore-scripts @resvg/resvg-js@2.6.2
// node scripts/build-icons.cjs
const fs = require('node:fs');
const path = require('node:path');
const { Resvg } = require('../build/icons/node_modules/@resvg/resvg-js');
const file = name => path.join(__dirname, '..', 'resources', name);
const source = fs.readFileSync(file('app-mark.svg'), 'utf8');
const render = (svg, size) =>
  new Resvg(svg, { fitTo: { mode: 'width', value: size } }).render().asPng();

fs.writeFileSync(file('app-mark.png'), render(source, 256));
// The macOS status bar uses a monochrome template that adapts to its background.
const glyph = source.replace(/<rect[^>]+\/>/, '').replace('0 0 96 96', '9 9 78 78');
fs.writeFileSync(file('tray-template.png'), render(glyph, 64));

// PNG-backed ICO entries allow Windows to choose the exact size at common DPIs.
const sizes = [16, 20, 24, 28, 32, 40, 48, 64, 96, 128, 256];
const directory = Buffer.alloc(6 + 16 * sizes.length);
directory.writeUInt16LE(1, 2);
directory.writeUInt16LE(sizes.length, 4);
let offset = directory.length;
const entries = sizes.map((size, index) => {
  const png = render(source, size);
  const start = 6 + 16 * index;
  directory[start] = directory[start + 1] = size === 256 ? 0 : size;
  directory.writeUInt16LE(1, start + 4);
  directory.writeUInt16LE(32, start + 6);
  directory.writeUInt32LE(png.length, start + 8);
  directory.writeUInt32LE(offset, start + 12);
  offset += png.length;
  return png;
});
fs.writeFileSync(file('AsterViewX.ico'), Buffer.concat([directory, ...entries]));

// Center the tile inside the macOS icon grid, preserving transparent margins.
const mac = source.replace('0 0 96 96', '-11.65 -11.65 119.3 119.3');
function chunk(type, data) {
  const header = Buffer.alloc(8);
  header.write(type, 'ascii');
  header.writeUInt32BE(data.length + 8, 4);
  return Buffer.concat([header, data]);
}
const pixels = { icp4: 16, icp5: 32, ic07: 128, ic08: 256, ic09: 512,
                 ic10: 1024, ic11: 32, ic12: 64, ic13: 256, ic14: 512 };
const icons = Object.entries(pixels).map(([type, size]) => chunk(type, render(mac, size)));
fs.writeFileSync(file('AsterViewX.icns'), chunk('icns', Buffer.concat(icons)));
