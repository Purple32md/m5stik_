/*
 *  M5StickC Plus2 — шпаргалка с формулами по Wi-Fi            v1.5
 *
 *  Как работает:
 *   • стик поднимает свою Wi-Fi точку и веб-страницу http://192.168.4.1
 *   • на странице пишешь текст с формулами ИЛИ вставляешь ответ ChatGPT как есть:
 *     LaTeX (\[ … \], \( … \), $…$, \frac, \sqrt, \boxed, cases, aligned, \text …)
 *     и markdown (**жирный**, ### заголовки, списки) распознаются сами.
 *     Старый простой синтаксис тоже работает: дроби a/b, x^2, x_1, √(x), H2SO4, Дано/Решение.
 *     Формулы рисует браузер телефона — любые языки и знаки, без шрифтов на стике
 *   • страница сама режет всё на «страницы» 240×135 точек, показывает
 *     предпросмотр (ровно то, что будет на экране) и отправляет их на стик
 *   • стик хранит страницы и исходный текст во flash (LittleFS),
 *     после перезагрузки всё остаётся
 *
 *  Кнопки:  A (большая, «M5») — вниз (следующая страница),  B (боковая) — вверх
 *  (предыдущая), короткое нажатие кнопки питания — тоже вниз. Удержание A/B листает
 *  само. На краях листание останавливается. После нажатия в углу на секунду
 *  появляется номер страницы «2/5». Кнопки читаются напрямую с ножек
 *  (A = GPIO37, B = GPIO39, питание = GPIO35), без зависимости от библиотеки.
 *  Экран гаснет через 60 с без нажатий (Wi-Fi продолжает работать); любая кнопка
 *  снова включает его. Кнопка питания: короткое нажатие — включить экран,
 *  удержание 2 с — выключить стик. На стартовом экране показан заряд батареи.
 *
 *  Arduino IDE:
 *    Библиотека:  M5Unified (Менеджер библиотек; M5GFX установится сама)
 *    Плата:       M5StickCPlus2 (пакет плат M5Stack) или ESP32 Dev Module
 *    Partition Scheme: любая со SPIFFS-разделом (в нём хранятся страницы)
 */

#include <M5Unified.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <LittleFS.h>

// ------------------------------ настройки ------------------------------
const char* AP_SSID    = "M5Stick";     // имя Wi-Fi сети стика
const char* AP_PASS    = "12345678";    // пароль (минимум 8 символов); nullptr = без пароля
const char* TEXT_FILE  = "/text.txt";   // исходный текст (чтобы редактировать потом)
const char* PAGES_FILE = "/pages.bin";  // готовые страницы-картинки
const uint32_t SCREEN_TIMEOUT_MS = 60 * 1000UL;   // экран гаснет через столько мс без нажатий (0 = никогда)
const uint8_t  BRIGHTNESS = 120;                   // яркость экрана 0..255
const char*    NICK = "purple";                    // ник на стартовом экране
const bool     SIDE_B_IS_UP = true;                // false — поменять местами: B вниз, кнопка питания вверх
const uint8_t  NICK_RGB[3] = {165, 95, 255};       // цвет ника (R, G, B) — фиолетовый
// -----------------------------------------------------------------------

const int PW = 240, PH = 135;               // экран в альбомной ориентации
const int PAGE_BYTES = PW * PH / 4;         // 2 бита на точку (4 уровня серого) = 8100 байт

WebServer server(80);
DNSServer dns;
File     upFile;
uint8_t  pageBuf[PAGE_BYTES];
uint16_t rowBuf[PW];
uint16_t gray[4];
int      pageCount = 0, page = 0;
bool     screenOn = true;
uint16_t nickCol;
uint32_t hudUntil = 0;                      // до какого момента показывать номер страницы в углу

// --- кнопки напрямую с ножек (замыкают на землю), с антидребезгом ---
struct Btn {
  uint8_t pin; bool state = false, prev = false, event = false; uint32_t tChange = 0, tPress = 0;
  explicit Btn(uint8_t p) : pin(p) {}
};
Btn btnA{37}, btnB{39}, btnPwr{35};

void btnRead(Btn& b) {
  bool raw = digitalRead(b.pin) == LOW;
  uint32_t now = millis();
  if (raw != b.prev) { b.prev = raw; b.tChange = now; return; }
  if (raw != b.state && now - b.tChange >= 20) {      // состояние держится 20 мс — принимаем
    b.state = raw;
    if (raw) { b.event = true; b.tPress = now; }
  }
}
bool btnTake(Btn& b) { bool e = b.event; b.event = false; return e; }   // было ли нажатие (один раз)
uint32_t lastActivity = 0, lastInfoDraw = 0;

// ------------------------------ web-страница ---------------------------
const char PAGE[] PROGMEM = R"rawliteral(<!DOCTYPE html><html lang="ru"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#000000">
<title>purple — формулы на стике</title>
<style>
/* чёрно-белая тема */
:root{--bg:#000;--fg:#fff;--mut:#9a9a9a;--line:#333;--card:#0d0d0d;--btn:#1a1a1a}
html{color-scheme:dark;-webkit-text-size-adjust:100%}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
body{margin:0 auto;padding:12px 14px 150px;background:var(--bg);color:var(--fg);font-family:system-ui,-apple-system,sans-serif;line-height:1.45;max-width:640px}
header{display:flex;align-items:baseline;justify-content:space-between;gap:8px;margin:2px 0 12px}
h1{font-size:20px;margin:0;font-weight:500;letter-spacing:.2px}
h1 b{font-weight:800}
.ver{font-size:12px;color:var(--mut);border:1px solid var(--line);border-radius:20px;padding:1px 8px}
.lbl{display:flex;justify-content:space-between;align-items:center;font-size:12px;text-transform:uppercase;letter-spacing:1px;color:var(--mut);margin:14px 0 6px}
.lnk{background:none;border:0;color:var(--fg);font-size:13px;text-transform:none;letter-spacing:0;text-decoration:underline;padding:4px 0}
textarea{display:block;width:100%;height:30vh;min-height:140px;padding:12px;font-family:inherit;font-size:16px;line-height:1.45;color:var(--fg);background:var(--card);border:1px solid var(--line);border-radius:12px;resize:vertical}
textarea:focus{outline:none;border-color:var(--fg)}
textarea::placeholder{color:#666}
.strip{display:flex;gap:6px;overflow-x:auto;padding:2px 0 6px;scrollbar-width:none}
.strip::-webkit-scrollbar{display:none}
.strip button{flex:0 0 auto;min-width:42px;height:42px;padding:0 10px;font-size:18px;border:1px solid var(--line);border-radius:10px;background:var(--btn);color:var(--fg)}
.strip button:active{background:var(--fg);color:var(--bg)}
.strip .t{font-size:15px;font-weight:600;background:var(--fg);color:var(--bg);border-color:var(--fg)}
.strip .t:active{background:#bbb}
.set{display:flex;gap:10px;align-items:center;flex-wrap:wrap}
.seg{display:flex;border:1px solid var(--line);border-radius:10px;overflow:hidden}
.seg button{border:0;background:transparent;color:var(--fg);font-size:15px;padding:9px 13px;min-width:44px}
.seg button+button{border-left:1px solid var(--line)}
.seg button.on{background:var(--fg);color:var(--bg);font-weight:700}
select{display:none}
.sw{display:flex;align-items:center;gap:8px;font-size:15px;cursor:pointer;user-select:none}
.sw input{appearance:none;-webkit-appearance:none;width:44px;height:26px;border-radius:13px;background:var(--btn);border:1px solid var(--line);position:relative;margin:0;transition:.15s}
.sw input::after{content:"";position:absolute;top:2px;left:2px;width:20px;height:20px;border-radius:50%;background:var(--mut);transition:.15s}
.sw input:checked{background:var(--fg);border-color:var(--fg)}
.sw input:checked::after{left:20px;background:var(--bg)}
#info{color:var(--fg);font-weight:600;text-transform:none;letter-spacing:0;font-size:13px}
#pages{display:grid;gap:10px}
.pg{position:relative}
.pg canvas{display:block;width:100%;image-rendering:pixelated;border:1px solid var(--line);border-radius:8px}
.pg::after{content:attr(data-n);position:absolute;right:6px;bottom:6px;font-size:11px;background:var(--fg);color:var(--bg);padding:1px 6px;border-radius:6px;font-weight:700;opacity:.85}
.empty{color:var(--mut);font-size:14px;text-align:center;padding:24px 0;border:1px dashed var(--line);border-radius:8px}
.bar{position:fixed;left:0;right:0;bottom:0;background:rgba(0,0,0,.92);border-top:1px solid var(--line);padding:10px 14px calc(10px + env(safe-area-inset-bottom));backdrop-filter:blur(6px);-webkit-backdrop-filter:blur(6px)}
.bar .in{max-width:640px;margin:0 auto}
#status{font-size:14px;color:var(--mut);min-height:1.4em;margin-bottom:8px;text-align:center}
#status.ok{color:var(--fg);font-weight:600}
#status.err{color:var(--fg);font-weight:700;text-decoration:underline}
.btns{display:flex;gap:8px}
.big{flex:1;padding:15px;font-size:17px;font-weight:700;border:0;border-radius:12px;background:var(--fg);color:var(--bg)}
.big:active{background:#bbb}
.big:disabled{opacity:.5}
.clr{flex:0 0 auto;background:transparent;color:var(--fg);font-weight:500;border:1px solid var(--line)}
.clr:active{background:var(--btn)}
details{margin-top:18px;font-size:14px;color:#ccc;border:1px solid var(--line);border-radius:12px;padding:10px 12px}
summary{cursor:pointer;color:var(--fg);font-weight:600}
details p{margin:8px 0}
code{background:var(--btn);color:var(--fg);padding:1px 5px;border-radius:4px;border:1px solid var(--line)}
</style></head><body>
<header><h1><b>purple</b> · формулы</h1><span class="ver">v1.5</span></header>
<div class="lbl"><span>Текст</span><button class="lnk" id="wipe" type="button">стереть поле</button></div>
<textarea id="src" placeholder="Вставь ответ ChatGPT как есть или пиши сам: x = (-b ± √(b^2 - 4ac))/(2a)"></textarea>
<div class="lbl"><span>Шаблоны и символы</span><span>← листай →</span></div>
<div class="strip" id="tpl"></div>
<div class="strip" id="pal"></div>
<div class="lbl"><span>Вид</span></div>
<div class="set">
<div class="seg" id="seg"></div>
<select id="size"><option>12</option><option>14</option><option selected>16</option><option>18</option><option>20</option></select>
<label class="sw"><input type="checkbox" id="dark" checked> тёмный фон</label>
</div>
<div class="lbl"><span>Предпросмотр — как на экране</span><span id="info"></span></div>
<div id="pages"></div>
<div class="bar"><div class="in">
<div id="status">Нажми «Показать», чтобы отправить на стик</div>
<div class="btns"><button class="big" id="send">Показать на экране</button><button class="big clr" id="clear">Очистить</button></div>
</div></div>
<details><summary>Как писать формулы</summary>
<p><b>Из ChatGPT</b>: под ответом нажми «Копировать» и вставь сюда весь текст как есть. Понимает <code>\[ … \]</code>, <code>\( … \)</code>, <code>$…$</code>, <code>$$…$$</code>, <code>\frac</code>, <code>\sqrt[3]{}</code>, <code>\boxed{}</code>, <code>\cdot \pm \neq \le \to \infty</code>, греческие буквы, <code>\text{}</code>, <code>\left( \right)</code>, системы <code>\begin{cases}</code>, <code>aligned</code>, матрицы, <code>\vec</code>, <code>\overline</code>, <code>\lim_{x\to0}</code>, <code>^\circ</code>, химию <code>\ce{H2SO4}</code>, а ещё <code>**жирный**</code>, заголовки <code>###</code> и списки. Формулы встают по центру; длинные сначала чуть уменьшаются, потом переносятся по знакам = + −.</p>
<p><code>a/b</code> — дробь. Берётся по одному «слову» с каждой стороны, для выражений ставьте скобки: <code>(a+b)/(c-d)</code>, <code>(sin α)/(cos α)</code>. <code>a / b</code> с пробелами — обычная косая черта.</p>
<p><code>x^2</code>, <code>x^(n+1)</code> — степень. <code>x_1</code>, <code>a_(n+1)</code> — индекс.</p>
<p><code>√2</code>, <code>√(x+1)</code> — корень. <code>∑_(i=1)^n</code>, <code>∫_a^b</code>, <code>lim_(x→0)</code> — пределы.</p>
<p>Символы — с панели или с клавиатуры, подойдут любые. С обычной клавиатуры тоже можно: <code>sqrt</code> → √, <code>&lt;=</code> <code>&gt;=</code> <code>!=</code> <code>+-</code> <code>-&gt;</code> <code>=&gt;</code> → ≤ ≥ ≠ ± → ⇒, <code>*</code> → ·, <code>pi</code> → π, <code>inf</code> → ∞, <code>deg</code> → °, <code>sum</code> <code>prod</code> <code>int</code> → ∑ ∏ ∫.</p>
<p>Физика и химия: строка, начинающаяся с <code>Дано:</code>, <code>Найти:</code>, <code>Решение:</code>, <code>Ответ:</code>, <code>Задача 1.</code> — заголовок жирным. Единицы <code>м/с</code>, <code>км/ч</code>, <code>г/моль</code> так и остаются в строку (дробь из них — <code>(м)/(с)</code>). Заглавная буква с цифрой сама уходит в индекс: <code>H2SO4</code> → H₂SO₄, <code>R1</code> → R₁ (для степени пиши <code>X^2</code>). Заряды: <code>SO4^(2-)</code>, <code>Na^+</code>; реакции: <code>-&gt;</code> → →, <code>&lt;-&gt;</code> → ⇌, <code>degC</code> → °C, <code>~=</code> → ≈, <code>см2</code> → см², <code>м/с2</code> → м/с², <code>CuSO4*5H2O</code> → CuSO₄·5H₂O. Греческие буквы словами: <code>rho</code>, <code>lambda</code>, <code>Delta</code>, <code>nu</code>… Условия реакции над стрелкой: <code>-&gt;^(t°)</code>, под ней: <code>-&gt;_(kat)</code>. Строка <code>---</code> — черта между задачами, <code>#</code> в начале строки — вся строка жирная.</p>
<p>Фигурные скобки <code>{…}</code> группируют, но не показываются. <code>\</code> перед знаком выводит его как есть: <code>\/</code>, <code>\^</code>.</p>
</details>
<script>
const W=240,H=135,MX=2,TW=234;
const $=id=>document.getElementById(id);
const ta=$('src'),sizeSel=$('size'),darkCb=$('dark'),pagesDiv=$('pages'),info=$('info'),st=$('status');
const FONT='Roboto,"Helvetica Neue",Arial,sans-serif';
const mc=document.createElement('canvas').getContext('2d');
let g;
const font=(s,b)=>(b?'bold ':'')+s+'px '+FONT;
const met=s=>({a:Math.round(s*.76),d:Math.round(s*.24)});
const tw=(t,s,b)=>{mc.font=font(s,b);return mc.measureText(t).width;};
const OPS=new Set([...'+-−±∓·×÷∪∩']),RELS=new Set([...'=<>≤≥≠≈≡≅∼∝→←↔⇒⇐⇔⇌∈∉⊂⊆⊃⊄↦']);
const LIM=new Set(['∑','∏','lim','max','min','→','⇌']),BIG=new Set([...'∑∏∫∬∮']);
const ATOM=/[\p{L}\p{N}.,'′″]/u,CYR=/^[а-яё]+$/i,LABEL=/^\s*(Задача\s*\d*[.:]|\p{L}{1,14}(?:\s\d+)?:)/u;

/* ---------- разбор простого синтаксиса (a/b, x^2, H2SO4) в дерево ---------- */
function seq(a){return a.length===1&&a[0]!=='sp'?a[0]:{t:'seq',items:a};}
function argOk(s,i){return i<s.length&&s[i]!==' '&&s[i]!==')'&&s[i]!=='}';}
function isWord(n){return n&&n!=='sp'&&n.t==='x'&&/^\p{L}+$/u.test(n.s);}
function popBase(a){
  if(!a.length||a[a.length-1]==='sp')return{t:'x',s:''};
  let b=a.pop();
  if(b.t==='p'&&isWord(a[a.length-1]))b={t:'seq',items:[a.pop(),b]};
  return b;
}
function addScript(b,k,arg){
  const u=arg&&arg.t==='g'?arg.c:arg;
  if(k==='sup'&&u&&u.t==='x'&&(u.s==='°'||u.s==='∘'))return{t:'seq',items:[b,{t:'x',s:'°'}]};   /* x^\circ -> x° */
  if(b.t==='s'&&!b[k]){b[k]=arg;return b;}
  return{t:'s',base:b,sup:k==='sup'?arg:null,sub:k==='sub'?arg:null};
}
function parseArg(s,i,scripts){
  let n;
  if(s[i]==='('||s[i]==='{'){const r=parseSeq(s,i+1,s[i]==='('?')':'}');n={t:s[i]==='('?'p':'g',c:seq(r.items)};i=r.i;}
  else if(s[i]==='√'){const r=parseArg(s,i+1);n={t:'q',c:r.n};i=r.i;}
  else if(s[i]==='\\'&&i+1<s.length){n={t:'x',s:s[i+1]};i+=2;}
  else{let j=i;if('+-−'.includes(s[j]))j++;while(j<s.length&&ATOM.test(s[j]))j++;
    while(j>i+1&&/[.,]/.test(s[j-1]))j--;if(j===i)j=i+1;n={t:'x',s:s.slice(i,j)};i=j;
    if(isWord(n)&&s[i]==='('){const r=parseSeq(s,i+1,')');n={t:'seq',items:[n,{t:'p',c:seq(r.items)}]};i=r.i;}}
  if(scripts)while((s[i]==='^'||s[i]==='_')&&argOk(s,i+1)){const r=parseArg(s,i+1);n=addScript(n,s[i]==='^'?'sup':'sub',r.n);i=r.i;}
  return{n,i};
}
function parseSeq(s,i,stop){
  const a=[];
  while(i<s.length){
    const c=s[i];
    if(c===stop)return{items:a,i:i+1};
    if(c===' '||c==='\t'){a.push('sp');i++;continue;}
    if(c==='\\'&&i+1<s.length){a.push({t:'x',s:s[i+1]});i+=2;continue;}
    if(c==='('||c==='{'){const r=parseSeq(s,i+1,c==='('?')':'}');a.push({t:c==='('?'p':'g',c:seq(r.items)});i=r.i;continue;}
    if(c==='√'&&argOk(s,i+1)){const r=parseArg(s,i+1);a.push({t:'q',c:r.n});i=r.i;continue;}
    if((c==='^'||c==='_')&&argOk(s,i+1)){const b=popBase(a),r=parseArg(s,i+1);a.push(addScript(b,c==='^'?'sup':'sub',r.n));i=r.i;continue;}
    if(c==='/'&&argOk(s,i+1)&&a.length&&a[a.length-1]!=='sp'){const p=a[a.length-1];
      if(!(p.t==='x'&&CYR.test(p.s)&&/[а-яё]/i.test(s[i+1]))){const n=popBase(a),r=parseArg(s,i+1,true);a.push({t:'f',n,d:r.n});i=r.i;continue;}}
    if(ATOM.test(c)){let j=i+1;while(j<s.length&&ATOM.test(s[j]))j++;a.push({t:'x',s:s.slice(i,j)});i=j;continue;}
    a.push({t:'x',s:c});i++;
  }
  return{items:a,i};
}

/* ---------- разбор LaTeX (как пишет ChatGPT) в то же дерево ---------- */
const TX={cdot:'·',cdotp:'·',times:'×',div:'÷',pm:'±',mp:'∓',ast:'∗',star:'⋆',bullet:'•',neq:'≠',ne:'≠',le:'≤',leq:'≤',leqslant:'≤',ge:'≥',geq:'≥',geqslant:'≥',lt:'<',gt:'>',ll:'≪',gg:'≫',
  approx:'≈',simeq:'≃',sim:'∼',cong:'≅',equiv:'≡',propto:'∝',to:'→',rightarrow:'→',longrightarrow:'→',gets:'←',leftarrow:'←',longleftarrow:'←',Rightarrow:'⇒',Longrightarrow:'⇒',implies:'⇒',
  Leftarrow:'⇐',Longleftarrow:'⇐',Leftrightarrow:'⇔',Longleftrightarrow:'⇔',iff:'⇔',leftrightarrow:'↔',rightleftharpoons:'⇌',mapsto:'↦',uparrow:'↑',downarrow:'↓',
  infty:'∞',in:'∈',notin:'∉',ni:'∋',subset:'⊂',subseteq:'⊆',supset:'⊃',supseteq:'⊇',cup:'∪',cap:'∩',setminus:'∖',emptyset:'∅',varnothing:'∅',forall:'∀',exists:'∃',nexists:'∄',
  neg:'¬',lnot:'¬',land:'∧',lor:'∨',wedge:'∧',vee:'∨',oplus:'⊕',otimes:'⊗',angle:'∠',measuredangle:'∠',triangle:'△',square:'□',Box:'□',blacksquare:'■',perp:'⊥',parallel:'∥',
  circ:'∘',degree:'°',prime:'′',ldots:'…',dots:'…',dotsc:'…',cdots:'⋯',dotsb:'⋯',vdots:'⋮',ddots:'⋱',partial:'∂',nabla:'∇',hbar:'ħ',ell:'ℓ',therefore:'∴',because:'∵',checkmark:'✓',colon:':',
  sum:'∑',prod:'∏',int:'∫',iint:'∬',oint:'∮',lbrace:'{',rbrace:'}',langle:'⟨',rangle:'⟩',vert:'|',lvert:'|',rvert:'|',Vert:'‖',lVert:'‖',rVert:'‖',mid:'|',
  lfloor:'⌊',rfloor:'⌋',lceil:'⌈',rceil:'⌉',percent:'%',
  alpha:'α',beta:'β',gamma:'γ',delta:'δ',epsilon:'ε',varepsilon:'ε',zeta:'ζ',eta:'η',theta:'θ',vartheta:'ϑ',iota:'ι',kappa:'κ',lambda:'λ',mu:'μ',nu:'ν',xi:'ξ',pi:'π',varpi:'ϖ',
  rho:'ρ',varrho:'ϱ',sigma:'σ',varsigma:'ς',tau:'τ',upsilon:'υ',phi:'φ',varphi:'φ',chi:'χ',psi:'ψ',omega:'ω',
  Gamma:'Γ',Delta:'Δ',Theta:'Θ',Lambda:'Λ',Xi:'Ξ',Pi:'Π',Sigma:'Σ',Upsilon:'Υ',Phi:'Φ',Psi:'Ψ',Omega:'Ω'};
const FN=new Set('sin cos tan tg cot ctg sec csc arcsin arccos arctan arctg arcctg sinh cosh tanh sh ch th cth ln lg log exp det dim ker arg deg gcd lcm sgn mod bmod max min lim sup inf Pr'.split(' '));
const SKIP=new Set('displaystyle textstyle scriptstyle scriptscriptstyle limits nolimits nonumber notag big Big bigg Bigg bigl bigr Bigl Bigr biggl biggr Biggl Biggr hline centering noindent'.split(' '));
const DROP1=new Set('label hspace vspace phantom hphantom vphantom color cline'.split(' '));
const TEXTCMD=new Set('text textrm textup textnormal textit mbox hbox mathrm mathit mathsf mathtt texttt mathcal mathscr mathfrak emph operatorname'.split(' '));
const BOLDCMD=new Set('textbf mathbf bf boldsymbol bm pmb'.split(' '));
const BB={R:'ℝ',N:'ℕ',Z:'ℤ',Q:'ℚ',C:'ℂ'};
const ALIGNENV=new Set('aligned align alignat alignedat gathered gather split multline eqnarray equation flalign'.split(' '));
const DELIMENV={cases:['{',''],dcases:['{',''],rcases:['','}'],pmatrix:['(',')'],bmatrix:['[',']'],Bmatrix:['{','}'],vmatrix:['|','|'],Vmatrix:['‖','‖']};
let S='',I=0,KS=false;                       /* KS: сохранять пробелы (LaTeX без $…$, вперемешку с текстом) */
const ws=()=>{while(I<S.length&&/\s/.test(S[I]))I++;};
function cmdName(){const m=/^\\([a-zA-Z]+|[\s\S])?/.exec(S.slice(I,I+40));I+=m[0].length;return m[1]||'';}
function peekName(){const j=I,n=cmdName();I=j;return n;}
function braceRaw(){ws();if(S[I]!=='{')return I<S.length?S[I++]:'';let d=0,j=I;
  for(;j<S.length;j++){if(S[j]==='\\'){j++;continue;}if(S[j]==='{')d++;else if(S[j]==='}'&&--d===0)break;}
  const t=S.slice(I+1,j);I=Math.min(j+1,S.length);return t;}
function targ(){ws();
  if(S[I]==='{'){I++;return{t:'g',c:seq(tlist(['}']).a)};}
  if(S[I]==='\\'){const n=tatom(false);return n&&typeof n==='object'&&!Array.isArray(n)?n:{t:'x',s:' '};}
  if(I<S.length){const c=S[I++];return{t:'x',s:c==='-'?'−':c};}
  return{t:'x',s:''};}
function topt(){ws();if(S[I]!=='[')return null;I++;return{t:'g',c:seq(tlist([']']).a)};}
function tdelim(){ws();if(I>=S.length)return'';
  if(S[I]==='\\'){const n=cmdName();return n==='|'?'‖':n==='{'||n==='}'?n:TX[n]||'';}
  const c=S[I++];return c==='.'?'':c==='<'?'⟨':c==='>'?'⟩':c;}
function tlist(stops,top){
  const a=[];
  const brk=n=>{if(!top||!n||n==='sp'||n.t!=='x')return;const p=a[a.length-2];   /* где можно перенести строку */
    if(RELS.has(n.s)||n.s===','||n.s===';')n.br=true;
    else if(OPS.has(n.s)&&p&&p!=='sp'&&!(p.t==='x'&&(OPS.has(p.s)||RELS.has(p.s)||p.open)))n.br=true;};
  for(;;){
    if(I>=S.length)return{a,end:'eof'};
    const c=S[I];
    if(/\s/.test(c)){I++;if(KS&&a.length&&a[a.length-1]!=='sp')a.push('sp');continue;}
    if(c==='}'){I++;if(stops.includes('}'))return{a,end:'}'};continue;}
    if(c===']'&&stops.includes(']')){I++;return{a,end:']'};}
    if(c==='&'){I++;if(stops.includes('&'))return{a,end:'&'};continue;}
    if(c==='\\'){const n=peekName();
      if(n==='\\'||n==='cr'||n==='newline'){cmdName();ws();if(S[I]==='['){const j=S.indexOf(']',I);if(j>0)I=j+1;}
        if(stops.includes('nl'))return{a,end:'nl'};a.push('sp');continue;}
      if(n==='right'&&stops.includes('right')){cmdName();return{a,end:'right'};}
      if(n==='end'&&stops.includes('end')){cmdName();braceRaw();return{a,end:'end'};}
    }
    if(c==='^'||c==='_'){I++;const arg=targ();a.push(addScript(popBase(a),c==='^'?'sup':'sub',arg));continue;}
    if(c==="'"){I++;a.push(addScript(popBase(a),'sup',{t:'x',s:'′'}));continue;}
    if(c==='('||c==='['){I++;a.push({t:'x',s:c,open:1});continue;}
    if(c===')'||c===']'){I++;const op=c===')'?'(':'[';let k=a.length-1;
      while(k>=0&&!(a[k]!=='sp'&&a[k].open&&a[k].s===op))k--;
      if(k>=0){const inner=a.splice(k);inner.shift();a.push({t:'p',l:op,r:c,c:seq(inner)});}else a.push({t:'x',s:c});
      continue;}
    const n=tatom(top);
    if(n){if(Array.isArray(n))a.push(...n);else{a.push(n);brk(n);}}
  }
}
function tatom(top){
  const c=S[I];
  if(c==='{'){I++;return{t:'g',c:seq(tlist(['}']).a)};}
  if(c==='\\')return tcmd(cmdName(),top);
  if(/\d/.test(c)){const m=/^\d+(?:[.,]\d+)?/.exec(S.slice(I,I+40));I+=m[0].length;return{t:'x',s:m[0]};}
  if(/\p{L}/u.test(c)){const m=/^\p{L}+/u.exec(S.slice(I,I+60));I+=m[0].length;return{t:'x',s:m[0]};}
  I++;
  if(c==='-')return{t:'x',s:'−'};
  if(c==='*')return{t:'x',s:'·'};
  if(c==='~')return'sp';
  if(c==='$')return null;
  return{t:'x',s:c};
}
function tcmd(n,top){
  if(!n)return null;
  if(n.length===1&&!/[a-zA-Z]/.test(n)){
    if(n===' ')return'sp';
    if(',;:>'.includes(n))return{t:'x',s:'\u2009'};
    if(n==='!')return null;
    if(n==='|')return{t:'x',s:'‖'};
    return{t:'x',s:n};}
  if(TX[n]!==undefined)return{t:'x',s:TX[n]};
  if(FN.has(n))return{t:'x',s:n==='bmod'?'mod':n,fn:1};
  if(SKIP.has(n))return null;
  if(DROP1.has(n)){braceRaw();return null;}
  if(TEXTCMD.has(n)){const t=braceRaw().replace(/\$/g,'').replace(/\\[a-zA-Z]+\s*/g,'').replace(/\\(.)/g,'$1');return{t:'x',s:t,fn:n==='operatorname'?1:0};}
  if(BOLDCMD.has(n)){const j=I,t=braceRaw();if(!/\\/.test(t))return{t:'x',s:t,b:true};I=j;return targ();}
  switch(n){
    case'quad':return['sp','sp','sp'];
    case'qquad':return['sp','sp','sp','sp','sp','sp'];
    case'frac':case'dfrac':case'tfrac':case'cfrac':{const a=targ(),b=targ();return{t:'f',n:a,d:b};}
    case'binom':case'dbinom':case'tbinom':{const a=targ(),b=targ();return{t:'p',l:'(',r:')',c:{t:'mx',rows:[[[a]],[[b]]],env:'matrix'}};}
    case'sqrt':{const k=topt();return{t:'q',c:targ(),k};}
    case'boxed':case'fbox':case'framebox':return{t:'bx',c:targ()};
    case'mathbb':case'Bbb':case'mathbbm':return{t:'x',s:[...braceRaw()].map(ch=>BB[ch]||ch).join('')};
    case'overline':case'bar':case'widebar':case'hat':case'widehat':case'tilde':case'widetilde':case'check':return{t:'ov',c:targ()};
    case'vec':case'overrightarrow':case'overleftrightarrow':return{t:'ov',c:targ(),ar:1};
    case'underline':case'dot':case'ddot':case'mathring':return targ();
    case'overset':case'stackrel':{const up=targ(),b=targ();return{t:'s',base:unwrap(b),sup:up,sub:null,lim:1};}
    case'underset':{const dn=targ(),b=targ();return{t:'s',base:unwrap(b),sup:null,sub:dn,lim:1};}
    case'xrightarrow':case'xleftarrow':{const dn=topt(),up=targ();return{t:'s',base:{t:'x',s:n==='xrightarrow'?'→':'←'},sup:up,sub:dn,lim:1};}
    case'left':{const l=tdelim(),r=tlist(['right']),rr=r.end==='right'?tdelim():'';return{t:'p',l,r:rr,c:seq(r.a)};}
    case'right':tdelim();return null;
    case'middle':return{t:'x',s:tdelim()};
    case'not':{ws();if(S[I]==='='){I++;return{t:'x',s:'≠'};}const nx=tatom(false);
      return{t:'x',s:nx&&nx.s==='∈'?'∉':nx&&nx.s==='⊂'?'⊄':'≠'};}
    case'ce':case'pu':return{t:'seq',items:parseSeq(pre(braceRaw()),0).items};   /* химия: H2SO4 -> H₂SO₄ */
    case'pmod':return{t:'p',l:'(',r:')',c:{t:'seq',items:[{t:'x',s:'mod',fn:1},targ()]}};
    case'tag':return{t:'x',s:'('+braceRaw()+')'};
    case'textcolor':case'colorbox':braceRaw();return targ();
    case'begin':{const env=braceRaw().trim().replace('*','');
      if(['array','alignat','alignedat','tabular','subarray'].includes(env))braceRaw();
      const inAl=ALIGNENV.has(env),rows=[];let row=[];
      for(;;){const r=tlist(['&','nl','end'],top&&inAl);row.push(r.a);
        if(r.end==='&')continue;
        if(!(r.end==='end'&&row.length===1&&!r.a.length))rows.push(row);   /* пустая строка после последнего \\ */
        row=[];if(r.end!=='nl')break;}
      const mx={t:'mx',rows,env},d=DELIMENV[env];
      return d?{t:'p',l:d[0],r:d[1],c:mx}:mx;}
    case'end':braceRaw();return null;
  }
  return{t:'x',s:n};                        /* неизвестная команда — показываем имя */
}
/* LaTeX-строка -> массив строк формулы (по \\ и по aligned/gathered) */
function texRows(src,ks){
  S=src;I=0;KS=!!ks;const rows=[];
  for(;;){const r=tlist(['nl'],true);rows.push(r.a);if(r.end!=='nl')break;}
  if(rows.length===1){const a=rows[0].filter(x=>x!=='sp');
    if(a.length===1&&a[0].t==='mx'&&ALIGNENV.has(a[0].env))return a[0].rows.map(r=>r.flat());}
  return rows;
}

/* ---------- расчёт размеров (box: w, a=над базовой линией, d=под) ---------- */
const unwrap=n=>(n.t==='g'||(n.t==='p'&&n.l===undefined))?n.c:n;
function textBox(t,s,pad,b){const m=met(s);return{k:'t',t,s,pad,b,w:tw(t,s,b)+pad*2,a:m.a,d:m.d};}
function spBox(s){const b=textBox(' ',s,0);b.sp=true;return b;}
function row(items,s){let w=0,a=0,d=0;for(const b of items){w+=b.w;if(b.a>a)a=b.a;if(b.d>d)d=b.d;}if(!items.length)a=Math.round(s*.5);return{k:'r',items,w,a,d};}
function fracBox(num,den,s){const axis=Math.round(s*.32),gap=2,w=Math.max(num.w,den.w)+4;
  return{k:'f',num,den,axis,gap,w,a:axis+1+gap+num.a+num.d,d:-axis+1+gap+den.a+den.d};}
function scriptBox(b,sup,sub,s){let w=b.w+1,a=b.a,d=b.d,up=0,dn=0;
  if(sup){up=Math.max(Math.round(s*.38),b.a-sup.a);a=Math.max(a,up+sup.a);}
  if(sub){dn=Math.max(Math.round(s*.28),b.d-sub.d+Math.round(s*.1));d=Math.max(d,dn+sub.d);}
  w+=Math.max(sup?sup.w:0,sub?sub.w:0);return{k:'s',b,sup,sub,up,dn,w,a,d};}
function limBox(b,sup,sub){
  if(b.k==='t'&&(b.t==='→'||b.t==='⇌')){const ay=Math.round(b.s*.3),gd=b.t==='⇌'?6:3,w=Math.max(b.w,(sup?sup.w:0)+10,(sub?sub.w:0)+10);
    return{k:'l',b,sup,sub,arrow:b.t,ay,gd,w,a:Math.max(b.a,sup?ay+2+sup.a+sup.d:0),d:Math.max(b.d,sub?sub.a+sub.d+gd-ay:0)};}
  const w=Math.max(b.w,sup?sup.w:0,sub?sub.w:0);
  return{k:'l',b,sup,sub,w,a:b.a+(sup?1+sup.a+sup.d:0),d:b.d+(sub?1+sub.a+sub.d:0)};}
function sqrtBox(c,s,ix){const rw=Math.round(s*.5),ex=ix?Math.max(0,Math.ceil(ix.w-rw*.5)):0;
  let a=c.a+3;if(ix)a=Math.max(a,ix.a+ix.d+6-c.d);
  return{k:'q',c,rw,ix,ex,w:ex+rw+c.w+3,a,d:c.d+1};}
function parenBox(c,s,l,r){const m=met(s),sc0=(c.a+c.d)/(m.a+m.d),pl=l?Math.ceil(tw(l,s))+1:0,pr=r?Math.ceil(tw(r,s))+1:0;
  return{k:'p',c,s,l,r,sc:sc0>1.2?sc0:1,pl,w:pl+pr+c.w,a:Math.max(m.a,c.a),d:Math.max(m.d,c.d)};}
function mxBox(n,s){
  const md=/^(aligned|align|alignat|alignedat|split|eqnarray|flalign)$/.test(n.env)?'al':/matrix|gather|multline|equation/.test(n.env)?'c':'l';
  const rows=n.rows.map(r=>r.map(c=>layout(Array.isArray(c)?seq(c):c,s)));
  const cw=[];for(const r of rows)r.forEach((c,j)=>{cw[j]=Math.max(cw[j]||0,c.w);});
  const rh=rows.map(r=>{let a=Math.round(s*.6),d=Math.round(s*.2);for(const c of r){a=Math.max(a,c.a);d=Math.max(d,c.d);}return{a,d};});
  const lg=3,pad=md==='al'?0:2,gap=md==='al'?0:Math.round(s*.8),Ht=rh.reduce((t,r)=>t+r.a+r.d,0)+lg*Math.max(0,rows.length-1);
  const a=Math.round(Ht/2+s*.32);
  return{k:'mx',rows,rh,cw,md,lg,pad,gap,w:cw.reduce((t,v)=>t+v,0)+gap*Math.max(0,cw.length-1)+pad*2,a,d:Ht-a};}
function layout(n,s){
  switch(n.t){
    case'x':return textBox(n.s,BIG.has(n.s)?Math.round(s*1.4):s,n.fn?1.5:RELS.has(n.s)?2:OPS.has(n.s)?1:0,n.b);
    case'seq':return row(n.items.map(it=>it==='sp'?spBox(s):layout(it,s)),s);
    case'p':return parenBox(layout(n.c,s),s,n.l===undefined?'(':n.l,n.r===undefined?')':n.r);
    case'g':return layout(n.c,s);
    case'f':{const fs=Math.max(10,Math.round(s*.85));return fracBox(layout(unwrap(n.n),fs),layout(unwrap(n.d),fs),s);}
    case'q':return sqrtBox(layout(unwrap(n.c),s),s,n.k?layout(unwrap(n.k),Math.max(8,Math.round(s*.55))):null);
    case's':{const b=layout(n.base,s),ss=Math.max(9,Math.round(s*.7)),
      sup=n.sup?layout(unwrap(n.sup),ss):null,sub=n.sub?layout(unwrap(n.sub),ss):null;
      return n.lim||(n.base.t==='x'&&LIM.has(n.base.s))?limBox(b,sup,sub):scriptBox(b,sup,sub,s);}
    case'bx':{const c=layout(n.c,s);return{k:'bx',c,w:c.w+8,a:c.a+4,d:c.d+4};}
    case'ov':{const c=layout(unwrap(n.c),s);return{k:'ov',c,ar:n.ar,w:c.w,a:c.a+(n.ar?6:3),d:c.d};}
    case'mx':return mxBox(n,s);
  }
  return textBox('',s,0);
}
function boxOf(n,s){if(n==='sp')return spBox(s);const b=layout(n,s);if(n.br)b.br=true;return b;}

/* ---------- рисование ---------- */
function draw(b,x,base){
  switch(b.k){
    case't':g.font=font(b.s,b.b);g.fillText(b.t,Math.round(x+b.pad),base);break;
    case'hr':g.fillRect(Math.round(x),base,b.w,1);break;
    case'r':for(const it of b.items){draw(it,x,base);x+=it.w;}break;
    case'f':{const y=base-b.axis;g.fillRect(Math.round(x)+1,y,Math.round(b.w)-2,1);
      draw(b.num,Math.round(x+(b.w-b.num.w)/2),y-1-b.gap-b.num.d);
      draw(b.den,Math.round(x+(b.w-b.den.w)/2),y+1+b.gap+b.den.a);break;}
    case's':draw(b.b,x,base);x+=b.b.w+1;if(b.sup)draw(b.sup,x,base-b.up);if(b.sub)draw(b.sub,x,base+b.dn);break;
    case'l':{const cx=x+b.w/2;
      if(b.arrow){const y=base-b.ay,x0=Math.round(x)+2,x1=Math.round(x+b.w)-3;
        g.fillRect(x0,y,x1-x0,1);arrowHead(x1,y,1);
        if(b.arrow==='⇌'){g.fillRect(x0,y+3,x1-x0,1);arrowHead(x0,y+3,-1);}
        if(b.sup)draw(b.sup,Math.round(cx-b.sup.w/2),y-2-b.sup.d);
        if(b.sub)draw(b.sub,Math.round(cx-b.sub.w/2),y+b.gd+b.sub.a);break;}
      draw(b.b,Math.round(cx-b.b.w/2),base);
      if(b.sup)draw(b.sup,Math.round(cx-b.sup.w/2),base-b.b.a-1-b.sup.d);
      if(b.sub)draw(b.sub,Math.round(cx-b.sub.w/2),base+b.b.d+1+b.sub.a);break;}
    case'q':{const top=base-b.c.a-2,bot=base+b.c.d,x0=Math.round(x+b.ex);
      g.fillRect(x0+b.rw,top,Math.round(b.c.w)+3,1);
      g.beginPath();g.moveTo(x0+.5,bot-5);g.lineTo(x0+b.rw*.4+.5,bot+.5);g.lineTo(x0+b.rw+.5,top+.5);g.stroke();
      if(b.ix)draw(b.ix,x0+b.rw*.5-b.ix.w,bot-6-b.ix.d);
      draw(b.c,x0+b.rw+2,base);break;}
    case'p':if(b.l)drawParen(b.l,x,base,b);draw(b.c,x+b.pl,base);if(b.r)drawParen(b.r,x+b.pl+b.c.w,base,b);break;
    case'bx':g.strokeRect(Math.round(x)+1.5,base-b.a+.5,Math.round(b.w)-3,b.a+b.d-1);draw(b.c,x+4,base);break;
    case'ov':{const y=base-b.c.a-(b.ar?3:2),x0=Math.round(x);g.fillRect(x0+1,y,Math.max(1,Math.round(b.w)-2),1);
      if(b.ar)arrowHead(x0+Math.round(b.w)-1,y,1,2.5);draw(b.c,x,base);break;}
    case'mx':{let y=base-b.a;b.rows.forEach((r,i)=>{const h=b.rh[i];let cx=x+b.pad;
      r.forEach((c,j)=>{const cw=b.cw[j],ox=b.md==='al'?(j%2?0:cw-c.w):b.md==='c'?(cw-c.w)/2:0;draw(c,cx+ox,y+h.a);cx+=cw+b.gap;});
      y+=h.a+h.d+b.lg;});break;}
  }
}
function arrowHead(x,y,dir,h=4){g.beginPath();g.moveTo(x+.5,y+.5);g.lineTo(x-dir*h+.5,y+.5-h);g.moveTo(x+.5,y+.5);g.lineTo(x-dir*h+.5,y+.5+h);g.stroke();}
function drawParen(ch,x,base,b){g.font=font(b.s);
  if(b.sc===1){g.fillText(ch,Math.round(x)+1,base);return;}
  const cy=base+(b.c.d-b.c.a)/2;g.save();g.translate(Math.round(x)+1,cy);g.scale(1,b.sc);g.fillText(ch,0,b.s*.3);g.restore();}

/* ---------- перенос строк и разбивка на страницы ---------- */
function wrap(boxes,s){
  const lines=[];let cur=[],w=0,word=[],ww=0;
  const push=()=>{while(cur.length&&cur[cur.length-1].sp)cur.pop();lines.push(row(cur,s));cur=[];w=0;};
  const flush=()=>{if(!word.length)return;if(w+ww>TW&&cur.length)push();
    if(ww>TW){for(const b of word){if(w+b.w>TW&&cur.length)push();cur.push(b);w+=b.w;}}else{cur.push(...word);w+=ww;}
    word=[];ww=0;};
  for(const b of boxes){if(b.sp){flush();if(cur.length){cur.push(b);w+=b.w;}}else{word.push(b);ww+=b.w;if(b.br)flush();}}
  flush();if(cur.length||!lines.length)push();return lines;
}
/* формула отдельной строкой: по центру; не влезает — чуть уменьшаем, потом переносим по = + − */
function mathLines(items,s){
  items=items.slice();while(items[0]==='sp')items.shift();while(items.length&&items[items.length-1]==='sp')items.pop();
  if(!items.length)return[];
  const mk=sz=>items.map(n=>boxOf(n,sz));
  for(let sz=s;sz>=Math.max(10,s-3);sz--){const bx=mk(sz);if(bx.reduce((t,b)=>t+b.w,0)<=TW){const r=row(bx,sz);r.c=1;return[r];}}
  for(let sz=s;;sz--){const bx=mk(sz);let ch=0,mx=0;
    for(const b of bx){ch+=b.w;if(b.br||b.sp){mx=Math.max(mx,ch);ch=0;}}mx=Math.max(mx,ch);
    if(mx<=TW||sz<=10)return wrap(bx,sz).map(r=>(r.c=1,r));}
}
function paginate(lines){
  const pages=[];let cur=[],y=2;
  for(const ln of lines){if(ln.gap&&!cur.length)continue;const h=ln.a+ln.d;
    if(y+h>H-1&&cur.length){pages.push(cur);cur=[];y=2;if(ln.gap)continue;}
    cur.push({ln,base:y+ln.a});y+=h+2;}
  if(cur.length)pages.push(cur);return pages;
}

/* ---------- то, что удобно набирать с обычной клавиатуры -> настоящие символы ---------- */
let pages=[],bytes=new Uint8Array(0),timer=null;
const GR={alpha:'α',beta:'β',gamma:'γ',delta:'δ',Delta:'Δ',epsilon:'ε',eta:'η',theta:'θ',lambda:'λ',mu:'μ',nu:'ν',xi:'ξ',rho:'ρ',sigma:'σ',Sigma:'Σ',tau:'τ',phi:'φ',Phi:'Φ',chi:'χ',psi:'ψ',omega:'ω',Omega:'Ω'};
const pre=t=>t.replace(/\r/g,'')
  .replace(/(^|[^\p{L}])(мм|см|дм|км|м|с)([23])(?![\p{L}\p{N}])/gu,'$1$2^$3')   /* см2 -> см², м/с2 -> м/с² */
  .replace(/sqrt/g,'√').replace(/<=>/g,'⇔').replace(/<->/g,'⇌').replace(/=>/g,'⇒').replace(/<=/g,'≤').replace(/>=/g,'≥')
  .replace(/!=/g,'≠').replace(/~=/g,'≈').replace(/\+-/g,'±').replace(/->/g,'→').replace(/\*/g,'·')
  .replace(/(^|[^\p{L}])pi(?![\p{L}])/gu,'$1π').replace(/(^|[^\p{L}])inf(?![\p{L}])/gu,'$1∞').replace(/(^|[^\p{L}])deg(C|F)?(?![\p{L}])/gu,'$1°$2')
  .replace(/(^|[^\p{L}])(alpha|beta|gamma|delta|Delta|epsilon|eta|theta|lambda|mu|nu|xi|rho|sigma|Sigma|tau|phi|Phi|chi|psi|omega|Omega)(?![\p{L}])/gu,(m,p,w)=>p+GR[w])
  .replace(/(^|[^\p{L}])sum(?![\p{L}])/gu,'$1∑').replace(/(^|[^\p{L}])prod(?![\p{L}])/gu,'$1∏').replace(/(^|[^\p{L}])int(?![\p{L}])/gu,'$1∫')
  .replace(/([A-Z][a-z]?|\))(\d+)(?![\d]*[.,]\d)/g,'$1_{$2}')        /* H2SO4 -> H₂SO₄, R1 -> R₁, (OH)2 -> (OH)₂ */
  .replace(/\^\((\d*)-\)/g,'^($1−)').replace(/\^-(?![\p{L}\p{N}(])/gu,'^−');   /* заряды ионов: длинный минус */

/* ---------- текст: markdown ChatGPT, заголовки, формулы внутри строки ---------- */
const DISP=/\\\[([\s\S]*?)\\\]|\$\$([\s\S]+?)\$\$|\\begin\{(equation|align|alignat|gather|multline|eqnarray|flalign)(\*?)\}([\s\S]*?)\\end\{\3\4\}|^[ \t]*\[[ \t]*\n([\s\S]*?)\n[ \t]*\][ \t]*$|^[ \t]*\[[ \t]+(.*\\.*?)[ \t]+\][ \t]*$/gm;
const INL=/\\\((.+?)\\\)|\$(?!\s)([^$\n]+?)\$(?!\d)/g;
function textItems(line){
  const items=[];let bold=false;
  line=line.replace(/^\s*>\s?/,'').replace(/^(\s*)[-*•]\s+/,'$1• ');
  if(/^\s*#/.test(line)){bold=true;line=line.replace(/^\s*#+\s*/,'');}
  else if(!/^\s*\*\*/.test(line)){const m=LABEL.exec(line);
    if(m){items.push({t:'x',s:m[0].trim(),b:true},'sp');line=line.slice(m[0].length).replace(/^\s+/,'');}}
  const txt=t=>t.split('**').forEach((p,k)=>{if(k)bold=!bold;if(!p)return;
    for(const n of parseSeq(pre(p),0).items){if(bold&&n!=='sp'&&n.t==='x')n.b=true;items.push(n);}});
  const tex=(t,ks)=>texRows(t,ks).forEach((r,k)=>{if(k)items.push('sp');items.push(...r);});
  if(!/\\\(|\$/.test(line)&&/\\[a-zA-Z]{2,}/.test(line)){tex(line.replace(/\*\*/g,''),true);return items;}   /* LaTeX без $…$ */
  let last=0,m;INL.lastIndex=0;
  while((m=INL.exec(line))){txt(line.slice(last,m.index));tex(m[1]??m[2]);last=INL.lastIndex;}
  txt(line.slice(last));return items;
}

/* ---------- сборка страниц в картинки и байты для стика ---------- */
function render(){
  const s=+sizeSel.value,dark=darkCb.checked,src=ta.value.replace(/\r/g,'');
  const lines=[];let blank=true;
  const add=ls=>{lines.push(...ls);if(ls.length)blank=false;};
  const gap=()=>{if(!blank){lines.push({k:'r',items:[],w:0,a:Math.round(s*.35),d:0,gap:1});blank=true;}};
  const parts=[];let last=0,m;DISP.lastIndex=0;
  while((m=DISP.exec(src))){
    if(m[6]!==undefined&&!/\\/.test(m[6]))continue;
    parts.push({t:src.slice(last,m.index)});
    parts.push({m:m[3]!==undefined?'\\begin{aligned}'+m[5].replace(/^\s*\{\d+\}/,'')+'\\end{aligned}':(m[1]??m[2]??m[6]??m[7])});
    last=DISP.lastIndex;}
  parts.push({t:src.slice(last)});
  parts.forEach((p,k)=>{
    if(p.m!==undefined){for(const r of texRows(p.m))add(mathLines(r,s));return;}
    const ls=p.t.split('\n');
    if(k>0&&!ls[0].trim())ls.shift();
    if(k<parts.length-1&&ls.length&&!ls[ls.length-1].trim())ls.pop();
    for(const raw of ls){
      if(!raw.trim()){gap();continue;}
      if(/^\s*(-{3,}|\*{3,}|_{3,})\s*$/.test(raw)){add([row([{k:'hr',w:TW,a:4,d:4}],s)]);continue;}
      add(wrap(textItems(raw).map(n=>boxOf(n,s)),s));}});
  pages=paginate(lines);
  bytes=new Uint8Array(pages.length*W*H/4);
  const cvs=pages.map((pg,i)=>{
    const c=document.createElement('canvas');c.width=W;c.height=H;g=c.getContext('2d');
    g.fillStyle=dark?'#000':'#fff';g.fillRect(0,0,W,H);
    g.fillStyle=g.strokeStyle=dark?'#fff':'#000';g.lineWidth=1;g.textBaseline='alphabetic';
    for(const {ln,base} of pg)draw(ln,ln.c?Math.round(MX+Math.max(0,(TW-ln.w)/2)):MX,base);
    const px=g.getImageData(0,0,W,H).data;let o=i*W*H/4;
    for(let p=0;p<W*H;p+=4)bytes[o++]=(Math.round(px[p*4]/85)<<6)|(Math.round(px[p*4+4]/85)<<4)|(Math.round(px[p*4+8]/85)<<2)|Math.round(px[p*4+12]/85);
    return c;});
  pagesDiv.replaceChildren(...(cvs.length?cvs.map((c,i)=>{const d=document.createElement('div');d.className='pg';d.dataset.n=(i+1)+'/'+cvs.length;d.appendChild(c);return d;}):[Object.assign(document.createElement('div'),{className:'empty',textContent:'Здесь появится то, что будет на экране'})]));
  info.textContent=pages.length?pages.length+' стр.':'пусто';
  try{localStorage.setItem('m5cfg',JSON.stringify({s,dark}));}catch(e){}
}

/* ---------- кнопки и панель символов ---------- */
ta.addEventListener('input',()=>{clearTimeout(timer);timer=setTimeout(render,200);});
sizeSel.addEventListener('change',render);darkCb.addEventListener('change',render);
function say(t,c){st.textContent=t;st.className=c||'';}
$('send').onclick=async()=>{clearTimeout(timer);render();say('Отправляю…');$('send').disabled=true;
  const fd=new FormData();fd.append('src',ta.value);fd.append('pages',new Blob([bytes]),'pages.bin');
  try{const r=await fetch('/upload',{method:'POST',body:fd});
    if(r.ok)say(pages.length?'✓ На экране '+pages.length+' стр. Листай кнопками A / B':'✓ Экран очищен','ok');else say('Ошибка '+r.status,'err');}
  catch(e){say('Нет связи со стиком. Проверь Wi-Fi «M5Stick»','err');}
  $('send').disabled=false;};
$('clear').onclick=async()=>{if(!confirm('Стереть всё со стика?'))return;ta.value='';render();
  try{await fetch('/clear',{method:'POST'});say('✓ Экран очищен','ok');}catch(e){say('Нет связи со стиком','err');}};
$('wipe').onclick=()=>{if(!ta.value||confirm('Стереть текст в поле? На стике он останется.')){ta.value='';render();ta.focus();}};
const TPL=[['a/b','()/()',1],['√','√()',2],['x²','^()',2],['x₁','_()',2],['∑','∑_()^()',3],['∫','∫_()^()',3],['lim','lim_(→)',5],['→ᵗ','->^()',4],['Задача','Дано:\n\nНайти: \nРешение:\n\nОтвет: ',6]];
const SYM='π ∞ ± ≤ ≥ ≠ ≈ → ⇌ ⇒ ⇔ ↑ ↓ · × ÷ ° ′ α β γ δ ε η θ λ μ ν ρ σ τ φ ω Δ Ω ∈ ∉ ∅ ∠ ⊥ ∥ ∀ ∃'.split(' ');
const pal=$('pal');
for(const [l,t,o] of TPL){const b=document.createElement('button');b.className='t';b.textContent=l;b.onclick=()=>ins(t,o);$('tpl').appendChild(b);}
for(const c of SYM){const b=document.createElement('button');b.textContent=c;b.onclick=()=>ins(c);pal.appendChild(b);}
function ins(t,o){const s=ta.selectionStart,e=ta.selectionEnd;ta.setRangeText(t,s,e,'end');if(o!=null)ta.selectionStart=ta.selectionEnd=s+o;ta.focus();render();}

/* ---------- при открытии: настройки и сохранённый текст со стика ---------- */
try{const c=JSON.parse(localStorage.getItem('m5cfg'));if(c){sizeSel.value=c.s;darkCb.checked=c.dark;}}catch(e){}
/* размер шрифта: кнопки вместо выпадающего списка */
const seg=$('seg');
function segSync(){for(const b of seg.children)b.classList.toggle('on',b.textContent==sizeSel.value);}
for(const o of sizeSel.options){const b=document.createElement('button');b.type='button';b.textContent=o.value;b.onclick=()=>{sizeSel.value=o.value;segSync();render();};seg.appendChild(b);}
segSync();
fetch('/src').then(r=>r.ok?r.text():'').then(t=>{ta.value=t;render();}).catch(()=>render());
</script></body></html>)rawliteral";

// ------------------------------ экран ----------------------------------
void countPages() {
  File f = LittleFS.open(PAGES_FILE, "r");
  pageCount = f ? f.size() / PAGE_BYTES : 0;
  if (f) f.close();
  if (page >= pageCount) page = 0;
}

// строка заряда батареи внизу стартового экрана
void drawBattery() {
  auto& d = M5.Display;
  int  lvl = M5.Power.getBatteryLevel();      // 0..100, отрицательное = не измеряется
  bool usb = M5.Power.isCharging() == m5::Power_Class::is_charging_t::is_charging;
  d.setFont(&fonts::Font0);
  d.setTextSize(2);
  d.fillRect(0, 106, PW, PH - 106, TFT_BLACK);
  d.setTextColor((lvl >= 0 && lvl <= 15) ? TFT_RED : TFT_GREEN, TFT_BLACK);
  d.setCursor(4, 108);
  if (lvl >= 0) d.printf("Battery: %d%%%s", lvl, usb ? " USB" : "");
  else          d.print("Battery: ?");
  lastInfoDraw = millis();
}

// страниц нет — показываем, как подключиться, и заряд батареи
void showInfo() {
  auto& d = M5.Display;
  d.fillScreen(TFT_BLACK);
  d.setFont(&fonts::Font0);
  d.setTextSize(2);
  d.setTextColor(nickCol, TFT_BLACK);
  d.setCursor(4, 6);   d.print(NICK);
  d.setTextColor(TFT_WHITE, TFT_BLACK);
  d.setCursor(4, 32);  d.printf("Wi-Fi: %s", AP_SSID);
  d.setCursor(4, 56);  d.printf("Pass:  %s", AP_PASS ? AP_PASS : "-");
  d.setCursor(4, 80);  d.print("http://" + WiFi.softAPIP().toString());
  drawBattery();
}

// номер страницы в правом нижнем углу, исчезает через секунду
void showHud() {
  if (pageCount == 0) return;
  auto& d = M5.Display;
  char buf[16];
  snprintf(buf, sizeof(buf), "%d/%d", page + 1, pageCount);
  d.setFont(&fonts::Font0);
  d.setTextSize(1);
  int w = 6 * strlen(buf) + 6, x = PW - 4 - w, y = PH - 14;
  d.fillRoundRect(x, y, w, 12, 3, TFT_BLACK);
  d.drawRoundRect(x, y, w, 12, 3, nickCol);
  d.setTextColor(nickCol, TFT_BLACK);
  d.setCursor(x + 3, y + 2);
  d.print(buf);
  hudUntil = millis() + 1200;
}

// листание: dir = +1 вниз (дальше), -1 вверх (назад); на краях останавливаемся
void flipPage(int dir) {
  if (pageCount == 0) return;
  int np = page + dir;
  if (np >= 0 && np < pageCount) { page = np; showPage(); }
  showHud();
}

// ------------------------------ экран вкл/выкл --------------------------
void screenWake() {                           // включить подсветку и отсчитать таймер заново
  lastActivity = millis();
  if (screenOn) return;
  M5.Display.setBrightness(BRIGHTNESS);
  screenOn = true;
}

void screenSleep() {                          // погасить подсветку (Wi-Fi и сервер продолжают работать)
  if (!screenOn) return;
  M5.Display.setBrightness(0);
  screenOn = false;
}

void powerOff() {                             // выключить стик (от батареи); на USB просто гаснет экран
  screenSleep();
  digitalWrite(4, LOW);                       // отпускаем удержание питания
  delay(500);
}

// рисуем страницу: 2 бита на точку -> 4 уровня серого, строка за строкой
void showPage() {
  if (pageCount == 0) { showInfo(); return; }
  File f = LittleFS.open(PAGES_FILE, "r");
  if (!f) { pageCount = 0; showInfo(); return; }
  f.seek((uint32_t)page * PAGE_BYTES);
  size_t n = f.read(pageBuf, PAGE_BYTES);
  f.close();
  if (n < (size_t)PAGE_BYTES) memset(pageBuf + n, 0, PAGE_BYTES - n);

  auto& d = M5.Display;
  d.startWrite();
  for (int y = 0; y < PH; y++) {
    const uint8_t* src = pageBuf + y * (PW / 4);
    for (int x = 0; x < PW; x++)
      rowBuf[x] = gray[(src[x >> 2] >> (6 - 2 * (x & 3))) & 3];
    d.pushImage(0, y, PW, 1, rowBuf);
  }
  if (pageCount > 1) {                        // полоса прокрутки у правого края
    int barH = max(6, PH / pageCount);
    int barY = (PH - barH) * page / (pageCount - 1);
    d.fillRect(PW - 2, barY, 2, barH, TFT_DARKGREY);
  }
  d.endWrite();
}

// ------------------------------ web-сервер -----------------------------
void handleRoot() {
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "text/html; charset=utf-8", PAGE);
}

void handleSrc() {                            // исходный текст для поля ввода
  server.sendHeader("Cache-Control", "no-store");
  File f = LittleFS.open(TEXT_FILE, "r");
  if (!f) { server.send(200, "text/plain; charset=utf-8", ""); return; }
  server.streamFile(f, "text/plain; charset=utf-8");
  f.close();
}

// приём файла страниц кусками прямо во flash
void handleUploadData() {
  HTTPUpload& up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    upFile = LittleFS.open("/pages.tmp", "w");
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (upFile) upFile.write(up.buf, up.currentSize);
  } else if (up.status == UPLOAD_FILE_END) {
    if (upFile) upFile.close();
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    if (upFile) upFile.close();
    LittleFS.remove("/pages.tmp");
  }
}

// вызывается, когда вся форма принята: сохраняем текст, подменяем страницы
void handleUploadDone() {
  if (!LittleFS.exists("/pages.tmp")) {       // загрузка оборвалась — старые страницы не трогаем
    server.send(500, "text/plain", "upload failed");
    return;
  }
  File f = LittleFS.open(TEXT_FILE, "w");
  if (f) { f.print(server.arg("src")); f.close(); }
  LittleFS.remove(PAGES_FILE);
  LittleFS.rename("/pages.tmp", PAGES_FILE);
  page = 0;
  countPages();
  screenWake();
  showPage();
  server.send(200, "text/plain", "ok");
}

void handleClear() {
  LittleFS.remove(PAGES_FILE);
  LittleFS.remove(TEXT_FILE);
  pageCount = 0; page = 0;
  screenWake();
  showInfo();
  server.send(200, "text/plain", "ok");
}

// captive portal: проверки телефона «есть ли интернет» ведём на нашу страницу
void handleNotFound() {
  server.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/", true);
  server.send(302, "text/plain", "");
}

// ------------------------------ setup / loop ---------------------------
void setup() {
  pinMode(4, OUTPUT);
  digitalWrite(4, HIGH);                      // Plus2: удерживаем питание при работе от батареи
  pinMode(37, INPUT); pinMode(39, INPUT); pinMode(35, INPUT);   // кнопки A, B, питание

  auto cfg = M5.config();
  M5.begin(cfg);

  auto& d = M5.Display;
  d.setRotation(1);                           // альбомная 240x135 (3 — перевернуть)
  for (int i = 0; i < 4; i++) gray[i] = d.color565(i * 85, i * 85, i * 85);
  nickCol = d.color565(NICK_RGB[0], NICK_RGB[1], NICK_RGB[2]);
  d.setBrightness(BRIGHTNESS);

  if (!LittleFS.begin(true)) Serial.println("LittleFS: ошибка монтирования");
  countPages();

  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  dns.start(53, "*", WiFi.softAPIP());

  server.on("/",       HTTP_GET,  handleRoot);
  server.on("/src",    HTTP_GET,  handleSrc);
  server.on("/upload", HTTP_POST, handleUploadDone, handleUploadData);
  server.on("/clear",  HTTP_POST, handleClear);
  server.onNotFound(handleNotFound);
  server.begin();

  Serial.printf("v1.5: AP %s поднята, адрес http://%s\n", AP_SSID, WiFi.softAPIP().toString().c_str());
  lastActivity = millis();
  showPage();
  showHud();
}

void loop() {
  M5.update();
  dns.processNextRequest();
  server.handleClient();

  btnRead(btnA); btnRead(btnB); btnRead(btnPwr);
  static uint32_t nextRepeat = 0;
  static bool pwrReleasedOnce = false;        // защита: выключение только после того, как кнопку питания хоть раз отпустили
  if (!btnPwr.state) pwrReleasedOnce = true;

  bool a = btnTake(btnA), b = btnTake(btnB), p = btnTake(btnPwr);
  if (a || b || p) {
    Serial.printf("Кнопка %s, страница %d/%d\n", a ? "A" : b ? "B" : "PWR", page + 1, pageCount);
    nextRepeat = millis() + 600;              // автоповтор начнётся, если держать дольше 0,6 с
    if (!screenOn) {                          // экран был погашен: первое нажатие только будит его
      screenWake();
      showPage();
      showHud();
    } else {
      lastActivity = millis();
      if (pageCount == 0) drawBattery();      // на стартовом экране кнопки просто обновляют заряд
      else if (a) flipPage(+1);               // A (большая) — вниз
      else if (b) flipPage(SIDE_B_IS_UP ? -1 : +1);
      else        flipPage(SIDE_B_IS_UP ? +1 : -1);
    }
  } else if (screenOn && pageCount > 0 && (btnA.state || btnB.state)
             && (int32_t)(millis() - nextRepeat) >= 0) {   // удержание A/B — листаем сами
    nextRepeat = millis() + 300;
    lastActivity = millis();
    flipPage(btnA.state ? +1 : (SIDE_B_IS_UP ? -1 : +1));
  }

  if (hudUntil && (int32_t)(millis() - hudUntil) >= 0) {   // убираем номер страницы из угла
    hudUntil = 0;
    if (screenOn && pageCount > 0) showPage();
  }

  if (pwrReleasedOnce && btnPwr.state && millis() - btnPwr.tPress > 2000) powerOff();   // удержание питания 2 с

  if (screenOn && SCREEN_TIMEOUT_MS && millis() - lastActivity > SCREEN_TIMEOUT_MS) screenSleep();

  // на стартовом экране раз в 10 с обновляем процент заряда
  if (screenOn && pageCount == 0 && millis() - lastInfoDraw > 10000) drawBattery();

  delay(5);
}