const http = require('node:http');
const fs = require('node:fs');
const path = require('node:path');

const firmwareRoot = path.resolve(__dirname, '..');
const palettePath = path.join(firmwareRoot, 'main', 'emulator_ui_palette.json');
const previewPath = path.join(__dirname, 'ui-preview.html');
const port = Number(process.argv[2] || 8000);
const paletteNames = {
  background: 'bg', panel: 'panel', muted: 'muted', text: 'white',
  accent: 'lime', selected: 'selected', disabled: 'disabled', warning: 'warning',
};

function rgb888To565(rgb) {
  const red = (rgb >>> 16) & 0xff;
  const green = (rgb >>> 8) & 0xff;
  const blue = rgb & 0xff;
  return ((red & 0xf8) << 8) | ((green & 0xfc) << 3) | (blue >>> 3);
}

function readPalette() {
  const source = JSON.parse(fs.readFileSync(palettePath, 'utf8'));
  const palette = {};
  for (const [key, value] of Object.entries(source)) {
    if (!Object.hasOwn(paletteNames, key) || typeof value !== 'string' || !/^#[0-9a-fA-F]{6}$/.test(value)) {
      throw new Error(`Invalid ${key} color in emulator_ui_palette.json`);
    }
    palette[paletteNames[key]] = rgb888To565(Number.parseInt(value.slice(1), 16));
  }
  if (Object.keys(palette).length !== Object.keys(paletteNames).length) {
    throw new Error('Palette must define all eight named colors');
  }
  return palette;
}

function send(res, status, type, body) {
  res.writeHead(status, {
    'Content-Type': type,
    'Cache-Control': 'no-store',
    'X-Content-Type-Options': 'nosniff',
  });
  res.end(body);
}

const server = http.createServer((req, res) => {
  const pathname = new URL(req.url, 'http://127.0.0.1').pathname;
  if (req.method !== 'GET') return send(res, 405, 'text/plain; charset=utf-8', 'GET only');
  if (pathname === '/' || pathname === '/docs/ui-preview.html') {
    return fs.readFile(previewPath, (error, page) => error
      ? send(res, 500, 'text/plain; charset=utf-8', 'Could not read the preview page')
      : send(res, 200, 'text/html; charset=utf-8', page));
  }
  if (pathname === '/palette.json') {
    try {
      return send(res, 200, 'application/json; charset=utf-8', JSON.stringify(readPalette()));
    } catch (error) {
      return send(res, 500, 'text/plain; charset=utf-8', error.message);
    }
  }
  return send(res, 404, 'text/plain; charset=utf-8', 'Not found');
});

if (!Number.isInteger(port) || port < 1 || port > 65535) {
  throw new Error('Port must be an integer from 1 to 65535');
}
server.listen(port, '127.0.0.1', () => {
  console.log(`PocketGBA UI preview: http://127.0.0.1:${port}/docs/ui-preview.html`);
  console.log('Serving only on this computer. Press Ctrl+C to stop.');
});
