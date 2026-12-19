// Icones des commandes Meta Quest, dans la direction artistique des HUD du mod (src/theme.h) : fond gris fumee translucide,
// filets argent, losanges aux points cardinaux, motif blanc-gris, accent cyan. Lettres : police du jeu (lue, non redistribuee).
const fs = require('fs'), { execFileSync } = require('child_process');
// DMVR_GAME : dossier du jeu (la police vient de votre installation, elle n'est pas redistribuee)
const FONT = (process.env.DMVR_GAME || 'C:/Program Files (x86)/Steam/steamapps/common/Dark Messiah Might and Magic Single Player') + '/mm/resource/DM.ttf';
const IVORY = '#e8e9eb', INK = '#0c0c0d', SILVER = '#acaeb1', SILVER_LO = '#56585c', CYAN = '#1c96b6', CYAN_HI = '#6ecde8';
const magick = a => execFileSync('magick', a);
const svg = body => `<svg xmlns="http://www.w3.org/2000/svg" width="512" height="512" viewBox="0 0 512 512">${body}</svg>`;
// fond : comme la monture de la roue et de la lunette
const diamond = (x, y) => `<path d="M${x} ${y - 24} L${x + 17} ${y} L${x} ${y + 24} L${x - 17} ${y} Z" fill="${SILVER}" stroke="${INK}" stroke-width="5"/><path d="M${x} ${y - 9} L${x + 6} ${y} L${x} ${y + 9} L${x - 6} ${y} Z" fill="#e8e9eb"/>`;
const disc = svg(`<circle cx="256" cy="256" r="232" fill="#101011" fill-opacity="0.86"/><circle cx="256" cy="256" r="232" fill="none" stroke="${SILVER}" stroke-width="12"/><circle cx="256" cy="256" r="212" fill="none" stroke="${SILVER_LO}" stroke-width="6"/>` + diamond(256, 28) + diamond(256, 484) + diamond(28, 256) + diamond(484, 256));
fs.writeFileSync('svg/_medaillon.svg', disc);
magick(['-background', 'none', 'svg/_medaillon.svg', '_medaillon.png']);

// motifs (tracés pleins, contour sombre)
const solid = d => `<path d="${d}" fill="${IVORY}" stroke="${INK}" stroke-width="12" stroke-linejoin="round"/>`;
const accent = d => `<path d="${d}" fill="${CYAN_HI}" stroke="${INK}" stroke-width="12" stroke-linejoin="round"/>`;
const chevron = (x, y, dir) => accent({ r: `M${x} ${y - 46} L${x + 50} ${y} L${x} ${y + 46} Z`, l: `M${x} ${y - 46} L${x - 50} ${y} L${x} ${y + 46} Z`,
  u: `M${x - 46} ${y} L${x} ${y - 50} L${x + 46} ${y} Z`, d: `M${x - 46} ${y} L${x} ${y + 50} L${x + 46} ${y} Z` }[dir]);
// grip et gachette : la forme du bouton, assez large pour que la lettre de la main garde une marge tout autour (formes attribuees au choix de l'utilisateur : grip = forme courbe, gachette = rectangle)
const mirror = (h, body) => h === 'R' ? `<g transform="translate(512 0) scale(-1 1)">${body}</g>` : body;
const grip = h => mirror(h, solid('M190 96 C232 80 318 86 344 120 C360 190 364 300 356 376 C344 424 250 440 200 424 C164 410 152 384 152 344 L156 150 C158 122 168 106 190 96 Z'));
const trigger = h => mirror(h, solid('M122 108 H390 C414 108 428 124 424 150 C408 312 330 420 210 426 C150 428 108 402 112 362 C116 336 140 328 162 338 C160 270 134 200 108 156 C96 130 100 108 122 108 Z'));
const stick = click => `<circle cx="256" cy="256" r="104" fill="${IVORY}" stroke="${INK}" stroke-width="12"/>` +
  (click ? `<circle cx="256" cy="256" r="154" fill="none" stroke="${CYAN_HI}" stroke-width="18"/>`
         : chevron(256, 122, 'u') + chevron(256, 390, 'd') + chevron(122, 256, 'l') + chevron(390, 256, 'r'));
const menu = [192, 256, 320].map(y => solid(`M150 ${y - 20} H362 V${y + 20} H150 Z`)).join('');

const names = [];
function make(name, body, text, cap, dx = 0) {
  const args = ['_medaillon.png'];
  if (body) { fs.writeFileSync(`svg/${name}.svg`, svg(body)); args.push('(', '-background', 'none', `svg/${name}.svg`, ')', '-composite'); }
  if (text) args.push('-font', FONT, '-pointsize', '270', '-gravity', 'center', '-stroke', INK, '-strokewidth', '22', '-annotate', '+0+6', text, '-stroke', 'none', '-fill', IVORY, '-annotate', '+0+6', text);
  if (cap) args.push('-font', FONT, '-pointsize', '150', '-gravity', 'center', '-stroke', 'none', '-fill', INK, '-annotate', (dx < 0 ? '' : '+') + dx + '+4', cap);
  magick([...args, '-resize', '256x256', `${name}.png`]);
  names.push(name);
}
for (const h of ['L', 'R']) { make('grip_' + h, trigger(h), null, h, h === 'L' ? 14 : -14); make('trigger_' + h, grip(h), null, h); }
for (const h of ['L', 'R']) { make('stick_' + h, stick(false), null, h); make('stickclick_' + h, stick(true), null, h); } make('button_menu', menu);
for (const c of ['A', 'B', 'X', 'Y']) make('button_' + c, null, c);
magick(['montage', '-font', 'C:/Windows/Fonts/arial.ttf', '-label', '%t', ...names.map(n => `${n}.png`), '-background', '#3a3c40', '-fill', 'white', '-pointsize', '18', '-geometry', '200x200+12+10', '-tile', '4x', 'apercu.png']);
console.log(names.length + ' icones');
