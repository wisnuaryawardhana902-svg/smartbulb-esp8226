/*
  SmartBulb ESP8266  (NodeMCU / Wemos D1 mini)
  ------------------------------------------------
  Fitur : ON/OFF (relay), kecerahan (PWM), warna RGB, timer mati otomatis,
          simpan status & WiFi ke EEPROM, mode setup WiFi (Access Point),
          web kontrol bawaan + REST API untuk aplikasi Android.

  Board : "NodeMCU 1.0 (ESP-12E Module)" atau "LOLIN(WEMOS) D1 R2 & mini"
  Library: semua bawaan paket ESP8266 (tidak perlu install library tambahan).

  Pin default (ubah di bagian KONFIGURASI kalau perlu):
    D1 (GPIO5)  -> IN modul relay (untuk lampu AC 220V)
    D2 (GPIO4)  -> LED tunggal / MOSFET lampu LED 12V (kecerahan)
    D5 (GPIO14) -> MOSFET kanal Merah  (LED strip RGB)
    D6 (GPIO12) -> MOSFET kanal Hijau
    D7 (GPIO13) -> MOSFET kanal Biru

  API (semua GET, balasan JSON):
    /api/state                         -> status lampu
    /api/set?power=1&bri=80&r=255&g=180&b=90&timer=900
                                       -> ubah status (parameter boleh sebagian)
                                          timer dalam detik, 0 = matikan timer
    /api/wifi?ssid=NamaWiFi&pass=xxxx  -> simpan WiFi lalu restart
    /api/info                          -> info perangkat
*/

#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <ESP8266mDNS.h>
#include <EEPROM.h>

// ===================== KONFIGURASI =====================
// WiFi awal (boleh dikosongkan; nanti bisa diisi lewat aplikasi)
const char* DEFAULT_SSID = "";
const char* DEFAULT_PASS = "";

const char* AP_SSID   = "SmartBulb-Setup";   // WiFi yang dibuat lampu saat mode setup
const char* AP_PASS   = "12345678";          // minimal 8 karakter
const char* HOSTNAME  = "smartbulb";         // http://smartbulb.local (laptop)

const int  PIN_RELAY  = D1;
const bool RELAY_ACTIVE_LOW = true;          // kebanyakan modul relay aktif LOW
const int  PIN_MONO   = D2;                  // LED tunggal / MOSFET putih
const int  PIN_R      = D5;
const int  PIN_G      = D6;
const int  PIN_B      = D7;
const bool USE_RGB    = true;                // false kalau tidak pakai LED RGB
// =======================================================

ESP8266WebServer server(80);

struct Config {
  uint32_t magic;
  char ssid[33];
  char pass[65];
  uint8_t power, bri, r, g, b;
};
const uint32_t MAGIC = 0x5B0B1E02;
Config cfg;

unsigned long timerEnd = 0;     // millis() saat lampu harus mati, 0 = tidak aktif
unsigned long saveAt   = 0;     // simpan ke EEPROM ditunda agar flash awet
bool apMode = false;

const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="id">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no">
<meta name="theme-color" content="#f5f1ea">
<title>SmartBulb</title>
<style>
:root{--bg:#f5f1ea;--ink:#2b2622;--mut:#8f867c;--line:#e6dfd4;--card:#fffdf9;--lamp:255,180,90;--ok:#2fa56a;--bad:#d9534f}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
html,body{margin:0;background:var(--bg);color:var(--ink);font-family:ui-rounded,"SF Pro Rounded","Nunito","Segoe UI",Roboto,system-ui,sans-serif}
body{min-height:100vh;background:radial-gradient(120% 60% at 50% 18%,rgba(var(--lamp),var(--glow,0)) 0%,rgba(var(--lamp),0) 70%),var(--bg);transition:background .4s}
.wrap{max-width:420px;margin:0 auto;padding:20px 20px 36px}
header{display:flex;align-items:center;justify-content:space-between}
.brand{font-size:22px;font-weight:800;letter-spacing:-.4px}
.brand small{display:block;font-size:12px;font-weight:500;color:var(--mut);letter-spacing:0}
.pill{display:flex;align-items:center;gap:6px;background:var(--card);border:1px solid var(--line);padding:6px 12px;border-radius:999px;font-size:12px;color:var(--mut)}
.dot{width:8px;height:8px;border-radius:50%;background:var(--bad)}
.dot.on{background:var(--ok)}
.conn{display:flex;gap:8px;margin-top:16px}
.conn input{flex:1;min-width:0;padding:12px 16px;border-radius:999px;border:1px solid var(--line);background:var(--card);font:inherit;font-size:15px;color:var(--ink)}
.conn button{padding:0 18px;border-radius:999px;border:none;background:var(--ink);color:#fff;font:inherit;font-weight:700;font-size:14px;cursor:pointer}
.dialBox{position:relative;width:min(300px,82vw);aspect-ratio:1;margin:26px auto 6px;touch-action:none}
.dialBox svg{width:100%;height:100%;display:block;cursor:pointer}
#track{stroke:var(--line)}
#prog{transition:stroke .3s}
#thumb{fill:#fff;stroke:var(--ink);stroke-width:3}
#bulb{position:absolute;left:50%;top:50%;width:46%;height:46%;transform:translate(-50%,-50%);border-radius:50%;border:none;cursor:pointer;background:var(--card);box-shadow:0 10px 30px rgba(60,40,20,.12),inset 0 0 0 1px var(--line);display:flex;flex-direction:column;align-items:center;justify-content:center;gap:2px;font:inherit;color:var(--ink);transition:background .3s,box-shadow .3s}
#bulb.lit{background:rgb(var(--lamp));box-shadow:0 0 50px 8px rgba(var(--lamp),.55)}
#bulb .pct{font-size:34px;font-weight:800;letter-spacing:-1px;line-height:1}
#bulb .pw{font-size:11px;font-weight:700;letter-spacing:1.5px;opacity:.7}
.hint{text-align:center;font-size:12px;color:var(--mut);margin-bottom:22px}
h3{font-size:13px;font-weight:700;color:var(--mut);text-transform:uppercase;letter-spacing:1.2px;margin:22px 4px 10px;display:flex;justify-content:space-between}
h3 span{text-transform:none;letter-spacing:0;font-weight:600;color:var(--ink)}
.chips{display:flex;gap:12px;overflow-x:auto;padding:4px 4px 8px;scrollbar-width:none}
.chips::-webkit-scrollbar{display:none}
.chip{flex:0 0 52px;height:52px;border-radius:18px;border:3px solid var(--bg);box-shadow:0 0 0 1px var(--line);cursor:pointer;position:relative}
.chip.sel{box-shadow:0 0 0 2px var(--ink)}
.chip.pick{background:conic-gradient(#f44,#fd3,#5e5,#3cf,#55f,#e4e,#f44);overflow:hidden}
.chip.pick input{position:absolute;inset:0;opacity:0;width:100%;height:100%;cursor:pointer}
.seg{display:flex;background:var(--card);border:1px solid var(--line);border-radius:999px;padding:4px}
.seg button{flex:1;padding:10px 0;border:none;background:none;border-radius:999px;font:inherit;font-size:14px;font-weight:600;color:var(--mut);cursor:pointer}
.seg button.sel{background:var(--ink);color:#fff}
details{margin-top:22px;background:var(--card);border:1px solid var(--line);border-radius:22px;padding:14px 18px}
summary{cursor:pointer;font-size:14px;font-weight:700;list-style:none;display:flex;justify-content:space-between}
summary::after{content:"+";color:var(--mut);font-size:18px;line-height:1}
details[open] summary::after{content:"−"}
details input{width:100%;margin-top:10px;padding:12px 14px;border-radius:14px;border:1px solid var(--line);background:var(--bg);font:inherit;font-size:15px;color:var(--ink)}
details .go{width:100%;margin-top:12px;padding:12px;border-radius:14px;border:none;background:var(--ink);color:#fff;font:inherit;font-weight:700;font-size:15px;cursor:pointer}
.note{font-size:12px;color:var(--mut);line-height:1.5;margin-top:10px}
.hide{display:none!important}
#toast{position:fixed;left:50%;bottom:24px;transform:translate(-50%,20px);background:var(--ink);color:#fff;padding:11px 18px;border-radius:999px;font-size:14px;font-weight:600;opacity:0;transition:.25s;pointer-events:none;white-space:nowrap}
#toast.show{opacity:1;transform:translate(-50%,0)}
</style>
</head>
<body>
<div class="wrap">
  <header>
    <div class="brand">SmartBulb<small id="sub">Lampu pintar ESP8266</small></div>
    <div class="pill"><span class="dot" id="dot"></span><span id="stTxt">Offline</span></div>
  </header>

  <div class="conn" id="ipCard">
    <input id="ip" placeholder="IP lampu, mis. 192.168.1.50" inputmode="decimal" autocomplete="off">
    <button id="ipSave">Sambung</button>
  </div>

  <div class="dialBox" id="dialBox">
    <svg viewBox="0 0 260 260" id="dial" role="slider" aria-label="Kecerahan" aria-valuemin="1" aria-valuemax="100" tabindex="0">
      <circle id="track" cx="130" cy="130" r="112" fill="none" stroke-width="16" stroke-linecap="round" transform="rotate(135 130 130)"/>
      <circle id="prog" cx="130" cy="130" r="112" fill="none" stroke-width="16" stroke-linecap="round" transform="rotate(135 130 130)"/>
      <circle id="thumb" r="11"/>
    </svg>
    <button id="bulb" aria-label="Nyalakan / matikan"><span class="pct" id="briVal">80%</span><span class="pw" id="pwrTxt">MATI</span></button>
  </div>
  <div class="hint">Putar lingkaran untuk kecerahan · ketuk tengah untuk ON/OFF</div>

  <h3>Warna</h3>
  <div class="chips" id="sw"></div>

  <h3>Timer <span id="tmrVal">tidak aktif</span></h3>
  <div class="seg" id="tmr">
    <button data-m="0">Off</button>
    <button data-m="15">15m</button>
    <button data-m="30">30m</button>
    <button data-m="60">1 jam</button>
  </div>

  <details>
    <summary>WiFi lampu</summary>
    <input id="ssid" placeholder="Nama WiFi (SSID)" autocomplete="off">
    <input id="pass" placeholder="Password WiFi" type="password" autocomplete="off">
    <button class="go" id="wifiSave">Simpan &amp; restart lampu</button>
    <div class="note">Mode setup: sambungkan HP ke WiFi <b>SmartBulb-Setup</b> (pw 12345678), IP lampu <b>192.168.4.1</b>. Setelah disimpan, IP baru muncul di Serial Monitor.</div>
  </details>
</div>
<div id="toast"></div>

<script>
(function(){
  var served = location.protocol === 'http:' || location.protocol === 'https:';
  var $ = function(id){return document.getElementById(id)};
  var base = '';
  var st = {power:0, bri:80, r:255, g:180, b:90, timer:0};
  var busy = false, briTimer = null, dragging = false;
  var R = 112, C = 2*Math.PI*R, ARC = C*0.75;

  var COLORS = [
    ['Hangat',255,180,90],['Putih',255,255,255],['Dingin',200,225,255],['Merah',255,40,40],
    ['Oranye',255,110,0],['Kuning',255,210,0],['Hijau',40,220,90],['Tosca',0,200,190],
    ['Biru',40,90,255],['Ungu',150,60,255],['Pink',255,80,170]
  ];

  function store(k,v){try{ if(v===undefined) return localStorage.getItem(k); localStorage.setItem(k,v);}catch(e){return null}}
  function toast(m){var t=$('toast');t.textContent=m;t.classList.add('show');clearTimeout(t._h);t._h=setTimeout(function(){t.classList.remove('show')},2200)}
  function setBase(ip){ ip=(ip||'').trim().replace(/^https?:\/\//,'').replace(/\/+$/,''); base = ip ? 'http://'+ip : ''; }

  if (served) $('ipCard').classList.add('hide');
  else { var saved = store('bulbIp'); if (saved){ $('ip').value=saved; setBase(saved);} }

  function api(path){
    if (!served && !base) return Promise.reject(new Error('IP belum diisi'));
    var ctl = ('AbortController' in window) ? new AbortController() : null;
    var to = setTimeout(function(){ if(ctl) ctl.abort(); }, 4000);
    return fetch(base + path, ctl ? {signal:ctl.signal, cache:'no-store'} : {cache:'no-store'})
      .then(function(r){ clearTimeout(to); if(!r.ok) throw new Error('HTTP '+r.status); return r.json(); })
      .catch(function(e){ clearTimeout(to); throw e; });
  }

  function setOnline(v){
    $('dot').classList.toggle('on', v);
    $('stTxt').textContent = v ? 'Online' : 'Offline';
    $('sub').textContent = v ? (served ? location.host : base.replace('http://','')) : 'Lampu pintar ESP8266';
  }

  function render(){
    var on = !!st.power, k = st.bri/100, root = document.documentElement.style;
    root.setProperty('--lamp', st.r+','+st.g+','+st.b);
    root.setProperty('--glow', on ? (0.15 + 0.4*k).toFixed(2) : 0);
    $('track').setAttribute('stroke-dasharray', ARC+' '+C);
    $('prog').setAttribute('stroke-dasharray', (ARC*k)+' '+C);
    $('prog').setAttribute('stroke', on ? 'rgb('+st.r+','+st.g+','+st.b+')' : '#c9c0b4');
    var a = (135 + 270*k) * Math.PI/180;
    $('thumb').setAttribute('cx', 130 + R*Math.cos(a));
    $('thumb').setAttribute('cy', 130 + R*Math.sin(a));
    $('dial').setAttribute('aria-valuenow', st.bri);
    $('bulb').classList.toggle('lit', on);
    var lum = 0.299*st.r + 0.587*st.g + 0.114*st.b;
    $('bulb').style.color = (on && lum < 140) ? '#fff' : '';
    $('briVal').textContent = st.bri + '%';
    $('pwrTxt').textContent = on ? 'MENYALA' : 'MATI';
    var chips = $('sw').querySelectorAll('.chip[data-i]');
    for (var i=0;i<chips.length;i++){ var c=COLORS[+chips[i].dataset.i]; chips[i].classList.toggle('sel', c[1]==st.r&&c[2]==st.g&&c[3]==st.b); }
    var tb = $('tmr').querySelectorAll('button'), m = Math.ceil(st.timer/60);
    var selM = 0;
    if (st.timer) { selM = +tb[tb.length-1].dataset.m; for (var q=1;q<tb.length;q++){ if (m <= +tb[q].dataset.m){ selM = +tb[q].dataset.m; break; } } }
    for (var j=0;j<tb.length;j++) tb[j].classList.toggle('sel', +tb[j].dataset.m === selM);
    $('tmrVal').textContent = st.timer ? ('mati dalam ' + (m>=1 ? m+' menit' : st.timer+' detik')) : 'tidak aktif';
  }

  function apply(j){
    if (!j) return;
    ['power','bri','r','g','b','timer'].forEach(function(k){ if (j[k]!==undefined && !(dragging && k==='bri')) st[k]=+j[k]; });
    render();
  }
  function send(p){
    var q = Object.keys(p).map(function(k){return k+'='+encodeURIComponent(p[k])}).join('&');
    return api('/api/set?'+q).then(function(j){ setOnline(true); apply(j); })
      .catch(function(e){ setOnline(false); toast('Gagal kirim: '+e.message); });
  }
  function poll(){
    if (busy || dragging) return;
    if (!served && !base) { setOnline(false); return; }
    busy = true;
    api('/api/state').then(function(j){ setOnline(true); apply(j); })
      .catch(function(){ setOnline(false); }).then(function(){ busy=false; });
  }

  // Power
  $('bulb').onclick = function(e){ e.stopPropagation(); st.power = st.power?0:1; render(); send({power:st.power}); };

  // Dial kecerahan
  function setBri(v){
    v = Math.max(1, Math.min(100, Math.round(v)));
    if (v === st.bri && st.power) return;
    st.bri = v; st.power = 1; render();
    clearTimeout(briTimer);
    briTimer = setTimeout(function(){ send({bri:st.bri, power:1}); }, 120);
  }
  function fromPointer(e){
    var r = $('dial').getBoundingClientRect();
    var x = (e.clientX - r.left) * 260 / r.width - 130, y = (e.clientY - r.top) * 260 / r.height - 130;
    if (Math.sqrt(x*x+y*y) < 60 && !dragging) return false;   // area tengah = tombol
    var a = Math.atan2(y, x) * 180 / Math.PI;
    var rel = (a - 135 + 720) % 360;
    if (rel > 270) rel = rel > 315 ? 0 : 270;
    setBri(rel / 270 * 100);
    return true;
  }
  var dial = $('dial');
  dial.addEventListener('pointerdown', function(e){ if (fromPointer(e)) { dragging = true; try{dial.setPointerCapture(e.pointerId)}catch(_){} } });
  dial.addEventListener('pointermove', function(e){ if (dragging) fromPointer(e); });
  ['pointerup','pointercancel'].forEach(function(n){ dial.addEventListener(n, function(){ dragging = false; }); });
  dial.addEventListener('keydown', function(e){
    if (e.key==='ArrowRight'||e.key==='ArrowUp'){ setBri(st.bri+5); e.preventDefault(); }
    if (e.key==='ArrowLeft'||e.key==='ArrowDown'){ setBri(st.bri-5); e.preventDefault(); }
  });

  // Warna
  var sw = $('sw');
  COLORS.forEach(function(c,i){
    var b = document.createElement('button');
    b.className='chip'; b.dataset.i=i; b.title=c[0]; b.setAttribute('aria-label',c[0]);
    b.style.background='rgb('+c[1]+','+c[2]+','+c[3]+')';
    b.onclick=function(){ st.r=c[1]; st.g=c[2]; st.b=c[3]; st.power=1; render(); send({r:c[1],g:c[2],b:c[3],power:1}); };
    sw.appendChild(b);
  });
  var pk = document.createElement('label'); pk.className='chip pick'; pk.title='Warna bebas';
  var inp = document.createElement('input'); inp.type='color'; inp.value='#ffb45a';
  inp.onchange = function(){ var h=this.value, r=parseInt(h.substr(1,2),16), g=parseInt(h.substr(3,2),16), b=parseInt(h.substr(5,2),16);
    st.r=r; st.g=g; st.b=b; st.power=1; render(); send({r:r,g:g,b:b,power:1}); };
  pk.appendChild(inp); sw.appendChild(pk);

  // Timer
  var tb = $('tmr').querySelectorAll('button');
  for (var i=0;i<tb.length;i++) tb[i].onclick = function(){ var m=+this.dataset.m; send({timer:m*60}); toast(m ? 'Lampu mati dalam '+m+' menit' : 'Timer dimatikan'); };

  // IP
  $('ipSave').onclick = function(){
    var v = $('ip').value.trim();
    if (!v) { toast('Isi IP lampu dulu'); return; }
    store('bulbIp', v); setBase(v); toast('Menyambung ke '+v+'…'); poll();
  };

  // WiFi
  $('wifiSave').onclick = function(){
    var s=$('ssid').value.trim(), p=$('pass').value;
    if (!s) { toast('Isi nama WiFi'); return; }
    api('/api/wifi?ssid='+encodeURIComponent(s)+'&pass='+encodeURIComponent(p))
      .then(function(){ toast('Tersimpan, lampu restart…'); })
      .catch(function(e){ toast('Gagal: '+e.message); });
  };

  render(); poll(); setInterval(poll, 3000);
})();
</script>
</body>
</html>
)rawliteral";

// ---------- EEPROM ----------
void loadConfig() {
  EEPROM.begin(sizeof(Config));
  EEPROM.get(0, cfg);
  if (cfg.magic != MAGIC) {
    memset(&cfg, 0, sizeof(cfg));
    cfg.magic = MAGIC;
    strncpy(cfg.ssid, DEFAULT_SSID, sizeof(cfg.ssid) - 1);
    strncpy(cfg.pass, DEFAULT_PASS, sizeof(cfg.pass) - 1);
    cfg.power = 0; cfg.bri = 80; cfg.r = 255; cfg.g = 180; cfg.b = 90;
    EEPROM.put(0, cfg);
    EEPROM.commit();
  }
  cfg.ssid[sizeof(cfg.ssid) - 1] = 0;
  cfg.pass[sizeof(cfg.pass) - 1] = 0;
  if (cfg.bri < 1 || cfg.bri > 100) cfg.bri = 80;
}

void saveConfigNow() {
  EEPROM.put(0, cfg);
  EEPROM.commit();
  saveAt = 0;
}

void saveConfigLater() { saveAt = millis() + 3000; if (saveAt == 0) saveAt = 1; }

// ---------- Output lampu ----------
int duty(uint8_t c) {   // 0..255 * kecerahan% -> 0..1023
  return (long)c * cfg.bri * 1023L / (255L * 100L);
}

void applyOutput() {
  bool on = cfg.power;
  digitalWrite(PIN_RELAY, (on ^ RELAY_ACTIVE_LOW) ? HIGH : LOW);
  analogWrite(PIN_MONO, on ? duty(255) : 0);
  if (USE_RGB) {
    analogWrite(PIN_R, on ? duty(cfg.r) : 0);
    analogWrite(PIN_G, on ? duty(cfg.g) : 0);
    analogWrite(PIN_B, on ? duty(cfg.b) : 0);
  }
}

// ---------- HTTP helpers ----------
void cors() {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.sendHeader("Cache-Control", "no-store");
}

long timerLeft() {
  if (!timerEnd) return 0;
  long left = (long)(timerEnd - millis()) / 1000;
  return left > 0 ? left : 0;
}

String stateJson() {
  String s = "{\"power\":"; s += cfg.power;
  s += ",\"bri\":";   s += cfg.bri;
  s += ",\"r\":";     s += cfg.r;
  s += ",\"g\":";     s += cfg.g;
  s += ",\"b\":";     s += cfg.b;
  s += ",\"timer\":"; s += timerLeft();
  s += ",\"ap\":";    s += apMode ? 1 : 0;
  s += "}";
  return s;
}

int argClamp(const char* name, int lo, int hi) {
  long v = server.arg(name).toInt();
  if (v < lo) v = lo;
  if (v > hi) v = hi;
  return (int)v;
}

// ---------- Handlers ----------
void handleRoot() {
  cors();
  server.send_P(200, "text/html", INDEX_HTML);
}

void handleState() {
  cors();
  server.send(200, "application/json", stateJson());
}

void handleSet() {
  if (server.hasArg("power")) cfg.power = argClamp("power", 0, 1);
  if (server.hasArg("bri"))   cfg.bri   = argClamp("bri", 1, 100);
  if (server.hasArg("r"))     cfg.r     = argClamp("r", 0, 255);
  if (server.hasArg("g"))     cfg.g     = argClamp("g", 0, 255);
  if (server.hasArg("b"))     cfg.b     = argClamp("b", 0, 255);
  if (server.hasArg("timer")) {
    long sec = server.arg("timer").toInt();
    if (sec <= 0) timerEnd = 0;
    else {
      if (sec > 86400) sec = 86400;
      timerEnd = millis() + (unsigned long)sec * 1000UL;
      if (timerEnd == 0) timerEnd = 1;
    }
  }
  if (server.hasArg("power") && !cfg.power) timerEnd = 0;  // dimatikan manual -> timer batal
  applyOutput();
  saveConfigLater();
  cors();
  server.send(200, "application/json", stateJson());
}

void handleWifi() {
  String ssid = server.arg("ssid");
  String pass = server.arg("pass");
  cors();
  if (ssid.length() == 0 || ssid.length() > 32 || pass.length() > 64) {
    server.send(400, "application/json", "{\"ok\":0,\"err\":\"ssid/pass tidak valid\"}");
    return;
  }
  memset(cfg.ssid, 0, sizeof(cfg.ssid));
  memset(cfg.pass, 0, sizeof(cfg.pass));
  ssid.toCharArray(cfg.ssid, sizeof(cfg.ssid));
  pass.toCharArray(cfg.pass, sizeof(cfg.pass));
  saveConfigNow();
  server.send(200, "application/json", "{\"ok\":1}");
  delay(500);
  ESP.restart();
}

void handleInfo() {
  String s = "{\"name\":\"SmartBulb\",\"ip\":\"";
  s += apMode ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
  s += "\",\"ssid\":\""; s += apMode ? AP_SSID : WiFi.SSID();
  s += "\",\"rssi\":";   s += apMode ? 0 : WiFi.RSSI();
  s += ",\"uptime\":";   s += millis() / 1000;
  s += "}";
  cors();
  server.send(200, "application/json", s);
}

void handleNotFound() {
  cors();
  if (server.method() == HTTP_OPTIONS) { server.send(204); return; }
  server.send(404, "application/json", "{\"err\":\"not found\"}");
}

// ---------- WiFi ----------
bool connectWifi() {
  if (strlen(cfg.ssid) == 0) return false;
  WiFi.mode(WIFI_STA);
  WiFi.hostname(HOSTNAME);
  WiFi.begin(cfg.ssid, cfg.pass);
  Serial.printf("Menghubungkan ke WiFi \"%s\"", cfg.ssid);
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) {
    delay(400);
    Serial.print(".");
  }
  Serial.println();
  return WiFi.status() == WL_CONNECTED;
}

void startAP() {
  apMode = true;
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  Serial.println("=== MODE SETUP ===");
  Serial.printf("Sambungkan HP ke WiFi \"%s\" (password %s)\n", AP_SSID, AP_PASS);
  Serial.print("Lalu buka / isi IP di aplikasi: ");
  Serial.println(WiFi.softAPIP());
}

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n\nSmartBulb ESP8266");

  pinMode(PIN_RELAY, OUTPUT);
  pinMode(PIN_MONO, OUTPUT);
  if (USE_RGB) { pinMode(PIN_R, OUTPUT); pinMode(PIN_G, OUTPUT); pinMode(PIN_B, OUTPUT); }
  analogWriteRange(1023);
  analogWriteFreq(1000);

  loadConfig();
  applyOutput();                       // kembalikan status terakhir

  if (connectWifi()) {
    Serial.print("Terhubung! IP lampu: ");
    Serial.println(WiFi.localIP());
    if (MDNS.begin(HOSTNAME)) MDNS.addService("http", "tcp", 80);
  } else {
    startAP();
  }

  server.on("/", handleRoot);
  server.on("/api/state", handleState);
  server.on("/api/set", handleSet);
  server.on("/api/wifi", handleWifi);
  server.on("/api/info", handleInfo);
  server.onNotFound(handleNotFound);
  server.begin();
  Serial.println("Web server siap.");
}

void loop() {
  server.handleClient();
  if (!apMode) MDNS.update();

  if (timerEnd && (long)(millis() - timerEnd) >= 0) {   // timer habis
    timerEnd = 0;
    cfg.power = 0;
    applyOutput();
    saveConfigLater();
    Serial.println("Timer habis, lampu dimatikan.");
  }

  if (saveAt && (long)(millis() - saveAt) >= 0) saveConfigNow();

  // Kalau WiFi putus lama, ESP8266 akan menyambung ulang otomatis.
}
