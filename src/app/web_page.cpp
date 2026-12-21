// Panel and setup pages, served from flash. The chart is a small SVG
// polyline instead of a chart library, to keep the firmware dependency-free.
#include "app/web.hpp"

namespace mc::app {

const char kPanelHtml[] = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>machine-copilot</title>
<style>
:root{--bg:#f6f7f9;--card:#fff;--ink:#1c2430;--muted:#667085;--line:#d0d5dd;--ok:#1a7f37;--warn:#b54708;--bad:#c4320a;--accent:#2e5aac}
@media(prefers-color-scheme:dark){:root{--bg:#0f1318;--card:#171c23;--ink:#e6e9ee;--muted:#98a2b3;--line:#344054;--accent:#7aa2f7}}
*{box-sizing:border-box}body{margin:0;font:15px/1.45 system-ui,sans-serif;background:var(--bg);color:var(--ink)}
header{padding:14px 18px;display:flex;gap:12px;align-items:center;flex-wrap:wrap;border-bottom:1px solid var(--line)}
h1{font-size:18px;margin:0 auto 0 0}h2{font-size:15px;margin:0 0 10px}
main{display:grid;gap:14px;padding:14px;grid-template-columns:repeat(auto-fit,minmax(320px,1fr));max-width:1200px;margin:auto}
section{background:var(--card);border:1px solid var(--line);border-radius:10px;padding:14px}
.wide{grid-column:1/-1}.badge{padding:3px 10px;border-radius:99px;font-weight:600;font-size:13px;border:1px solid var(--line)}
.ok{color:var(--ok)}.warn{color:var(--warn)}.bad{color:var(--bad)}.muted{color:var(--muted)}
.big{font-size:32px;font-weight:700;font-variant-numeric:tabular-nums}
dl{display:grid;grid-template-columns:auto 1fr;gap:4px 12px;margin:0}dt{color:var(--muted)}dd{margin:0;font-variant-numeric:tabular-nums}
button,input,select{font:inherit;padding:6px 10px;border-radius:6px;border:1px solid var(--line);background:var(--card);color:var(--ink)}
button{cursor:pointer}button.primary{background:var(--accent);border-color:var(--accent);color:#fff}
table{border-collapse:collapse;width:100%;font-size:13px}td,th{padding:4px 6px;border-bottom:1px solid var(--line);text-align:left}
svg{width:100%;height:220px;display:block}form{display:grid;gap:8px;grid-template-columns:auto 1fr;align-items:center}
.bar{height:10px;border-radius:5px;background:var(--line);overflow:hidden}.bar>div{height:100%;background:var(--accent)}
</style></head><body>
<header><h1>machine-copilot</h1><span id="state" class="badge">…</span><span id="alarm" class="badge">…</span><span id="net" class="muted"></span></header>
<main>
<section><h2>Drift score</h2>
<div class="big" id="ewma">–</div><div class="muted">EWMA of D · alarm above <span id="ton">–</span>, clears below <span id="toff">–</span></div>
<div class="bar"><div id="dbar" style="width:0"></div></div>
<dl><dt>D now</dt><dd id="d">–</dd><dt>Top feature</dt><dd id="top">–</dd><dt>Hint</dt><dd id="hint">–</dd></dl>
<p class="muted">Hints point at the feature that moved most. They are not a diagnosis.</p></section>
<section><h2>Learning</h2>
<dl><dt>Phase</dt><dd id="lphase">–</dd><dt>In phase</dt><dd id="lsec">–</dd><dt>Recorded starts</dt><dd id="lstarts">–</dd>
<dt>Working data</dt><dd id="lwork">–</dd><dt>Validation</dt><dd id="lval">–</dd><dt>Rotation</dt><dd id="rot">–</dd></dl>
<p id="lhelp" class="muted"></p>
<p><button class="primary" onclick="learn('start')">Learn this machine</button> <button onclick="learn('cancel')">Cancel</button></p></section>
<section><h2>Sensors</h2><dl><dt>Status</dt><dd id="sens">–</dd><dt>Machine</dt><dd id="tm">–</dd><dt>Ambient</dt><dd id="ta">–</dd>
<dt>Battery</dt><dd id="bat">–</dd><dt>Vibration RMS</dt><dd id="vrms">–</dd><dt>Sound level</dt><dd id="slev">–</dd><dt>Uptime</dt><dd id="up">–</dd></dl></section>
<section class="wide"><h2>History <select id="range" onchange="history()"><option value="24">24 h</option><option value="168">7 days</option></select></h2>
<svg id="chart" viewBox="0 0 1000 220" preserveAspectRatio="none"></svg>
<div class="muted" id="chartinfo">Peak EWMA per point; red = alarm, grey = learning, dashed = alarm threshold.</div></section>
<section class="wide"><h2>Events</h2><table><thead><tr><th>Time</th><th>Event</th><th>State</th><th>EWMA</th><th>Hint</th></tr></thead><tbody id="events"></tbody></table></section>
<section><h2>Settings</h2><form id="cfg" onsubmit="save(event)">
<label>Mains</label><select name="mains_hz"><option>50</option><option>60</option></select>
<label>Fixed rotation (Hz, 0 = learn)</label><input name="fixed_rotation_hz" type="number" step="0.01" min="0" max="200">
<label>Buzzer</label><select name="buzzer"><option value="1">on</option><option value="0">off</option></select>
<label>Wi-Fi SSID</label><input name="ssid" maxlength="32">
<label>Wi-Fi password</label><input name="wifi_pw" type="password" placeholder="unchanged" maxlength="63">
<label>Telegram bot token</label><input name="telegram_token" type="password" placeholder="unchanged (- clears)" maxlength="100">
<label>Telegram chat id</label><input name="telegram_chat" maxlength="32">
<label>MQTT broker</label><input name="mqtt_uri" placeholder="mqtt://192.168.1.10:1883" maxlength="120">
<label>MQTT user</label><input name="mqtt_user" maxlength="64">
<label>MQTT password</label><input name="mqtt_pw" type="password" placeholder="unchanged (- clears)" maxlength="64">
<label>Power mode</label><select name="power_cycle"><option value="0">continuous</option><option value="1">cycle (battery)</option></select>
<label>Cycle period (s)</label><input name="cycle_s" type="number" min="60" max="3600">
<label>Measure per wake (s)</label><input name="measure_s" type="number" min="5" max="60">
<label>Motion wake threshold</label><input name="motion_threshold" type="number" min="1" max="255">
<label>Battery divider on GPIO10</label><select name="battery_adc"><option value="0">no</option><option value="1">yes</option></select>
<label>New admin password</label><input name="admin" type="password" placeholder="unchanged" minlength="8" maxlength="64">
<span></span><button class="primary">Save</button></form>
<p><button onclick="testalert()">Send test alert</button> <span id="ntf" class="muted"></span></p><p id="cfgmsg" class="muted"></p></section>
<section><h2>Live features</h2><table id="feat"></table><p class="muted"><a href="/api/signature">Learned signature (JSON)</a></p></section>
</main>
<script>
const $=id=>document.getElementById(id),fmt=(v,d=2)=>v==null?'–':Number(v).toFixed(d);
const HELP={idle:'Press "Learn" with the machine OFF. Learning: 2 min off, then switch it on; at least 20 min running and 3 off/on starts; then 30 min healthy validation.',
off_baseline:'Keep the machine OFF and quiet: learning the room (2 min).',wait_start:'Switch the machine ON.',
rotation:'Measuring the rotation speed: keep it running.',collecting:'Keep it running; switch it off and on again until 3 starts are recorded.',
validating:'Healthy validation: let it run normally for 30 min.',done:'Learned. Monitoring.',failed:'Learning failed: try again with the machine off at the start.'};
async function get(u){const r=await fetch(u,{cache:'no-store'});if(!r.ok)throw r.status;return r.json()}
function when(e){return e.time?new Date(e.time*1000).toLocaleString():'#'+e.sequence+' (clock not set)'}
async function now(){try{const s=await get('/api/now');
$('state').textContent=s.state;$('alarm').textContent=s.alarm?'ALARM':(s.model_ready?'healthy':'not learned');
$('alarm').className='badge '+(s.alarm?'bad':(s.model_ready?'ok':'warn'));
$('ewma').textContent=fmt(s.ewma);$('d').textContent=fmt(s.distance);$('ton').textContent=fmt(s.threshold_on);$('toff').textContent=fmt(s.threshold_off);
$('dbar').style.width=Math.min(100,100*s.ewma/(s.threshold_on||3))+'%';
$('top').textContent=s.top_feature=='none'?'–':s.top_feature+' ('+(s.top_z>0?'+':'')+fmt(s.top_z,1)+' σ)';$('hint').textContent=s.hint=='none'?'–':'possible '+s.hint;
const l=s.learn;$('lphase').textContent=l.phase;$('lsec').textContent=fmt(l.phase_s,0)+' s';$('lstarts').textContent=l.starts;
$('lwork').textContent=fmt(l.working_s/60,1)+' min';$('lval').textContent=fmt(l.validation_s/60,1)+' min';$('rot').textContent=s.rotation_hz>0?fmt(s.rotation_hz)+' Hz ('+fmt(s.rotation_hz*60,0)+' rpm)':'–';
$('lhelp').textContent=HELP[l.phase]||'';
$('sens').textContent=s.sensors_ok?'ok':'missing data';$('sens').className=s.sensors_ok?'ok':'bad';
$('tm').textContent=fmt(s.machine_c,1)+' °C';$('ta').textContent=fmt(s.ambient_c,1)+' °C';
$('bat').textContent=s.battery_v==null?'not measured':fmt(s.battery_v,2)+' V';$('vrms').textContent=fmt(s.features.rms*1000,1)+' mg';$('slev').textContent=fmt(s.features.total_level,1)+' dBFS';$('up').textContent=fmt(s.uptime_s/3600,1)+' h';
$('ntf').textContent='Telegram: '+s.notify.telegram+' · MQTT: '+s.notify.mqtt;
const n=s.network;$('net').textContent=n.connected?n.ip:(n.ap?'AP '+n.ap_ssid:'offline');
$('feat').innerHTML=Object.entries(s.features).map(([k,v])=>'<tr><td>'+k+'</td><td>'+fmt(v,4)+'</td></tr>').join('');
}catch(e){$('state').textContent='no connection'}}
async function history(){try{const h=await get('/api/history?hours='+$('range').value),s=await get('/api/now');
const p=h.points.slice().reverse(),W=1000,H=220,top=Math.max(s.threshold_on*1.3,...p.map(x=>x[2]),1);
const y=v=>H-6-(H-12)*v/top,x=i=>p.length<2?0:W*i/(p.length-1);let g='';
p.forEach((q,i)=>{if(q[4]||q[5])g+='<rect x="'+x(i)+'" y="0" width="'+Math.max(2,W/p.length)+'" height="'+H+'" fill="'+(q[4]?'#c4320a33':'#98a2b333')+'"/>'});
g+='<line x1="0" x2="'+W+'" y1="'+y(s.threshold_on)+'" y2="'+y(s.threshold_on)+'" stroke="#c4320a" stroke-dasharray="8 6"/>';
g+='<polyline fill="none" stroke="#2e5aac" stroke-width="2" vector-effect="non-scaling-stroke" points="'+p.map((q,i)=>x(i)+','+y(q[2])).join(' ')+'"/>';
$('chart').innerHTML=g;$('chartinfo').textContent=p.length+' points, '+h.minutes_per_point+' min each. Peak EWMA per point; red = alarm, grey = learning, dashed = alarm threshold.';
}catch(e){}}
async function events(){try{const e=await get('/api/events?n=30');
$('events').innerHTML=e.events.map(v=>'<tr><td>'+when(v)+'</td><td>'+v.type+'</td><td>'+v.state+'</td><td>'+fmt(v.ewma)+'</td><td>'+(v.hint=='none'?'':v.hint+' ('+v.top_feature+' '+fmt(v.top_z,1)+' σ)')+'</td></tr>').join('');}catch(e){}}
async function learn(a){if(a=='start'&&!confirm('Start learning? The machine must be OFF now.'))return;
await fetch('/api/learn',{method:'POST',body:new URLSearchParams({action:a})});now()}
async function loadcfg(){try{const c=await get('/api/config'),f=$('cfg');f.mains_hz.value=String(c.mains_hz);f.fixed_rotation_hz.value=c.fixed_rotation_hz;f.buzzer.value=c.buzzer?'1':'0';f.ssid.value=c.ssid;f.power_cycle.value=c.power_cycle?'1':'0';f.cycle_s.value=c.cycle_s;f.measure_s.value=c.measure_s;f.motion_threshold.value=c.motion_threshold;f.battery_adc.value=c.battery_adc?'1':'0';f.telegram_chat.value=c.telegram_chat;f.mqtt_uri.value=c.mqtt_uri;f.mqtt_user.value=c.mqtt_user;
f.telegram_token.placeholder=c.telegram_token_set?'set (empty keeps, - clears)':'not set'}catch(e){}}
async function testalert(){await fetch('/api/notify/test',{method:'POST'});$('cfgmsg').textContent='Test queued; status updates in a few seconds.'}
async function save(ev){ev.preventDefault();const r=await fetch('/api/config',{method:'POST',body:new URLSearchParams(new FormData($('cfg')))});
const j=await r.json();$('cfgmsg').textContent=r.ok?(j.restart?'Saved, restarting…':'Saved.'):'Error: '+j.error}
now();history();events();loadcfg();setInterval(now,2000);setInterval(events,15000);setInterval(history,60000);
</script></body></html>)HTML";

const char kSetupHtml[] = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>machine-copilot setup</title>
<style>body{font:15px/1.5 system-ui,sans-serif;max-width:420px;margin:40px auto;padding:0 16px}
form{display:grid;gap:8px}input,button{font:inherit;padding:8px;border-radius:6px;border:1px solid #bbb}button{background:#2e5aac;color:#fff;border:0}</style></head>
<body><h1>machine-copilot setup</h1>
<p>Choose the admin password (user <b>admin</b>, 8–64 characters). It protects the panel and the API.
Wi-Fi is optional: without it the module keeps its own access point.</p>
<form id="f"><label>Admin password<input name="admin" type="password" minlength="8" maxlength="64" required></label>
<label>Repeat password<input name="again" type="password" required></label>
<label>Wi-Fi SSID (optional)<input name="ssid" maxlength="32"></label>
<label>Wi-Fi password<input name="wifi_pw" type="password" maxlength="63"></label>
<button>Save and restart</button></form><p id="m"></p>
<script>
document.getElementById('f').onsubmit=async e=>{e.preventDefault();const d=new FormData(e.target);
if(d.get('admin')!==d.get('again')){document.getElementById('m').textContent='Passwords differ.';return}d.delete('again');
const r=await fetch('/api/setup',{method:'POST',body:new URLSearchParams(d)});const j=await r.json();
document.getElementById('m').textContent=r.ok?'Saved. The module restarts; reconnect and log in as admin.':'Error: '+j.error};
</script></body></html>)HTML";

}  // namespace mc::app
