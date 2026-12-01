// Автотесты рендера формул: node tests/run_tests.js [--ino путь.ino] [--gallery папка]
// Берёт веб-страницу прямо из прошивки (.ino), прогоняет каждый пример из cases.txt
// через тот же render(), что и на телефоне, и проверяет результат.
const fs = require('fs'), path = require('path');
const { chromium } = require('playwright');

const root = path.resolve(__dirname, '..');
// какую прошивку проверять: --ino <путь>, по умолчанию бета
const inoPath = process.argv.includes('--ino') ? path.resolve(process.argv[process.argv.indexOf('--ino') + 1]) : path.join(root, 'beta/beta.ino');
const ino = fs.readFileSync(inoPath, 'utf8');
const html = ino.split('R"rawliteral(')[1].split(')rawliteral"')[0];

// cases.txt: "## раздел"; внутри раздела примеры через строку "---", иначе каждая строка — пример
const cases = [];
let sec = '', buf = [];
const flush = () => {
  if (!buf.length) return;
  const txt = buf.join('\n');
  const parts = txt.includes('\n---\n') || buf.includes('---') ? txt.split(/\n?^---$\n?/m) : buf;
  for (const p of parts) if (p.trim()) cases.push({ sec, src: p.replace(/^\n+|\n+$/g, '') });
  buf = [];
};
for (const l of fs.readFileSync(path.join(__dirname, 'cases.txt'), 'utf8').replace(/\r/g, '').split('\n')) {
  if (l.startsWith('## ')) { flush(); sec = l.slice(3); } else buf.push(l);
}
flush();

(async () => {
  const br = await chromium.launch();
  const pg = await br.newPage({ viewport: { width: 500, height: 800 } });
  const errs = [];
  pg.on('pageerror', e => errs.push(e.message));
  await pg.route('**/*', r => r.request().url().endsWith('/src')
    ? r.fulfill({ body: '' }) : r.fulfill({ contentType: 'text/html', body: html }));
  await pg.goto('http://192.168.4.1/');
  await pg.waitForTimeout(300);

  const res = await pg.evaluate(cases => cases.map(c => {
    const out = { ...c, problems: [], imgs: [] };
    try {
      ta.value = c.src; render();
      const allow = s => (c.src.includes('\\' + s) || c.src.includes('\\left' + s) || c.src.includes('\\right' + s));
      const texts = [];
      const walk = b => {
        if (!b || typeof b !== 'object') return;
        if (b.k === 't') { texts.push(b.t); if (b.u && !c.sec.startsWith('22')) out.problems.push('неизвестная команда: ' + b.t); }
        for (const k of ['items', 'num', 'den', 'b', 'sup', 'sub', 'c', 'ix', 'lab'])
          if (Array.isArray(b[k])) b[k].forEach(walk); else walk(b[k]);
        if (b.rows) b.rows.forEach(r => r.forEach(walk));
      };
      let lines = 0;
      for (const p of pages) for (const { ln } of p) { walk(ln); lines++;
        if (ln.w > TW + 1 && !ln.tile) out.problems.push('не влезает по ширине: ' + Math.round(ln.w) + 'px'); }
      const t = texts.join('');
      if (/\\/.test(t) && !allow('backslash')) out.problems.push('остался \\ : ' + t);
      if (/[{}]/.test(t) && !c.sec.startsWith('22') && !allow('{') && !allow('}') && !allow('lbrace')) out.problems.push('остались { } : ' + t);
      if (/&/.test(t) && !allow('&')) out.problems.push('остался & : ' + t);
      if (/\$/.test(t) && !allow('$')) out.problems.push('остался $ : ' + t);
      if (/`/.test(t)) out.problems.push('остались ``` : ' + t);
      if (/(^|[^a-zа-я])(frac|sqrt|begin|end|left|right|cdot|text|mathrm|cancel|overbrace|underbrace|alpha)(?![a-z])/.test(t))
        out.problems.push('видно имя команды: ' + t);
      if (!pages.length && !/phantom/.test(c.src)) out.problems.push('пустой результат');
      out.text = t; out.pages = pages.length;
      out.imgs = [...document.querySelectorAll('#pages canvas')].map(cv => cv.toDataURL());
    } catch (e) { out.problems.push('исключение: ' + e.message); }
    return out;
  }), cases);

  let bad = 0;
  for (const r of res) if (r.problems.length) {
    bad++;
    console.log(`✗ [${r.sec}] ${JSON.stringify(r.src).slice(0, 90)}\n    ${r.problems.join('\n    ')}`);
  }
  if (errs.length) { console.log('Ошибки JS:', errs); bad++; }
  console.log(`\n${res.length - bad} / ${res.length} примеров без замечаний`);

  if (process.argv.includes('--gallery')) {
    const out = process.argv[process.argv.indexOf('--gallery') + 1] || path.join(__dirname, 'gallery');
    fs.mkdirSync(out, { recursive: true });
    const secs = [...new Set(res.map(r => r.sec))];
    for (const [i, s] of secs.entries()) {
      const body = res.filter(r => r.sec === s).map(r =>
        `<div class=c><pre>${r.src.replace(/&/g, '&amp;').replace(/</g, '&lt;').slice(0, 300)}</pre>` +
        r.imgs.map(u => `<img src="${u}">`).join('') + (r.problems.length ? `<b>${r.problems.join('<br>')}</b>` : '') + '</div>').join('');
      const gp = await br.newPage({ viewport: { width: 1000, height: 600 } });
      await gp.setContent(`<style>body{background:#333;color:#ddd;font:11px monospace;margin:4px;display:flex;flex-wrap:wrap;gap:4px}
        .c{background:#222;padding:2px;width:244px}pre{margin:0 0 2px;white-space:pre-wrap;max-height:36px;overflow:hidden}
        img{width:240px;image-rendering:pixelated;display:block;margin:1px}b{color:#f66}</style>${body}`);
      await gp.screenshot({ path: path.join(out, `${String(i + 1).padStart(2, '0')}.png`), fullPage: true });
      await gp.close();
    }
    console.log('Галерея:', out);
  }
  await br.close();
  process.exit(bad ? 1 : 0);
})();
