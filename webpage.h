// Web page shown by the ESP32
#pragma once
#include <Arduino.h>

const char HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<title>Smart Gas Stove</title>
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta charset="UTF-8">
<style>
* {box-sizing:border-box;margin:0;padding:0}
body {
  font-family: 'Segoe UI', Tahoma, sans-serif;
  background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
  min-height: 100vh;
  padding: 20px;
}
.container {
  max-width: 900px;
  margin: 0 auto;
}
h1 {
  color: #fff;
  text-align: center;
  font-size: 2.5em;
  margin-bottom: 30px;
  text-shadow: 2px 2px 4px rgba(0,0,0,0.3);
}
.card {
  background: rgba(255,255,255,0.95);
  border-radius: 15px;
  padding: 25px;
  margin-bottom: 20px;
  box-shadow: 0 8px 32px rgba(0,0,0,0.2);
}
.status-grid {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(150px, 1fr));
  gap: 15px;
  margin-bottom: 15px;
}
.status-item {
  background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
  color: white;
  padding: 15px;
  border-radius: 10px;
  text-align: center;
}
.status-item.cooking-active {
  background: linear-gradient(135deg, #ff9800 0%, #ff5722 100%);
  animation: pulse 2s infinite;
}
.status-label {
  font-size: 0.85em;
  opacity: 0.9;
  margin-bottom: 5px;
}
.status-value {
  font-size: 1.3em;
  font-weight: bold;
}
.alert {
  color: #ff4444;
  font-weight: bold;
  animation: pulse 1s infinite;
}
@keyframes pulse {
  0%, 100% { opacity: 1; transform: scale(1); }
  50% { opacity: 0.8; transform: scale(1.05); }
}
.input-group {
  margin-bottom: 15px;
}
.input-group label {
  display: block;
  margin-bottom: 5px;
  color: #333;
  font-weight: 600;
}
.input-group input {
  width: 100%;
  padding: 12px;
  border: 2px solid #ddd;
  border-radius: 8px;
  font-size: 1em;
  transition: border 0.3s;
}
.input-group input:focus {
  outline: none;
  border-color: #667eea;
}
button {
  background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
  color: white;
  border: none;
  padding: 12px 25px;
  border-radius: 8px;
  font-size: 1em;
  font-weight: 600;
  cursor: pointer;
  transition: transform 0.2s, box-shadow 0.2s;
  width: 100%;
}
button:hover {
  transform: translateY(-2px);
  box-shadow: 0 5px 15px rgba(102, 126, 234, 0.4);
}
button:active {
  transform: translateY(0);
}
button:disabled {
  opacity: 0.5;
  cursor: not-allowed;
  transform: none;
}
.dish-list {
  display: grid;
  gap: 15px;
}
.dish-item {
  background: #f8f9fa;
  padding: 20px;
  border-radius: 10px;
  display: flex;
  justify-content: space-between;
  align-items: center;
  border-left: 4px solid #667eea;
  transition: transform 0.2s;
}
.dish-item:hover {
  transform: translateX(5px);
}
.dish-info h3 {
  color: #333;
  margin-bottom: 8px;
}
.dish-time {
  color: #666;
  font-size: 0.9em;
}
.dish-time span {
  margin-right: 15px;
  display: inline-block;
}
.btn-cook {
  padding: 10px 20px;
  width: auto;
  background: linear-gradient(135deg, #f093fb 0%, #f5576c 100%);
}
.btn-delete {
  padding: 10px 20px;
  width: auto;
  margin-left: 10px;
  background: linear-gradient(135deg, #ff6b6b 0%, #ee5a6f 100%);
}
.empty-state {
  text-align: center;
  padding: 40px;
  color: #999;
}
</style>
</head>
<body>
<div class="container">
  <h1>🔥 Smart Gas Stove</h1>
  
  <div class="card">
    <h2 style="margin-bottom:20px;color:#333">System Status</h2>
    <div class="status-grid">
      <div class="status-item">
        <div class="status-label">Gas Sensor</div>
        <div class="status-value" id="gas">--</div>
      </div>
      <div class="status-item">
        <div class="status-label">Flame</div>
        <div class="status-value" id="flame">--</div>
      </div>
      <div class="status-item" id="statusCard">
        <div class="status-label">Status</div>
        <div class="status-value" id="statusMsg">Ready</div>
      </div>
    </div>
    
    <div style="margin-top:20px">
      <button onclick="toggleFlameDetection()" id="flameBtn" style="background: linear-gradient(135deg, #4CAF50 0%, #45a049 100%);">
        Flame Detection: <span id="flameStatus">ON</span>
      </button>
    </div>
  </div>

  <div class="card">
    <h2 style="margin-bottom:20px;color:#333">Add New Dish</h2>
    <div class="input-group">
      <label>Dish Name</label>
      <input id="dishName" type="text" placeholder="e.g., Rice, Curry, Pasta">
    </div>
    <div class="input-group">
      <label>High Flame Duration (seconds)</label>
      <input id="highTime" type="number" placeholder="e.g., 60" min="0">
    </div>
    <div class="input-group">
      <label>Low Flame Duration (seconds)</label>
      <input id="lowTime" type="number" placeholder="e.g., 120" min="0">
    </div>
    <button onclick="addDish()">Add Dish to Cookbook</button>
  </div>

  <div class="card">
    <h2 style="margin-bottom:20px;color:#333">Cook Book</h2>
    <div class="dish-list" id="dishList">
      <div class="empty-state">No dishes added yet. Add your first dish above!</div>
    </div>
  </div>
</div>

<script>
let isCooking = false;
let flameDetectionEnabled = true;

function refresh() {
  fetch('/status').then(r=>r.json()).then(d=>{
    gas.innerHTML = d.gas ? '<span class="alert">LEAK</span>' : 'SAFE';
    flame.innerHTML = d.flame ? 'ON' : 'OFF';
    
    const statusCard = document.getElementById('statusCard');
    const statusMsg = document.getElementById('statusMsg');
    
    statusMsg.innerHTML = d.status;
    
    if (d.cooking) {
      statusCard.classList.add('cooking-active');
    } else {
      statusCard.classList.remove('cooking-active');
    }
    
    isCooking = d.cooking;
    flameDetectionEnabled = d.flameDetection;
    
    flameStatus.innerHTML = flameDetectionEnabled ? 'ON' : 'OFF';
    flameBtn.style.background = flameDetectionEnabled ? 
      'linear-gradient(135deg, #4CAF50 0%, #45a049 100%)' : 
      'linear-gradient(135deg, #ff6b6b 0%, #ee5a6f 100%)';
  });
  
  fetch('/dishes').then(r=>r.json()).then(dishes=>{
    if (dishes.length === 0) {
      dishList.innerHTML = '<div class="empty-state">No dishes added yet. Add your first dish above!</div>';
    } else {
      dishList.innerHTML = dishes.map((d,i)=>`
        <div class="dish-item">
          <div class="dish-info">
            <h3>${d.name}</h3>
            <div class="dish-time">
              <span>⚡ High: ${d.high}s</span>
              <span>🔥 Low: ${d.low}s</span>
            </div>
          </div>
          <div>
            <button class="btn-cook" onclick="cook(${i})" ${isCooking ? 'disabled' : ''}>
              Cook Now
            </button>
            <button class="btn-delete" onclick="deleteDish(${i})" ${isCooking ? 'disabled' : ''}>
              Delete
            </button>
          </div>
        </div>
      `).join('');
    }
  });
}

function toggleFlameDetection() {
  fetch('/toggleFlame').then(()=>refresh());
}

function addDish() {
  const name = dishName.value.trim();
  const high = parseInt(highTime.value) || 0;
  const low = parseInt(lowTime.value) || 0;
  
  if (!name) {
    alert('Please enter a dish name');
    return;
  }
  
  if (high === 0 && low === 0) {
    alert('Please enter at least one cooking time');
    return;
  }
  
  fetch(`/add?n=${encodeURIComponent(name)}&h=${high}&l=${low}`)
    .then(r=>r.text())
    .then(msg=>{
      if (msg === 'OK') {
        dishName.value = '';
        highTime.value = '';
        lowTime.value = '';
        refresh();
      } else {
        alert(msg);
      }
    });
}

function cook(id) {
  if (isCooking) {
    alert('Already cooking! Please wait...');
    return;
  }
  
  if (confirm('Start cooking this dish?')) {
    fetch(`/cook?id=${id}`).then(()=>refresh());
  }
}

function deleteDish(id) {
  if (confirm('Delete this dish?')) {
    fetch(`/delete?id=${id}`).then(()=>refresh());
  }
}

// Update every 500ms for live updates
setInterval(refresh, 500);
refresh();
</script>
</body>
</html>
)rawliteral";
