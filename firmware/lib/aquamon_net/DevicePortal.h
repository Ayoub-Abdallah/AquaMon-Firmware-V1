// On-device web portal for AquaMon edge controllers.
//
// The controller serves its own password-protected page (HTTP Basic Auth) the moment it has
// power + WiFi, so an AquaMon technician or manager on the same network can, at the device:
//   • read the CONTROLLER ID (auto-generated, unique per chip) needed to claim it for a
//     client's tank in AquaMon,
//   • watch the live sensor status (level, distance, freshness),
//   • RUN THE PUMP on/off directly (POST /api/pump, same static credentials),
//   • check connectivity, pump mode/thresholds and the offline buffer.
//
// The HTML polls `/api/status` every ~2.5 s; both endpoints are auth-gated. Opened from disk
// (file://) the page falls back to interactive mock data so the design can be previewed.
// Portable across ESP32 / ESP8266.
#pragma once

#if defined(ESP32)
#include <WebServer.h>
#include <WiFi.h>
using AquaWebServer = WebServer;
#elif defined(ESP8266)
#include <ESP8266WebServer.h>
#include <ESP8266WiFi.h>
using AquaWebServer = ESP8266WebServer;
#endif

#include <Arduino.h>

namespace aquamon {

static const char DEVICE_PORTAL_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width, initial-scale=1" />
<meta name="robots" content="noindex" />
<title>AquaMon · Device Portal</title>
<style>
  :root { --aqua:#1c54e0; --aqua2:#5b8def; --ink:#16243d; --muted:#7c8aa3; --ok:#059669; --bad:#e11d48; }
  * { box-sizing:border-box; margin:0; padding:0; -webkit-tap-highlight-color:transparent; }
  body {
    font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,Helvetica,Arial,sans-serif;
    color:var(--ink); min-height:100vh; padding:24px 16px 44px;
    background:
      radial-gradient(900px 500px at 12% -8%, rgba(91,141,239,.16), transparent 60%),
      radial-gradient(820px 520px at 100% 0%, rgba(150,196,255,.18), transparent 55%),
      linear-gradient(180deg,#eef4fd 0%,#eaf1fb 40%,#f4f8ff 100%);
    background-attachment:fixed;
  }
  .wrap { max-width:720px; margin:0 auto; }
  .top { display:flex; align-items:center; justify-content:space-between; gap:12px; margin-bottom:18px; }
  .brand { display:flex; align-items:center; gap:11px; }
  .drop { width:32px; height:32px; border-radius:10px 10px 12px 10px; transform:rotate(45deg);
    background:linear-gradient(135deg,var(--aqua2),var(--aqua)); box-shadow:0 8px 20px -6px rgba(28,84,224,.55); }
  .brand h1 { font-size:18px; font-weight:800; letter-spacing:-.01em; }
  .brand h1 span{ color:var(--aqua); }
  .brand small { display:block; font-size:10px; font-weight:700; color:var(--muted); letter-spacing:.14em; text-transform:uppercase; }
  .card { background:rgba(255,255,255,.85); border:1px solid rgba(255,255,255,.9);
    border-radius:18px; backdrop-filter:blur(14px);
    box-shadow:inset 0 1px 0 rgba(255,255,255,.9), 0 12px 34px -18px rgba(22,39,95,.28); }
  .pill { display:inline-flex; align-items:center; gap:7px; padding:7px 13px; border-radius:999px; font-size:12px; font-weight:800; }
  .dot { width:8px; height:8px; border-radius:50%; }
  .online { color:var(--ok); } .online .dot{ background:var(--ok); box-shadow:0 0 0 4px rgba(5,150,105,.14); }
  .offline { color:var(--bad); } .offline .dot{ background:var(--bad); }

  /* Controller ID — the number you register in AquaMon */
  .idcard { padding:16px 20px; margin-bottom:14px; display:flex; align-items:center; justify-content:space-between; gap:14px; flex-wrap:wrap;
    background:linear-gradient(135deg,#1c54e0,#1842b4); border:0; color:#fff;
    box-shadow:0 16px 40px -16px rgba(28,84,224,.6); border-radius:18px; }
  .idcard .lbl { font-size:10px; font-weight:800; letter-spacing:.16em; text-transform:uppercase; color:rgba(255,255,255,.7); }
  .idcard .id { font-family:ui-monospace,SFMono-Regular,Menlo,monospace; font-size:clamp(22px,6vw,30px); font-weight:800; letter-spacing:.06em; }
  .idcard .hint { font-size:11.5px; color:rgba(255,255,255,.75); max-width:230px; line-height:1.45; }
  .connect { padding:18px 20px; margin-bottom:14px; border:1px solid #bcd2ff; box-shadow:0 12px 34px -18px rgba(28,84,224,.45); }
  .connect .cnote { font-size:12.5px; color:var(--muted); line-height:1.5; margin:8px 0 12px; }
  .connect .crow { display:flex; gap:8px; }
  .connect input { flex:1; min-width:0; border:1px solid #dbe7ff; background:#fff; border-radius:12px; padding:12px 14px; font-size:14px; color:var(--ink); outline:none; }
  .connect input:focus { border-color:var(--aqua2); box-shadow:0 0 0 3px rgba(91,141,239,.2); }
  .btn.go { background:linear-gradient(135deg,var(--aqua2),var(--aqua)); box-shadow:0 10px 22px -10px rgba(28,84,224,.6); padding:12px 20px; }
  .cerr { color:var(--bad); font-size:12.5px; margin-top:9px; min-height:1px; }
  .btn.ghost { background:#fff; color:var(--aqua); border:1px solid #dbe7ff; box-shadow:none; }
  .setupTrigger { width:100%; margin-bottom:14px; font-size:13.5px; }
  .mask { position:fixed; inset:0; background:rgba(10,26,63,.55); backdrop-filter:blur(4px); display:none; align-items:center; justify-content:center; padding:20px; z-index:50; }
  .mask.show { display:flex; }
  .modal { background:#fff; border-radius:20px; padding:26px 24px; width:100%; max-width:430px; box-shadow:0 30px 90px -20px rgba(10,26,63,.55); max-height:88vh; overflow:auto; animation:pop .22s ease; }
  @keyframes pop { from { opacity:0; transform:translateY(10px) scale(.97); } to { opacity:1; transform:none; } }
  .modal h2 { font-size:18px; font-weight:800; color:var(--ink); }
  .modal .msub { font-size:12.5px; color:var(--muted); line-height:1.5; margin:6px 0 18px; }
  .modal .frow { display:flex; align-items:center; justify-content:space-between; gap:12px; margin:13px 0; }
  .modal .frow label { font-size:13.5px; color:var(--ink); font-weight:600; }
  .modal input, .modal select { width:140px; border:1px solid #dbe7ff; background:#fff; border-radius:11px; padding:11px 13px; font-size:14px; color:var(--ink); outline:none; }
  .modal input:focus, .modal select:focus { border-color:var(--aqua2); box-shadow:0 0 0 3px rgba(91,141,239,.2); }
  .modal .macts { display:flex; gap:10px; margin-top:22px; }
  .modal .macts .btn { flex:1; }
  .waiting { display:flex; align-items:center; gap:10px; font-size:14px; font-weight:700; color:var(--aqua); }
  .spin { width:16px; height:16px; border:2.5px solid #cfe0ff; border-top-color:var(--aqua); border-radius:50%; animation:spin 0.8s linear infinite; }
  @keyframes spin { to { transform:rotate(360deg); } }

  .hero { display:flex; align-items:center; gap:20px; padding:20px; margin-bottom:14px; }
  .tank { position:relative; width:82px; height:118px; border-radius:14px; flex:none;
    background:#eef4ff; border:1px solid #dbe7ff; overflow:hidden; }
  .water { position:absolute; left:0; right:0; bottom:0; height:50%;
    background:linear-gradient(180deg,rgba(91,141,239,.75),rgba(24,66,180,.95));
    transition:height .8s cubic-bezier(.32,.72,0,1); }
  .water::before { content:""; position:absolute; top:-5px; left:0; right:0; height:7px; border-radius:50%;
    background:rgba(190,220,255,.9); }
  .big { font-size:52px; font-weight:800; letter-spacing:-.03em; line-height:1; }
  .lbl2 { font-size:13px; color:var(--muted); margin-top:5px; font-weight:600; }
  .sub { font-size:12.5px; color:var(--muted); margin-top:9px; }
  .sub b { color:var(--ink); }

  /* Pump control */
  .pump { padding:18px 20px; margin-bottom:14px; }
  .pump .head { display:flex; align-items:center; justify-content:space-between; gap:10px; margin-bottom:13px; }
  .pump h2, .card h2.sec { font-size:11px; font-weight:800; letter-spacing:.14em; text-transform:uppercase; color:var(--muted); }
  .mode { font-size:11px; font-weight:800; padding:4px 10px; border-radius:999px; background:#e8f0ff; color:var(--aqua); text-transform:uppercase; letter-spacing:.06em; }
  .mode.manual { background:#fef3c7; color:#b45309; }
  .pstate { display:flex; align-items:center; gap:10px; margin-bottom:14px; }
  .pdot { width:12px; height:12px; border-radius:50%; background:#cbd5e1; }
  .pdot.on { background:var(--ok); box-shadow:0 0 0 5px rgba(5,150,105,.15); animation:pulse 1.6s ease-out infinite; }
  @keyframes pulse { 0%{box-shadow:0 0 0 0 rgba(5,150,105,.3)} 100%{box-shadow:0 0 0 9px rgba(5,150,105,0)} }
  .pstate b { font-size:15px; }
  .btns { display:grid; grid-template-columns:1fr 1fr; gap:10px; }
  .btn { border:0; border-radius:13px; padding:13px; font-size:14px; font-weight:800; color:#fff; cursor:pointer;
    transition:transform .12s ease, opacity .2s; }
  .btn:active { transform:scale(.97); }
  .btn:disabled { opacity:.35; cursor:not-allowed; }
  .btn.on { background:linear-gradient(135deg,#10b981,#059669); box-shadow:0 10px 22px -10px rgba(5,150,105,.6); }
  .btn.off { background:linear-gradient(135deg,#f43f5e,#e11d48); box-shadow:0 10px 22px -10px rgba(225,29,72,.6); }
  .thr { display:flex; gap:8px; margin-top:12px; flex-wrap:wrap; }
  .thr span { font-size:11.5px; font-weight:700; color:var(--muted); background:#f1f5fb; border-radius:999px; padding:5px 11px; }
  .note { margin-top:11px; font-size:11.5px; color:var(--muted); line-height:1.5; }

  .grid { display:grid; grid-template-columns:1fr 1fr; gap:14px; }
  @media (max-width:560px){ .grid{ grid-template-columns:1fr; } .hero{ flex-direction:row; } }
  .kv { padding:16px 18px; }
  .kv h2 { margin-bottom:10px; }
  .row { display:flex; align-items:center; justify-content:space-between; gap:12px; padding:7.5px 0; border-top:1px solid #eef2f9; }
  .row:first-of-type{ border-top:0; }
  .row .k { font-size:12.5px; color:var(--muted); font-weight:600; }
  .row .v { font-size:13px; font-weight:700; font-variant-numeric:tabular-nums; text-align:right; word-break:break-all; }
  .mono { font-family:ui-monospace,SFMono-Regular,Menlo,monospace; font-size:12px; }
  .bars { display:inline-flex; gap:2px; align-items:flex-end; height:13px; margin-inline-end:4px; }
  .bars i { width:3px; background:var(--ok); border-radius:1px; }
  .foot { text-align:center; margin-top:20px; font-size:11.5px; color:var(--muted); }
  .foot b { color:var(--ink); }
</style>
</head>
<body>
  <div class="wrap">
    <div class="top">
      <div class="brand">
        <div class="drop"></div>
        <div><h1>Aqua<span>Mon</span><small>Device portal</small></h1></div>
      </div>
      <div id="status" class="pill card online"><span class="dot"></span><span id="statusText">Online</span></div>
    </div>

    <!-- Controller ID — what you register in AquaMon -->
    <div class="idcard">
      <div>
        <div class="lbl">Controller ID</div>
        <div class="id" id="serial">--</div>
      </div>
      <div class="hint">Read by AquaMon when you connect this controller to a client's tank.</div>
    </div>

    <!-- Connect to AquaMon (shown until the controller is linked to a client) -->
    <div class="connect card" id="connectCard" style="display:none">
      <h2 class="sec">Connect to AquaMon</h2>
      <div id="connectForm">
        <p class="cnote">Enter the client's AquaMon email. They'll get a request to approve this controller — no reflashing needed.</p>
        <div class="crow">
          <input id="email" type="email" inputmode="email" placeholder="client@email.com" />
          <button class="btn go" id="connectBtn" onclick="connect()">Connect</button>
        </div>
        <p class="cerr" id="connectErr"></p>
      </div>
      <div id="connectPending" style="display:none">
        <div class="waiting"><span class="spin"></span> Waiting for the client to approve this controller…</div>
        <p class="cnote">Approve it in <b>AquaMon → Devices → Devices requesting connection</b>. This page updates automatically.</p>
      </div>
    </div>

    <!-- Local setup — opens a popup to configure + run standalone, no cloud needed -->
    <button class="btn ghost setupTrigger" onclick="openSetup()">&#9881;&nbsp; Local setup &mdash; configure &amp; run without the cloud</button>

    <!-- Live sensor status -->
    <div class="hero card">
      <div class="tank"><div class="water" id="water"></div></div>
      <div>
        <div class="big"><span id="level">--</span>%</div>
        <div class="lbl2" id="reservoir">Reservoir</div>
        <div class="sub">Distance to surface <b id="distance">--</b> mm · sensor <b id="sensor">--</b> · updated <b id="ago">--</b></div>
      </div>
    </div>

    <!-- Pump control -->
    <div class="pump card">
      <div class="head"><h2>Fill pump</h2><span class="mode" id="mode">AUTO</span></div>
      <div class="pstate"><span class="pdot" id="pdot"></span><b id="pstateTxt">--</b></div>
      <div class="btns">
        <button class="btn on"  id="btnOn"  onclick="pump('on')">Turn ON</button>
        <button class="btn off" id="btnOff" onclick="pump('off')">Turn OFF</button>
      </div>
      <div class="thr">
        <span>Auto-ON below <b id="onBelow">--</b>%</span>
        <span>Auto-OFF at <b id="offAt">--</b>%</span>
      </div>
      <p class="note">A manual command here switches the controller to manual mode. Mode and thresholds are managed from the AquaMon dashboard and stored on this controller.</p>
    </div>

    <div class="grid">
      <div class="kv card">
        <h2 class="sec">Identity</h2>
        <div class="row"><span class="k">Cloud device ID</span><span class="v mono" id="deviceId">--</span></div>
        <div class="row"><span class="k">Bound reservoir</span><span class="v" id="reservoir2">--</span></div>
        <div class="row"><span class="k">Firmware</span><span class="v" id="firmware">--</span></div>
        <div class="row"><span class="k">Cloud link</span><span class="v" id="cloud">--</span></div>
      </div>
      <div class="kv card">
        <h2 class="sec">Connectivity</h2>
        <div class="row"><span class="k">Wi-Fi</span><span class="v" id="ssid">--</span></div>
        <div class="row"><span class="k">IP address</span><span class="v mono" id="ip">--</span></div>
        <div class="row"><span class="k">Signal</span><span class="v"><span class="bars" id="bars"></span><span id="rssi">--</span> dBm</span></div>
        <div class="row"><span class="k">Uptime</span><span class="v" id="uptime">--</span></div>
        <div class="row"><span class="k">Buffered offline</span><span class="v" id="buffered">--</span></div>
      </div>
    </div>

    <div class="foot">Restricted access &middot; authorized AquaMon staff only &middot; <b>do not share credentials</b></div>
  </div>

  <!-- Local setup popup -->
  <div class="mask" id="setupMask" onclick="if(event.target===this)closeSetup()">
    <div class="modal">
      <h2>Local setup</h2>
      <p class="msub">Configure this controller and run it standalone &mdash; no cloud needed. Settings are saved to flash.</p>
      <div class="frow"><label>Reservoir name</label><input id="cfgName" type="text" placeholder="My Tank" /></div>
      <div class="frow"><label>Tank height (cm)</label><input id="cfgHeight" type="number" min="10" max="1000" placeholder="200" /></div>
      <div class="frow"><label>Pump mode</label><select id="cfgMode"><option value="auto">Automatic</option><option value="manual">Manual</option></select></div>
      <div class="frow"><label>Auto-ON below&nbsp;%</label><input id="cfgOn" type="number" min="1" max="99" placeholder="30" /></div>
      <div class="frow"><label>Auto-OFF at&nbsp;%</label><input id="cfgOff" type="number" min="1" max="100" placeholder="95" /></div>
      <p class="cerr" id="cfgErr"></p>
      <div class="macts">
        <button class="btn ghost" onclick="closeSetup()">Cancel</button>
        <button class="btn go" id="cfgBtn" onclick="saveConfig()">Save &amp; run</button>
      </div>
    </div>
  </div>

<script>
  var MOCK = { online:true, cloud:false, serial:"AQM-3F2A9C", deviceId:"", claimState:"unlinked",
    reservoir:"Unassigned", sensor:"Simulated level", firmware:"0.1.0", levelPercent:63.4, distanceMm:1012,
    lastSeenS:2, ssid:"ZTE_2.4G", ip:"192.168.1.84", rssi:-58, uptimeS:8213, freeHeap:34120, buffered:0, dropped:0,
    pumpOn:false, pumpMode:"auto", pumpOnBelow:20, pumpOffAt:95 };
  var isFile = location.protocol === 'file:';

  function fmtUptime(s){ var d=Math.floor(s/86400), h=Math.floor(s%86400/3600), m=Math.floor(s%3600/60);
    return (d?d+"d ":"")+(h?h+"h ":"")+m+"m"; }
  function bars(rssi){ var n = rssi>=-55?4 : rssi>=-67?3 : rssi>=-78?2 : rssi>=-88?1 : 0; var hgt=[4,7,10,13], out="";
    for(var i=0;i<4;i++){ out += '<i style="height:'+hgt[i]+'px;opacity:'+(i<n?1:.2)+'"></i>'; } return out; }
  function txt(id,v){ document.getElementById(id).textContent = v; }

  function render(d){
    var on = d.online !== false;
    var st = document.getElementById('status');
    st.className = 'pill card ' + (on?'online':'offline');
    txt('statusText', on?'Online':'Offline');
    txt('serial', d.serial||'--');
    // Claim panel: shown until the controller is linked to a client account.
    var linked = d.claimState === 'linked' || d.claimed === true;
    var pending = d.claimState === 'pending';
    document.getElementById('connectCard').style.display = linked ? 'none' : 'block';
    document.getElementById('connectForm').style.display = (!linked && !pending) ? 'block' : 'none';
    document.getElementById('connectPending').style.display = pending ? 'block' : 'none';
    if (d.claimError) txt('connectErr', d.claimError);
    txt('level', d.levelPercent==null?'--':Math.round(d.levelPercent));
    document.getElementById('water').style.height = Math.max(0,Math.min(100, d.levelPercent||0)) + '%';
    txt('distance', d.distanceMm==null?'--':Math.round(d.distanceMm));
    txt('ago', d.lastSeenS==null?'--':(d.lastSeenS+'s ago'));
    txt('sensor', (d.sensor||'--').split('(')[0].trim());
    txt('reservoir', d.reservoir||'Unassigned');
    txt('reservoir2', d.reservoir||'Unassigned');
    txt('deviceId', d.deviceId||'--');
    txt('firmware', d.firmware||'--');
    txt('cloud', d.cloud?'Connected — live':'Offline — buffering');
    txt('ssid', d.ssid||'--');
    txt('ip', d.ip||'--');
    txt('rssi', d.rssi==null?'--':d.rssi);
    document.getElementById('bars').innerHTML = bars(d.rssi==null?-100:d.rssi);
    txt('uptime', d.uptimeS==null?'--':fmtUptime(d.uptimeS));
    txt('buffered', d.buffered==null?'--':(d.buffered + (d.dropped?(' (+'+d.dropped+' dropped)'):'')));
    // pump
    var pOn = !!d.pumpOn;
    document.getElementById('pdot').className = 'pdot' + (pOn?' on':'');
    txt('pstateTxt', pOn ? 'Running' : 'Stopped');
    var mode = d.pumpMode||'auto';
    var m = document.getElementById('mode'); m.textContent = mode.toUpperCase(); m.className = 'mode' + (mode==='manual'?' manual':'');
    txt('onBelow', d.pumpOnBelow==null?'--':Math.round(d.pumpOnBelow));
    txt('offAt', d.pumpOffAt==null?'--':Math.round(d.pumpOffAt));
    document.getElementById('btnOn').disabled = pOn;
    document.getElementById('btnOff').disabled = !pOn;
    // Pre-fill the local-setup form once from the current config (don't clobber later edits).
    if (!window._cfgFilled) {
      window._cfgFilled = true;
      if (d.reservoir && d.reservoir !== 'Unassigned') document.getElementById('cfgName').value = d.reservoir;
      document.getElementById('cfgMode').value = (d.pumpMode === 'manual' ? 'manual' : 'auto');
      if (d.pumpOnBelow != null) document.getElementById('cfgOn').value = Math.round(d.pumpOnBelow);
      if (d.pumpOffAt != null) document.getElementById('cfgOff').value = Math.round(d.pumpOffAt);
    }
  }

  function pump(action){
    if (isFile) { MOCK.pumpOn = action==='on'; MOCK.pumpMode='manual'; render(MOCK); return; }
    fetch('/api/pump?action='+action, { method:'POST' })
      .then(function(r){ return r.json(); }).then(render)
      .catch(function(){ txt('pstateTxt','command failed — retry'); });
  }

  function connect(){
    var email = (document.getElementById('email').value||'').trim();
    txt('connectErr','');
    if (email.indexOf('@') < 0) { txt('connectErr','Enter a valid email address.'); return; }
    var btn = document.getElementById('connectBtn'); btn.disabled = true; btn.textContent = 'Sending…';
    if (isFile) { MOCK.claimState = 'pending'; render(MOCK); btn.disabled=false; btn.textContent='Connect'; return; }
    fetch('/api/claim', { method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify({email:email}) })
      .then(function(r){ return r.json().then(function(j){ return {ok:r.ok, j:j}; }); })
      .then(function(res){ if(!res.ok){ txt('connectErr', res.j.error||'Request failed'); } else { render(res.j); } })
      .catch(function(){ txt('connectErr','Could not reach the device.'); })
      .then(function(){ btn.disabled=false; btn.textContent='Connect'; });
  }

  function saveConfig(){
    var b = document.getElementById('cfgBtn'); b.disabled = true; b.textContent = 'Saving…';
    txt('cfgErr','');
    var body = {
      name: (document.getElementById('cfgName').value||'').trim(),
      heightCm: parseFloat(document.getElementById('cfgHeight').value),
      mode: document.getElementById('cfgMode').value,
      onBelow: parseFloat(document.getElementById('cfgOn').value),
      offAt: parseFloat(document.getElementById('cfgOff').value)
    };
    if (isFile) { b.disabled=false; b.textContent='Save & run'; return; }
    fetch('/api/config', { method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify(body) })
      .then(function(r){ return r.json().then(function(j){ return {ok:r.ok, j:j}; }); })
      .then(function(res){ if(!res.ok){ txt('cfgErr', res.j.error||'Save failed'); } else { render(res.j); closeSetup(); } })
      .catch(function(){ txt('cfgErr','Could not reach the device.'); })
      .then(function(){ b.disabled=false; b.textContent='Save & run'; });
  }
  function openSetup(){ txt('cfgErr',''); document.getElementById('setupMask').classList.add('show'); }
  function closeSetup(){ document.getElementById('setupMask').classList.remove('show'); }

  function poll(){
    fetch('/api/status',{cache:'no-store'}).then(function(r){return r.json();})
      .then(render).catch(function(){
        var st=document.getElementById('status'); st.className='pill card offline';
        txt('statusText','No response');
      });
  }
  if (isFile) {
    render(MOCK);
    setInterval(function(){ // preview physics
      MOCK.levelPercent += MOCK.pumpOn ? 2.0 : -0.6;
      MOCK.levelPercent = Math.max(3, Math.min(100, MOCK.levelPercent));
      if (MOCK.pumpMode==='auto') {
        if (MOCK.pumpOn && MOCK.levelPercent >= MOCK.pumpOffAt) MOCK.pumpOn = false;
        if (!MOCK.pumpOn && MOCK.levelPercent <= MOCK.pumpOnBelow) MOCK.pumpOn = true;
      }
      render(MOCK);
    }, 1500);
  } else { poll(); setInterval(poll, 2500); }
</script>
</body>
</html>)HTML";

class DevicePortal {
 public:
  using JsonProvider = String (*)();
  /** Manual pump drive requested from the portal page (true = on). */
  using PumpDrive = void (*)(bool on);
  /** Submit a claim with the client email; returns "" on success or an error message. */
  using ClaimFn = String (*)(const String& email);
  /** Apply a LOCAL config (JSON body) on the device — no cloud. Returns "" or an error message. */
  using ConfigFn = String (*)(const String& jsonBody);

  // The portal is served on TWO ports simultaneously (primary + secondary), so if one is blocked
  // or already in use on your network, the other still works: http://<ip>/ and http://<ip>:8080/.
  // Pass port2 = 0 to serve on the primary port only.
  DevicePortal(uint16_t port, uint16_t port2, const char* user, const char* pass,
               JsonProvider provider, PumpDrive pumpDrive = nullptr, ClaimFn claimFn = nullptr,
               ConfigFn configFn = nullptr)
      : server_(port),
        server2_(port2 ? port2 : 1),
        port2_(port2),
        user_(user),
        pass_(pass),
        provider_(provider),
        pumpDrive_(pumpDrive),
        claimFn_(claimFn),
        configFn_(configFn) {}

  void begin() {
    if (started_) return;
    routes(server_);
    server_.begin();
    if (port2_) {
      routes(server2_);
      server2_.begin();
    }
    started_ = true;
  }

  void handle() {
    if (!started_) return;
    server_.handleClient();
    if (port2_) server2_.handleClient();
  }

 private:
  // Register the same handlers on a given server; each handler acts on the server it belongs to,
  // so both ports share one implementation.
  void routes(AquaWebServer& s) {
    s.on("/", [this, &s]() { handleRoot(s); });
    s.on("/api/status", [this, &s]() { handleStatus(s); });
    s.on("/api/pump", HTTP_POST, [this, &s]() { handlePump(s); });
    s.on("/api/claim", HTTP_POST, [this, &s]() { handleClaim(s); });
    s.on("/api/config", HTTP_POST, [this, &s]() { handleConfig(s); });
    s.onNotFound([&s]() { s.send(404, "text/plain", "Not found"); });
  }

  bool authed(AquaWebServer& s) {
    if (s.authenticate(user_, pass_)) return true;
    s.requestAuthentication(BASIC_AUTH, "AquaMon Device Portal");
    return false;
  }

  void handleRoot(AquaWebServer& s) {
    if (!authed(s)) return;
    s.sendHeader("Cache-Control", "no-store");
    s.send_P(200, "text/html", DEVICE_PORTAL_HTML);
  }

  void handleStatus(AquaWebServer& s) {
    if (!authed(s)) return;
    s.sendHeader("Cache-Control", "no-store");
    s.send(200, "application/json", provider_());
  }

  /** POST /api/pump?action=on|off — drives the relay, replies with the fresh status JSON. */
  void handlePump(AquaWebServer& s) {
    if (!authed(s)) return;
    const String action = s.arg("action");
    if (!pumpDrive_ || (action != "on" && action != "off")) {
      s.send(400, "application/json", "{\"error\":\"action must be on or off\"}");
      return;
    }
    pumpDrive_(action == "on");
    s.sendHeader("Cache-Control", "no-store");
    s.send(200, "application/json", provider_());
  }

  /** POST /api/claim  body: {"email":"..."} — announces this device to a client for approval. */
  void handleClaim(AquaWebServer& s) {
    if (!authed(s)) return;
    if (!claimFn_) {
      s.send(400, "application/json", "{\"error\":\"claim not supported\"}");
      return;
    }
    // Accept either a JSON body {"email":...} or an ?email= query param.
    String email = s.arg("email");
    const String body = s.arg("plain");
    const int i = body.indexOf("\"email\"");
    if (email.isEmpty() && i >= 0) {
      const int c = body.indexOf(':', i);
      const int q1 = body.indexOf('"', c + 1);
      const int q2 = body.indexOf('"', q1 + 1);
      if (q1 >= 0 && q2 > q1) email = body.substring(q1 + 1, q2);
    }
    email.trim();
    if (email.isEmpty() || email.indexOf('@') < 0) {
      s.send(400, "application/json", "{\"error\":\"a valid email is required\"}");
      return;
    }
    const String err = claimFn_(email);
    s.sendHeader("Cache-Control", "no-store");
    if (err.isEmpty()) {
      s.send(200, "application/json", provider_());
    } else {
      String j = "{\"error\":\"";
      for (size_t k = 0; k < err.length(); k++) {
        const char ch = err[k];
        if (ch == '"' || ch == '\\') j += '\\';
        j += ch;
      }
      j += "\"}";
      s.send(409, "application/json", j);
    }
  }

  /** POST /api/config  body: {"name","heightCm","mode","onBelow","offAt"} — local setup, no cloud. */
  void handleConfig(AquaWebServer& s) {
    if (!authed(s)) return;
    if (!configFn_) {
      s.send(400, "application/json", "{\"error\":\"config not supported\"}");
      return;
    }
    const String err = configFn_(s.arg("plain"));
    s.sendHeader("Cache-Control", "no-store");
    if (err.isEmpty()) {
      s.send(200, "application/json", provider_());
    } else {
      String j = "{\"error\":\"";
      for (size_t k = 0; k < err.length(); k++) {
        const char ch = err[k];
        if (ch == '"' || ch == '\\') j += '\\';
        j += ch;
      }
      j += "\"}";
      s.send(400, "application/json", j);
    }
  }

  AquaWebServer server_;
  AquaWebServer server2_;
  uint16_t port2_;
  const char* user_;
  const char* pass_;
  JsonProvider provider_;
  PumpDrive pumpDrive_;
  ClaimFn claimFn_;
  ConfigFn configFn_;
  bool started_ = false;
};

}  // namespace aquamon
