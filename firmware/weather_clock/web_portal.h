#pragma once
// ============ Web 控制页与 API 路由 ============
// 响应统一走 sendResult/ArduinoJson；换网与扫描均为异步接口，前端轮询 /api/status
#include <ArduinoJson.h>
#include "app_state.h"
#include "config_store.h"
#include "net_service.h"
#include "display_panel.h"

const char INDEX_HTML[] PROGMEM = R"rawliteral(<!DOCTYPE html><html><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>旅行天气时钟</title><style>
body{background:#101828;color:#e8eef7;font-family:system-ui;max-width:480px;margin:0 auto;padding:16px}
h1{font-size:20px}h2{font-size:15px;color:#8fb8e8;margin:18px 0 8px}
.card{background:#1b2536;border-radius:12px;padding:12px;margin:8px 0}
.grid{display:grid;grid-template-columns:1fr 1fr;gap:8px}
.k{color:#7fa0c4;font-size:12px}.v{font-size:16px;font-weight:600}
input{background:#0d1420;color:#e8eef7;border:1px solid #33415e;border-radius:8px;padding:8px;width:100%;box-sizing:border-box;margin:4px 0}
button{background:#2d7dd2;color:#fff;border:0;border-radius:8px;padding:8px 14px;margin:4px 2px;font-size:14px;cursor:pointer}
button.gray{background:#3a4a63}button.orange{background:#c25e1e}
button.active{background:#2d7dd2;box-shadow:0 0 0 2px #7cc4ff}
.row{display:flex;gap:6px;align-items:center}#br{flex:1}
small{color:#5e7397}
</style></head><body>
<h1>⏰ 旅行天气时钟</h1>
<div class="card"><div class="grid">
<div><div class="k">城市</div><div class="v" id="city">-</div></div>
<div><div class="k">天气</div><div class="v" id="weather">-</div></div>
<div><div class="k">信号</div><div class="v" id="rssi">-</div></div>
<div><div class="k">内存</div><div class="v" id="heap">-</div></div>
<div><div class="k">运行</div><div class="v" id="up">-</div></div>
<div><div class="k">IP</div><div class="v" id="ip">-</div></div>
<div><div class="k">室内</div><div class="v" id="in">-</div></div>
<div><div class="k">光照</div><div class="v" id="lux">-</div></div>
</div><small id="mode"></small></div>

<h2>城市设置</h2>
<div class="card">
<input id="cityIn" placeholder="天气城市（地级市，如 湘潭）">
<input id="dispIn" placeholder="显示位置（可含区县，如 湘潭市雨湖区）">
<button onclick="setCity()">保存城市</button>
<button class="orange" onclick="locate()">自动定位</button>
<small>免费天气接口只支持地级市；想要区县级显示请手填"显示位置"，自动定位返回市级</small></div>

<h2>背光亮度</h2>
<div class="card"><div class="row"><input type="range" id="br" min="5" max="100">
<span id="brv"></span><button onclick="setBright()">应用</button></div></div>

<h2>场景预览</h2>
<div class="card">
<button class="gray sc-btn" data-sc="0" onclick="setScene(0)">晴</button>
<button class="gray sc-btn" data-sc="1" onclick="setScene(1)">多云</button>
<button class="gray sc-btn" data-sc="2" onclick="setScene(2)">阴</button>
<button class="gray sc-btn" data-sc="3" onclick="setScene(3)">雨</button>
<button class="gray sc-btn" data-sc="4" onclick="setScene(4)">雪</button>
<button class="gray sc-btn" data-sc="5" onclick="setScene(5)">夜</button>
<button class="gray sc-btn" data-sc="6" onclick="setScene(6)">雷雨</button>
<button class="gray sc-btn" data-sc="7" onclick="setScene(7)">雾霾</button>
<button class="orange sc-btn" data-sc="auto" onclick="setScene('auto')">恢复自动</button>
<small>手动预览某场景用于演示；恢复自动后随真实天气与昼夜联动</small></div>

<h2>WiFi 配置（换环境用）</h2>
<div class="card">
<button class="gray" onclick="scan()">扫描周边WiFi</button>
<select id="ssidSel" style="width:100%"><option value="">— 点上方扫描后在此选择 —</option></select>
<input id="ssid" placeholder="WiFi名称（也可手动输入）">
<input id="pass" type="password" placeholder="WiFi密码">
<button id="wifiBtn" onclick="setWifi()">连接并保存</button>
<div id="wifiResult" role="status"></div>
<small>连接在后台进行；失败会保留原WiFi配置，结果见状态栏</small></div>

<h2>其他</h2>
<div class="card"><button class="gray" onclick="portal()">进入配网模式(断开WiFi开热点)</button>
<button class="gray" onclick="reboot()">重启设备</button></div>

<script>
const $=id=>document.getElementById(id);
let dirty={city:0,disp:0,br:0};   // 用户已编辑未保存的字段：3s 轮询不得覆盖
async function st(){try{const r=await fetch('/api/status');const d=await r.json();
$('city').textContent=d.city||'-';$('weather').textContent=d.temp===-99?(d.wxErr||'--'):d.weather+' '+d.temp+'℃';
$('rssi').textContent=d.rssi+'dBm';$('heap').textContent=d.heap+'K';$('up').textContent=d.up;
$('ip').textContent=d.ip;
if(!dirty.br&&document.activeElement!==$('br')){$('br').value=d.bright;$('brv').textContent=d.bright+'%'}
$('in').textContent=d.inTemp>-99?(d.inTemp+'℃ / '+d.inRh+'%'):'--';
$('lux').textContent=d.lux>=0?d.lux+' lx':'--';
if(!dirty.city&&document.activeElement!==$('cityIn'))$('cityIn').value=d.city||'';
if(!dirty.disp&&document.activeElement!==$('dispIn'))$('dispIn').value=d.disp||'';
let m=d.mode=='ap'?'● 配网模式（无网络）':(d.online?'● 在线':'● 离线');
if(d.netMsg)m+=' | '+d.netMsg;$('mode').textContent=m;
document.querySelectorAll('.sc-btn').forEach(b=>{
  const target=d.sceneAuto?'auto':String(d.scene);
  b.classList.toggle('active',b.dataset.sc===target);
});}catch(e){}}
async function post(u,d){const r=await fetch(u,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(d)});return r.json()}
async function setCity(){const r=await post('/api/city',{city:$('cityIn').value,disp:$('dispIn').value});
if(r.ok){dirty.city=0;dirty.disp=0}alert(r.ok?(r.msg||'已保存，正在刷新天气'):'失败: '+(r.msg||''));st()}
async function locate(){const r=await post('/api/locate',{});alert(r.ok?'已发起定位，城市更新后自动刷新':(r.msg||'定位失败'));st()}
async function setBright(){$('brv').textContent=$('br').value+'%';const r=await post('/api/bright',{v:$('br').value});if(r.ok)dirty.br=0;else alert(r.msg||'保存失败')}
async function setScene(v){const r=await post('/api/scene',{v:v});if(!r.ok)alert(r.msg||'设置失败');else st()}
async function setWifi(){
 const ssid=$('ssid').value.trim(), out=$('wifiResult');
 if(!ssid)return alert('请输入WiFi名称');
 $('wifiBtn').disabled=true;
 out.textContent='正在连接 '+ssid+'…';
 try{
  const r=await post('/api/wifi',{ssid,pass:$('pass').value});
  if(!r.ok){out.textContent=r.msg||'请求失败';return}
  await watchWifi(ssid,out);
 }catch(e){out.textContent='无法确认换网结果，请查看设备屏幕'}
 finally{$('wifiBtn').disabled=false}
}
async function watchWifi(ssid,out){
 const until=Date.now()+35000;
 while(Date.now()<until){
  const ctl=new AbortController(), timeout=setTimeout(()=>ctl.abort(),2000);
  try{
   const d=await(await fetch('/api/status',{cache:'no-store',signal:ctl.signal})).json();
   if(d.wifiOpSsid===ssid){
    if(d.wifiOp==='ok'||d.wifiOp==='unsaved'){
     out.textContent='已连接 '+ssid+'，IP '+d.ip+(d.wifiOp==='ok'?'，已保存':'，凭据保存失败，重启后需重新配置');
     return;
    }
    if(d.wifiOp==='fail'){out.textContent=d.netMsg||'连接失败，请重试';return}
   }
  }catch(e){}finally{clearTimeout(timeout)}
  await new Promise(resolve=>setTimeout(resolve,750));
 }
 out.textContent='未收到换网结果，请查看设备屏幕上的 IP';
}
async function scan(){const r=await fetch('/api/scan');const d=await r.json();
const sel=$('ssidSel');sel.textContent='';
if(d.scanning){const o=document.createElement('option');o.textContent=d.msg||'扫描中...';sel.appendChild(o);setTimeout(scan,1000);return}
const list=d.list||[];
const head=document.createElement('option');head.value='';head.textContent='— 共 '+list.length+' 个，点选 —';sel.appendChild(head);
list.forEach(s=>{const o=document.createElement('option');o.value=s.s;o.textContent=s.s+' ('+s.q+'dBm)';sel.appendChild(o)})}
async function portal(){if(!confirm('将断开当前WiFi并开启配网热点，继续？'))return;
try{await post('/api/portal',{})}catch(e){}
alert('已进入配网模式：手机连接热点 WeatherClock-XXXX（密码 12345678）后访问 http://192.168.4.1')}
async function reboot(){if(confirm('重启设备？')){await post('/api/reboot',{})}}
$('br').addEventListener('input',()=>{dirty.br=1;$('brv').textContent=$('br').value+'%'});
$('br').addEventListener('change',()=>setBright());
$('cityIn').addEventListener('input',()=>{dirty.city=1});
$('dispIn').addEventListener('input',()=>{dirty.disp=1});
$('ssidSel').addEventListener('change',()=>{$('ssid').value=$('ssidSel').value});
st();setInterval(st,3000);
</script></body></html>)rawliteral";

// 统一 JSON 响应：动态值经 ArduinoJson 转义（不用默认参数，避开 Arduino 原型生成问题）
inline void sendResult(int code, bool ok, const char* msg, const char* ip, const char* city) {
  JsonDocument doc;
  doc["ok"] = ok ? 1 : 0;
  if (msg)  doc["msg"] = msg;
  if (ip)   doc["ip"] = ip;
  if (city) doc["city"] = city;
  String out; serializeJson(doc, out);
  server.send(code, "application/json", out);
}

const char* wifiPhaseStr() {   // 连接状态机现状；配网模式由 mode 字段表达，不遮蔽真实状态
  switch (net.phase) {
    case WifiPhase::ONLINE:     return "online";
    case WifiPhase::CONNECTING: return "connecting";
    case WifiPhase::SCANNING:   return "scanning";
    default:                    return "offline";
  }
}

const char* wifiOpStr() {      // 网页换网操作凭据：none/switching/ok/unsaved/fail
  switch (net.op) {
    case WifiOp::SWITCHING: return "switching";
    case WifiOp::OK:        return "ok";
    case WifiOp::UNSAVED:   return "unsaved";
    case WifiOp::FAIL:      return "fail";
    default:                return "none";
  }
}

const char* wxPhaseStr() {
  switch (wx.phase) {
    case WeatherPhase::FETCHING: return "fetching";
    case WeatherPhase::OK:       return "ok";
    case WeatherPhase::FAILED:   return "failed";
    default:                     return "empty";
  }
}

void setupServerRoutes() {
  server.on("/", HTTP_GET, [] { server.send(200, "text/html", INDEX_HTML); });

  server.on("/api/status", HTTP_GET, [] {
    JsonDocument doc;
    doc["mode"]   = net.portal ? "ap" : "sta";
    doc["online"] = (net.phase == WifiPhase::ONLINE && !net.portal);
    doc["wifiPhase"] = wifiPhaseStr();
    doc["wifiOp"]    = wifiOpStr();
    doc["wifiOpSsid"] = net.opSsid;
    doc["locating"] = net.locating;
    doc["wxPhase"] = wxPhaseStr();
    doc["wxErr"] = wx.err;
    doc["netMsg"] = net.msg;
    doc["city"]   = cfg.city;
    doc["disp"]   = cfg.disp;
    doc["weather"] = wx.hasData ? wx.text : "--";
    doc["temp"]   = wx.hasData ? wx.temp : -99;
    doc["bright"] = cfg.bright;
    doc["scene"]  = activeSceneId();
    doc["sceneAuto"] = (sceneOverride < 0);
    // 传感器：失败用哨兵值（-99 / -1），前端据此显示 "--"
    doc["inTemp"] = sen.shtOk ? roundf(sen.tempC * 10) / 10.0f : -99;
    doc["inRh"]   = sen.shtOk ? (int)roundf(sen.rh) : -1;
    doc["lux"]    = sen.bhOk ? (int)roundf(sen.lux) : -1;
    doc["sensorOk"] = (sen.shtOk && sen.bhOk);
    doc["rssi"]   = WiFi.RSSI();
    // 配网成功到关热点之间（portalExitPending）：STA 已拿到 IP，前端要显示的是它，
    // 而不是 192.168.4.1（否则"已连接"弹窗给出的是热点地址）
    bool staUp = (WiFi.status() == WL_CONNECTED);
    doc["ip"]     = net.portal ? (staUp ? WiFi.localIP().toString() : WiFi.softAPIP().toString())
                               : (net.phase == WifiPhase::ONLINE ? WiFi.localIP().toString() : "-");
    doc["heap"]   = ESP.getFreeHeap() / 1024;
    uint32_t up = millis() / 1000;
    char ub[12];
    snprintf(ub, sizeof(ub), "%02lu:%02lu:%02lu",
             (unsigned long)(up / 3600), (unsigned long)((up / 60) % 60), (unsigned long)(up % 60));
    doc["up"] = ub;
    if (wx.hasData && wx.lastFetchT) {
      struct tm ft; localtime_r(&wx.lastFetchT, &ft);
      char fb[8]; strftime(fb, sizeof(fb), "%H:%M", &ft);
      doc["lastUp"] = fb;
    } else doc["lastUp"] = "--";
    String out; serializeJson(doc, out);
    server.send(200, "application/json", out);
  });

  server.on("/api/city", HTTP_POST, [] {
    String c = server.arg("city"), d2 = server.arg("disp");
    c.trim(); d2.trim();
    // 按码点校验，不按字节（"7 个汉字"=21 字节，旧的 >20 会误拒 7 字地级市/自治州）；
    // 同时卡字节上限：7 个 4 字节字符=28 字节 > CFG_CITY_LEN-1，snprintf 会截出半个字符
    int cn = utf8Chars(c.c_str());
    if (cn < 1 || cn > 7 || c.length() >= CFG_CITY_LEN) {
      sendResult(400, false, "天气城市为1-7个汉字(地级市)", nullptr, nullptr); return;
    }
    // 显示名同样按码点截断到 7 字：右面板 116px 只放得下 7 个汉字，超长会溢出屏幕
    char dt[CFG_DISP_LEN];
    utf8Trunc(dt, sizeof(dt), d2.length() ? d2.c_str() : c.c_str(), 7);
    bool saved = setWeatherCity(c.c_str(), dt);
    bool accepted = requestWeatherFetch(cfg.city, cfg.disp);
    if (saved && accepted) sendResult(200, true, nullptr, nullptr, nullptr);
    else if (saved && !netJobQ) sendResult(200, true, "城市已保存，天气任务不可用，请重启", nullptr, nullptr);
    else if (saved) sendResult(200, true, "城市已生效，刷新稍后自动执行（任务忙）", nullptr, nullptr);
    else sendResult(200, true, "城市已生效但NVS保存失败，重启后会丢失", nullptr, nullptr);
  });

  server.on("/api/bright", HTTP_POST, [] {
    int v = server.arg("v").toInt();
    if (v < 0 || v > 100) { sendResult(400, false, "0-100", nullptr, nullptr); return; }
    cfg.bright = v;
    applyBrightness();
    if (!saveConfig(cfg)) { sendResult(200, false, "亮度已生效但NVS保存失败，重启后会丢失", nullptr, nullptr); return; }
    sendResult(200, true, nullptr, nullptr, nullptr);
  });

  // 异步换网：候选凭据进状态机先验证，成功才写 NVS；前端轮询 /api/status 看结果
  server.on("/api/wifi", HTTP_POST, [] {
    String s = server.arg("ssid"), p = server.arg("pass");
    s.trim();
    if (!s.length() || s.length() > 32) { sendResult(400, false, "WiFi名称不合法", nullptr, nullptr); return; }
    // 连点会打断在途连接（WiFi.disconnect + 重扫），必须互斥
    if (connBusy() || portalExitPending()) { sendResult(409, false, "正在切换网络，请稍候", nullptr, nullptr); return; }
    connStart(s.c_str(), p.c_str(), 15000, net.portal, true);
    sendResult(200, true, "正在后台连接，请留意状态栏结果", nullptr, nullptr);
    Serial.printf("WiFi切换请求: %s\n", s.c_str());
  });

  // 非阻塞扫描：第一次触发，之后轮询收结果。STA 模式也放行——"搬到新环境看看
  // 周围有哪些网"正是主用例，旧的直接返回空列表会让用户以为设备坏了；
  // 但连接/退配网进行中必须拒绝，否则两方会抢同一份 WiFi.scanComplete 结果
  server.on("/api/scan", HTTP_GET, [] {
    JsonDocument doc;
    JsonArray arr = doc["list"].to<JsonArray>();
    bool scanning;
    if (connBusy() || portalExitPending()) {
      scanning = true;
      doc["msg"] = "正在切换网络，请稍候";
    } else {
      scanning = scanCollect(arr, 15);
    }
    doc["scanning"] = scanning;
    String out; serializeJson(doc, out);
    server.send(200, "application/json", out);
  });

  // 异步定位：后台任务跑，结果由主循环落盘后自动出现在 /api/status
  server.on("/api/locate", HTTP_POST, [] {
    if (net.phase != WifiPhase::ONLINE || net.portal) { sendResult(400, false, "无网络，先连接WiFi", nullptr, nullptr); return; }
    if (!netJobQ) { sendResult(503, false, "定位任务不可用，请重启", nullptr, nullptr); return; }
    static uint32_t lastLocateMs = 0;               // 高德免费档限流保护：60s 最小间隔
    if (net.locating || (lastLocateMs && millis() - lastLocateMs < 60000)) {
      sendResult(429, false, "定位过于频繁，请一分钟后再试", nullptr, nullptr); return;
    }
    if (!netRequestJob(NetJob::LOCATE, "", "")) {   // 受理必须确认：忙时不消费限流窗口
      sendResult(429, false, "任务忙，请稍后再试", nullptr, nullptr); return;
    }
    net.locating = true;
    lastLocateMs = millis();                        // 实际受理后才计时
    sendResult(200, true, "定位中，成功后城市自动更新", nullptr, nullptr);
  });

  // 场景预览（演示用）：v=0晴 1多云 2阴 3雨 4雪 5夜 6雷雨 7雾霾；v=auto 恢复自动联动
  server.on("/api/scene", HTTP_POST, [] {
    String v = server.arg("v"); v.trim();
    if (v == "auto" || !v.length()) {
      sceneOverride = -1;
    } else {
      if (v.length() != 1 || v[0] < '0' || v[0] > '7') {
        sendResult(400, false, "取值 0-7 或 auto", nullptr, nullptr); return;
      }
      sceneOverride = v[0] - '0';
    }
    updateScene(true);
    sendResult(200, true, nullptr, nullptr, nullptr);
  });

  server.on("/api/portal", HTTP_POST, [] {
    // 先回包再切模式：热点一起来当前连接就断了，前端 await 会以为请求失败
    sendResult(200, true, nullptr, nullptr, nullptr);
    delay(200);
    startPortal();
  });

  server.on("/api/reboot", HTTP_POST, [] {
    sendResult(200, true, nullptr, nullptr, nullptr);
    delay(300);
    ESP.restart();
  });

  server.onNotFound([] {
    if (net.portal) {
      server.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/", true);
      server.send(302, "text/plain", "");
    } else server.send(404, "text/plain", "not found");
  });
}
