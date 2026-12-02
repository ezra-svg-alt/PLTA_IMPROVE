#include "web_ui.h"
#include "dsp_engine.h"
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>

static LiquidCrystal_I2C* s_lcd = nullptr;
static WebServer s_server(80);

static const IPAddress AP_IP(192, 168, 4, 1);
static const IPAddress AP_GW(192, 168, 4, 1);
static const IPAddress AP_SN(255, 255, 255, 0);

// ============================================================================
// ANTARMUKA LCD KARAKTER I2C 16x2 TANPA FLICKER
// ============================================================================
void initUI(LiquidCrystal_I2C& lcdRef) {
  s_lcd = &lcdRef;
  s_lcd->init();
  s_lcd->backlight();
  showLCDMessage("PLTA DUAL-INA219", "Init Sensors...");
}

void showLCDMessage(const char* line0, const char* line1) {
  if (!s_lcd) return;
  char buf0[17], buf1[17];
  snprintf(buf0, sizeof(buf0), "%-16.16s", line0);
  snprintf(buf1, sizeof(buf1), "%-16.16s", line1);
  s_lcd->setCursor(0, 0); s_lcd->print(buf0);
  s_lcd->setCursor(0, 1); s_lcd->print(buf1);
}

void updateLCDFlickerFree(const SystemTelemetry& t, uint8_t page) {
  if (!s_lcd) return;
  char line0[17], line1[17];

  if (t.diag == DIAG_SENSOR_ERROR) {
    snprintf(line0, sizeof(line0), "ERR: INA219 I2C ");
    snprintf(line1, sizeof(line1), "Cek 0x40 & 0x41 ");
  } else if (page == 0) {
    snprintf(line0, sizeof(line0), "Vg:%4.2fV Pi:%4.0fmW", t.vGen, t.pIn);
    snprintf(line1, sizeof(line1), "Vo:%4.2fV Po:%4.0fmW", t.vOut, t.pOut);
  } else {
    snprintf(line0, sizeof(line0), "Eff:%4.1f%% Ls:%3.0fmW", t.etaConv, t.pLoss);
    if (t.diag == DIAG_NORMAL) {
      snprintf(line1, sizeof(line1), "OK Iin:%4.1f Io:%3.0f", t.iInClean, t.iOut);
    } else if (t.diag == DIAG_CONVERTER_DROPOUT) {
      snprintf(line1, sizeof(line1), "WARN: CONV DROP ");
    } else {
      snprintf(line1, sizeof(line1), "WARN: IMP COLLAP");
    }
  }

  s_lcd->setCursor(0, 0); s_lcd->print(line0);
  s_lcd->setCursor(0, 1); s_lcd->print(line1);
}

// ============================================================================
// HALAMAN WEB DASHBOARD (DISIMPAN DI FLASH PROGMEM)
// ============================================================================
static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="id">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>PLTA Pico-Hydro Dual-Channel Monitor</title>
<style>
  :root{--bg:#0d0f12;--card:#161a20;--bdr:#262c36;--acc:#ff6b00;--txt:#f1f5f9;--sub:#94a3b8;--ok:#10b981;--warn:#ef4444;}
  *{box-sizing:border-box;font-family:system-ui,-apple-system,sans-serif;margin:0;padding:0}
  body{background:var(--bg);color:var(--txt);padding:16px;max-width:960px;margin:auto}
  header{display:flex;justify-content:space-between;align-items:center;border-bottom:1px solid var(--bdr);padding-bottom:12px;margin-bottom:16px;flex-wrap:wrap;gap:8px}
  h1{font-size:1.15rem;color:var(--acc)}
  .badge{padding:5px 12px;border-radius:999px;font-size:.78rem;font-weight:700;background:#1e293b}
  .ok{background:rgba(16,185,129,.18);color:var(--ok);border:1px solid var(--ok)}
  .warn{background:rgba(239,68,68,.18);color:var(--warn);border:1px solid var(--warn)}
  .grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:12px;margin-bottom:16px}
  .card{background:var(--card);border:1px solid var(--bdr);border-radius:10px;padding:14px}
  .lbl{font-size:.75rem;color:var(--sub);text-transform:uppercase;letter-spacing:.5px}
  .val{font-size:1.55rem;font-weight:700;margin:6px 0;color:#fff}
  .sub{font-size:.78rem;color:var(--sub)}
  .ctrl{display:flex;gap:8px;flex-wrap:wrap;align-items:center;background:var(--card);border:1px solid var(--bdr);padding:12px;border-radius:10px}
  input{background:#0d0f12;border:1px solid var(--bdr);color:#fff;padding:6px 8px;border-radius:6px;width:82px}
  button,a.btn{background:var(--acc);color:#fff;border:none;padding:8px 14px;border-radius:6px;font-weight:600;font-size:.82rem;cursor:pointer;text-decoration:none}
  button.sec{background:#262c36}
</style>
</head>
<body>
<header>
  <div>
    <h1>PLTA PICO-HYDRO DUAL-CHANNEL MONITOR</h1>
    <div class="sub">INA219-A (0x40) &amp; INA219-B (0x41) | Adaptive Quiescent &amp; EMA</div>
  </div>
  <div id="diagBadge" class="badge ok">SISTEM NORMAL</div>
</header>

<div class="grid">
  <div class="card">
    <div class="lbl">Kanal A: Generator (Input)</div>
    <div class="val" id="vGen">0.00 V</div>
    <div class="sub">I_bersih: <b id="iIn">0.00</b> mA | I_q: <span id="iOff">0.0</span> mA</div>
    <div class="sub">Daya P_in: <b id="pIn">0.0</b> mW</div>
  </div>
  <div class="card">
    <div class="lbl">Kanal B: Step-Up (Output)</div>
    <div class="val" id="vOut">0.00 V</div>
    <div class="sub">I_beban: <b id="iOut">0.00</b> mA</div>
    <div class="sub">Daya P_out: <b id="pOut">0.0</b> mW</div>
  </div>
  <div class="card">
    <div class="lbl">Efisiensi Konverter (&eta;_conv)</div>
    <div class="val" id="etaConv">0.0 %</div>
    <div class="sub">Rugi P_loss: <b id="pLoss">0.0</b> mW</div>
    <div class="sub">&eta;_turbin: <span id="etaTurb">0.0</span>% | &eta;_tot: <span id="etaTot">0.0</span>%</div>
  </div>
  <div class="card">
    <div class="lbl">Sinkronisasi &amp; Ketahanan</div>
    <div class="val" id="skewUs">0 &mu;s</div>
    <div class="sub">Deadband 3&sigma;: <span id="db3s">0.24</span> mA</div>
    <div class="sub">Uptime: <span id="up">0</span> dtk | I2C Err: <span id="err">0</span></div>
  </div>
</div>

<div class="ctrl">
  <span class="sub">Q (L/mnt):</span><input type="number" step="0.1" id="inQ" value="6.5">
  <span class="sub">Head (m):</span><input type="number" step="0.05" id="inH" value="1.20">
  <button class="sec" onclick="setHyd()">Simpan Hidrolik</button>
  <button class="sec" onclick="calZero()">Kalibrasi 3&sigma;</button>
  <a class="btn" href="/export.csv">Unduh Log CSV (10 Mnt)</a>
</div>

<script>
async function poll(){
  try{
    const r = await fetch('/api/data');
    const d = await r.json();
    document.getElementById('vGen').textContent = d.vGen.toFixed(2)+' V';
    document.getElementById('iIn').textContent  = d.iInClean.toFixed(2);
    document.getElementById('iOff').textContent = d.iOffset.toFixed(2);
    document.getElementById('pIn').textContent  = d.pIn.toFixed(1);
    document.getElementById('vOut').textContent = d.vOut.toFixed(2)+' V';
    document.getElementById('iOut').textContent = d.iOut.toFixed(2);
    document.getElementById('pOut').textContent = d.pOut.toFixed(1);
    document.getElementById('etaConv').textContent = d.etaConv.toFixed(1)+' %';
    document.getElementById('pLoss').textContent   = d.pLoss.toFixed(1);
    document.getElementById('etaTurb').textContent = d.etaTurbin.toFixed(1);
    document.getElementById('etaTot').textContent  = d.etaTotal.toFixed(1);
    document.getElementById('skewUs').textContent  = d.skewUs+' \u00B5s';
    document.getElementById('db3s').textContent    = d.db3s.toFixed(2);
    document.getElementById('up').textContent      = d.uptime;
    document.getElementById('err').textContent     = d.inaErr;
    const b = document.getElementById('diagBadge');
    b.textContent = d.diagText;
    b.className = 'badge ' + (d.diag === 0 ? 'ok' : 'warn');
  }catch(e){}
}
async function calZero(){
  await fetch('/api/calibrate',{method:'POST'});
  alert('Kalibrasi derau 3*sigma dimulai pada ESP32.');
}
async function setHyd(){
  const q = document.getElementById('inQ').value;
  const h = document.getElementById('inH').value;
  await fetch(`/api/hydraulic?q=${q}&h=${h}`,{method:'POST'});
}
setInterval(poll, 500);
poll();
</script>
</body>
</html>
)rawliteral";

// ============================================================================
// HANDLER ENDPOINT REST API & TASK FREERTOS CORE 0
// ============================================================================
static void handleRoot() {
  s_server.send_P(200, "text/html", INDEX_HTML);
}

static void handleApiData() {
  SystemTelemetry snap;
  if (xSemaphoreTake(xDataMutex, pdMS_TO_TICKS(30)) == pdTRUE) {
    snap = g_tel;
    xSemaphoreGive(xDataMutex);
  }
  char json[512];
  snprintf(json, sizeof(json),
    "{\"vGen\":%.3f,\"iInRaw\":%.2f,\"iOffset\":%.2f,\"iInClean\":%.2f,\"pIn\":%.2f,"
    "\"vOut\":%.3f,\"iOut\":%.2f,\"pOut\":%.2f,\"pHid\":%.2f,\"pLoss\":%.2f,"
    "\"etaTurbin\":%.2f,\"etaConv\":%.2f,\"etaTotal\":%.2f,"
    "\"skewUs\":%lu,\"inaErr\":%lu,\"uptime\":%lu,\"db3s\":%.3f,"
    "\"diag\":%u,\"diagText\":\"%s\"}",
    snap.vGen, snap.iInRaw, snap.iOffset, snap.iInClean, snap.pIn,
    snap.vOut, snap.iOut, snap.pOut, snap.pHid, snap.pLoss,
    snap.etaTurbin, snap.etaConv, snap.etaTotal,
    (unsigned long)snap.skewUs, (unsigned long)snap.inaErrCount,
    (unsigned long)snap.uptimeSec, snap.deadband3Sigma,
    (unsigned int)snap.diag, diagToString(snap.diag)
  );
  s_server.send(200, "application/json", json);
}

static void handleApiCalibrate() {
  g_triggerCalibrate = true;
  s_server.send(200, "application/json", "{\"status\":\"ok\"}");
}

static void handleApiHydraulic() {
  if (s_server.hasArg("q") && s_server.hasArg("h")) {
    float q = s_server.arg("q").toFloat();
    float h = s_server.arg("h").toFloat();
    if (xSemaphoreTake(xDataMutex, pdMS_TO_TICKS(30)) == pdTRUE) {
      if (q > 0.0f) g_tel.flowLpm = q;
      if (h > 0.0f) g_tel.headM = h;
      saveCalibrationNVS();
      xSemaphoreGive(xDataMutex);
    }
  }
  s_server.send(200, "application/json", "{\"status\":\"saved\"}");
}

static void handleExportCSV() {
  s_server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  s_server.send(200, "text/csv", "");
  s_server.sendContent("time_ms,V_gen_V,I_in_clean_mA,P_in_mW,V_out_V,I_out_mA,P_out_mW,eta_conv_pct,P_loss_mW,diag_code\n");

  if (xSemaphoreTake(xDataMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    uint16_t count = getLogCount();
    char row[128];
    LogEntry e;
    for (uint16_t i = 0; i < count; i++) {
      if (getLogEntryAt(i, e)) {
        snprintf(row, sizeof(row), "%lu,%.3f,%.2f,%.2f,%.3f,%.2f,%.2f,%.2f,%.2f,%u\n",
                 (unsigned long)e.timeMs, e.vGen, e.iInClean, e.pIn,
                 e.vOut, e.iOut, e.pOut, e.etaConv, e.pLoss, e.diag);
        s_server.sendContent(row);
      }
    }
    xSemaphoreGive(xDataMutex);
  }
  s_server.sendContent("");
}

void webServerTask(void* pvParameters) {
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(AP_IP, AP_GW, AP_SN);
  WiFi.softAP(AP_SSID, AP_PASS);
  MDNS.begin("plta-monitor");

  s_server.on("/", HTTP_GET, handleRoot);
  s_server.on("/api/data", HTTP_GET, handleApiData);
  s_server.on("/api/calibrate", HTTP_POST, handleApiCalibrate);
  s_server.on("/api/hydraulic", HTTP_POST, handleApiHydraulic);
  s_server.on("/export.csv", HTTP_GET, handleExportCSV);
  s_server.begin();

  for (;;) {
    s_server.handleClient();
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}