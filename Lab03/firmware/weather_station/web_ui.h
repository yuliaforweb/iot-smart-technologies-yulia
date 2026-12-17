// Сторінка дашборда лежить у флеші. Без зовнішніх бібліотек, графік малюється на canvas.
#pragma once
const char WEB_UI[] PROGMEM = R"HTML(<!doctype html>
<html lang="uk"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Метеостанція</title>
<style>
body{font-family:sans-serif;margin:1rem;max-width:760px}
.row{display:flex;gap:.6rem;flex-wrap:wrap}
.card{border:1px solid #bbb;border-radius:6px;padding:.5rem .8rem;min-width:120px}
.card b{font-size:1.4rem}
.ok{color:#2a7a2a}.bad{color:#b02020}
canvas{border:1px solid #bbb;width:100%;height:160px}
label{display:block;margin:.3rem 0}
</style></head><body>
<h1>Метеостанція</h1>
<p>Стан: <span id="st">...</span></p>
<div class="row" id="cards"></div>
<h3>Історія за годину: <select id="sel"></select></h3>
<canvas id="cv" width="720" height="160"></canvas>
<h3>Налаштування</h3>
<form id="f">
<label>Інтервал вимірювань, с <input name="interval" type="number" min="1" max="3600"></label>
<label>Локація <input name="location" maxlength="40"></label>
<button>Зберегти</button> <span id="msg"></span>
</form>
<p><a href="/api/docs">Документація API</a></p>
<script>
const names={temperature:"Температура, °C",humidity:"Вологість, %",pressure:"Тиск, гПа",light:"Світло, лк",air_quality:"Якість повітря",wind:"Вітер, м/с"};
const sel=document.getElementById('sel');
for(const k in names){sel.add(new Option(names[k],k))}
async function j(u,o){const r=await fetch(u,o);return r.json()}
async function tick(){
 try{
  const s=await j('/api/sensors');
  document.getElementById('cards').innerHTML=Object.keys(names).map(k=>`<div class="card">${names[k]}<br><b>${s[k]===undefined?'-':s[k]}</b></div>`).join('');
  const st=await j('/api/status');
  document.getElementById('st').innerHTML=`<span class="${st.mqtt?'ok':'bad'}">MQTT ${st.mqtt?'так':'ні'}</span>, BLE клієнтів: ${st.ble_clients}, аптайм ${st.uptime_s} с`;
  const h=await j('/api/history');
  draw(h.points.map(p=>p[sel.value]).filter(v=>v!==null&&v!==undefined));
 }catch(e){document.getElementById('st').textContent='нема зв\'язку'}
}
function draw(v){
 const c=document.getElementById('cv'),x=c.getContext('2d');x.clearRect(0,0,c.width,c.height);
 if(v.length<2)return;
 const mn=Math.min(...v),mx=Math.max(...v),d=(mx-mn)||1;
 x.beginPath();v.forEach((y,i)=>{const px=i*(c.width/(v.length-1)),py=c.height-8-(y-mn)/d*(c.height-16);i?x.lineTo(px,py):x.moveTo(px,py)});x.stroke();
 x.fillText(mx.toFixed(1),4,12);x.fillText(mn.toFixed(1),4,c.height-2);
}
document.getElementById('f').onsubmit=async e=>{
 e.preventDefault();const fd=new FormData(e.target),b={};
 if(fd.get('interval'))b.interval=+fd.get('interval');if(fd.get('location'))b.location=fd.get('location');
 const r=await j('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(b)});
 document.getElementById('msg').textContent=r.ok?'збережено':('помилка: '+(r.error||''));
};
sel.onchange=tick;tick();setInterval(tick,5000);
</script></body></html>)HTML";
