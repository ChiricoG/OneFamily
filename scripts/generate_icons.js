// Generates the Companion App icons in app/assets/icons: ui_*.png (white, tinted by the app) and btn_*.png.
// Usage: node scripts/generate_icons.js <folder of the npm package lucide-static>   (needs Playwright)
const fs = require('fs'), path = require('path'), { chromium } = require('playwright');
const root = path.join(__dirname, '..', 'app', 'assets'), out = path.join(root, 'icons');
const lucide = path.join(process.argv[2], 'icons');

const UI = { // name in the app: Lucide icon, size
  settings: ['settings', 32], tester: ['gamepad-2', 32], dualsense: ['gamepad-directional', 32], remap: ['shuffle', 32],
  info: ['info', 32], deadzone: ['crosshair', 32], trigger: ['gauge', 32], swap: ['arrow-up-down', 32],
  vibration: ['vibrate', 32], layout: ['layout-grid', 32], bell: ['bell', 32], back: ['panel-top', 32],
  touchpad: ['pointer', 32], lightbar: ['lightbulb', 32], color: ['palette', 32], brightness: ['sun', 32],
  effect: ['zap', 32], target: ['target', 32], players: ['users', 32], speaker: ['volume-2', 32], mute: ['mic-off', 32],
  bluetooth: ['bluetooth', 32], download: ['download', 32], ok: ['circle-check', 28], fail: ['circle-x', 28],
  refresh: ['refresh-cw', 32], usb: ['usb', 32], buttons: ['circle-dot', 32], offline: ['wifi-off', 32],
  prev: ['chevron-left', 24], next: ['chevron-right', 24],
  keyboard: ['keyboard', 32], mouse: ['mouse', 32] };

const label = (t, w, fs) => [w, 32, `<rect x="1" y="1" width="${w - 2}" height="30" rx="8" fill="#22324a" stroke="#6f88a8" stroke-width="1.5"/>
  <text x="${w / 2}" y="${16 + fs * 0.355}" font-family="M" font-size="${fs}" text-anchor="middle" fill="#fff">${t}</text>`];
const round = (inner, stroke = '#6f88a8') => [36, 36, `<circle cx="18" cy="18" r="16.5" fill="#22324a" stroke="${stroke}" stroke-width="1.5"/>${inner}`];
const line = (c, d) => `<path d="${d}" fill="none" stroke="${c}" stroke-width="2.8" stroke-linecap="round" stroke-linejoin="round"/>`;
const pad = (on) => { // D-pad, with the highlighted directions
  const arm = (a) => `<path transform="rotate(${a} 18 18)" d="M14 5.5 a1.5 1.5 0 0 1 1.5 -1.5 h5 a1.5 1.5 0 0 1 1.5 1.5 v6.5 l-4 4 l-4 -4 z" fill="${on.includes(a) ? '#fff' : '#4d6484'}"/>`;
  return [36, 36, [0, 90, 180, 270].map(arm).join('')];
};
const arrow = (a) => round(`<path transform="rotate(${a} 18 18)" d="M18 11.5 L24.5 22 H11.5 Z" fill="#fff" stroke="#fff" stroke-width="1.5" stroke-linejoin="round"/>`);
const BTN = {
  cross_blue: round(line('#7fb2ff', 'M12.5 12.5 L23.5 23.5 M23.5 12.5 L12.5 23.5')),
  circle: round('<circle cx="18" cy="18" r="6.8" fill="none" stroke="#ff7b7b" stroke-width="2.8"/>'),
  square: round(line('#f39ad3', 'M12 12 H24 V24 H12 Z')),
  triangle: round(line('#5fe0a8', 'M18 10.8 L25 23 H11 Z')),
  ps: round('<text x="18" y="22.6" font-family="M" font-size="13" text-anchor="middle" fill="#fff">PS</text>'),
  l3: round('<text x="18" y="22.6" font-family="M" font-size="13" text-anchor="middle" fill="#fff">L3</text>'),
  r3: round('<text x="18" y="22.6" font-family="M" font-size="13" text-anchor="middle" fill="#fff">R3</text>'),
  l1: label('L1', 44, 15), r1: label('R1', 44, 15), l2: label('L2', 44, 15), r2: label('R2', 44, 15),
  options: label('OPTIONS', 82, 13), share: label('SHARE', 82, 13), touchpad: label('TOUCH', 82, 13),
  arrows: pad([90, 270]), dpad_up: arrow(0), dpad_right: arrow(90), dpad_down: arrow(180), dpad_left: arrow(270) };

(async () => {
  const font = fs.readFileSync(path.join(root, 'fonts', 'font_semibold.ttf')).toString('base64');
  const browser = await chromium.launch(), page = await browser.newPage();
  const render = async (name, w, h, body) => {
    await page.setViewportSize({ width: w, height: h });
    await page.setContent(`<style>@font-face{font-family:M;src:url(data:font/ttf;base64,${font})}body{margin:0}svg{display:block}</style>${body}`);
    await page.evaluate(() => document.fonts.load('15px M').then(() => document.fonts.ready));
    await page.screenshot({ path: path.join(out, name + '.png'), omitBackground: true });
  };
  for (const [name, [icon, size]] of Object.entries(UI)) {
    const svg = fs.readFileSync(path.join(lucide, icon + '.svg'), 'utf8').replace(/<!--.*?-->/s, '');
    await render('ui_' + name, size, size, `<div style="color:#fff">${svg.replace('width="24"', `width="${size}"`).replace('height="24"', `height="${size}"`)}</div>`);
  }
  for (const [name, [w, h, svg]] of Object.entries(BTN))
    await render('btn_' + name, w, h, `<svg xmlns="http://www.w3.org/2000/svg" width="${w}" height="${h}">${svg}</svg>`);
  await browser.close();
})();
