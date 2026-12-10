let ws = null;   // vår WebSocket-anslutning
const nodes = []
class Node {
  constructor(prev, id){
  this.previous = prev
  this.id = id
  }
}

const pickup1 = new Node("C", "B");
const pickup2 = new Node("A", "D");
const pickup3 = new Node("F", "E");
const pickup4 = new Node("I", "F");
const pickup5 = new Node("G", "H");

nodes.push(pickup1)
nodes.push(pickup2)
nodes.push(pickup3)
nodes.push(pickup4)
nodes.push(pickup5)



// Förifyll adressen: samma dator som sidan kom ifrån, annars localhost
document.getElementById("url").value =
  "ws://" + (location.hostname || "localhost") + ":8765";

function log(text) {
  const el = document.getElementById("log");
  el.textContent += text + "\n";
  el.scrollTop = el.scrollHeight;      // scrolla ner automatiskt
}

function setStatus(connected) {
  const s = document.getElementById("status");
  s.textContent = connected ? "● Ansluten" : "● Ej ansluten";
  s.className = connected ? "on" : "off";
}

function connect() {
  if (ws) ws.close();
  ws = new WebSocket(document.getElementById("url").value);

  // De fyra händelserna en WebSocket har:
  ws.onopen    = ()  => { setStatus(true);  log("[ansluten till bryggan]"); };
  ws.onmessage = (e) => {
    if (e.data.startsWith("SENSOR ")) {             // #13: measurements twice a second: show, don't log
      document.getElementById("telemetry").textContent = e.data.slice(7);
    } else {
      log("Pi: " + e.data);                         // replies and status messages from the car
    }
  };
  ws.onclose   = ()  => { setStatus(false); log("[frånkopplad]"); };
  ws.onerror   = ()  => log("[fel – körs bridge.py?]");
}

function send(text) {
  if (!ws || ws.readyState !== WebSocket.OPEN) { log("[inte ansluten]"); return; }
  if (!text) return;
  ws.send(text);
  log("Du: " + text);
}

// Enter i textrutan skickar
document.getElementById("msg").addEventListener("keydown", (e) => {
  if (e.key === "Enter") send(e.target.value);
});

connect();   // försök ansluta direkt när sidan laddas

// #18: heartbeat. The car stops in manual mode if it hears nothing from the GUI for
// a second, so a lost laptop or wifi can't leave it driving.
setInterval(() => {
  if (ws && ws.readyState === WebSocket.OPEN)
    ws.send("ALIVE");                    // ws.send, not send(), so it isn't logged
}, 300);

let start = null;
let stop = null;

function updateNodeColors(start, stop) {
  document.querySelectorAll(".node").forEach(node => {
    const id = node.dataset.id;
    node.classList.toggle("start", id === start);
    node.classList.toggle("stop", id === stop);
  });
}
document.querySelectorAll(".node").forEach(node => {
  node.addEventListener("click", () => {
    const id = node.dataset.id;

    if (start === null || stop !== null) {
      start = id;
      stop = null;
    } else if (id !== start) {
      stop = id;
    }

    updateNodeColors(start, stop);
    updateStartButton();
  });
});


const startBtn = document.getElementById("start-btn");
const statusEl = document.getElementById("status");

// Start can only be pressed when connected and both a start and a stop are chosen
function updateStartButton() {
  const connected = statusEl.classList.contains("on");
  startBtn.disabled = !(connected && start !== null && stop !== null);
}

startBtn.addEventListener("click", () => {
  // The directions first, START last: START is what makes the car plan, so the
  // directions must already be there when it arrives (audit #2).
  for (const node of nodes) {
    if (node.id === start) {
      send(`START_PREVIOUS ${node.previous}`);
    } else if (node.id === stop) {
      send(`GOAL_PREVIOUS ${node.previous}`);
    }
  }
  send(`START ${start} ${stop}`);
});

// Re-check whenever the connection status changes (script.js switches its class on/off)
new MutationObserver(updateStartButton).observe(statusEl, { attributes: true, attributeFilter: ["class"] });

updateStartButton();


const modeToggle = document.getElementById('mode-toggle');

function applyMode() {
  // Unchecked = Manuell, checked = Auto
  document.body.classList.toggle('manual', !modeToggle.checked);
}

modeToggle.addEventListener('change', () => {
  applyMode();
  send(modeToggle.checked ? 'AUTO ON' : 'AUTO OFF');
});

applyMode();   // set the correct view on page load, without sending anything

// WASD (+ Space for stop) in manual mode
const keyMap = {
  KeyW:  '.up',
  KeyA:  '.left',
  KeyS:  '.down',
  KeyD:  '.right',
  Space: '.stop',
};

document.addEventListener('keydown', (e) => {
  if (!document.body.classList.contains('manual')) return;          // manual mode only
  if (e.target.matches('input:not([type=checkbox]), textarea')) return; // not while typing
  if (e.ctrlKey || e.metaKey || e.altKey) return;                    // let Ctrl+S etc. through

  const selector = keyMap[e.code];
  if (!selector) return;

  e.preventDefault();          // stop Space from scrolling or toggling the switch
  if (e.repeat) return;        // holding a key sends once, not 30 times a second

  const btn = document.querySelector('#manual-panel ' + selector);
  btn.classList.add('pressed');
  btn.click();                 // same command as clicking the button
});

document.addEventListener('keyup', (e) => {
  const selector = keyMap[e.code];
  if (selector) {
    document.querySelector('#manual-panel ' + selector).classList.remove('pressed');
  }
});

// ---- Camera calibration: talks straight to the camera's web server (stream_server.py) ----
const CAM_URL = "http://10.42.0.1:8000";
const TUNABLE = ["V_MAX", "S_MAX", "BH_MIN", "H_TOL", "S_MIN", "V_MIN"];
const tuneStatus = document.getElementById("tune-status");
const modeRadios = document.querySelectorAll('input[name="line-mode"]');

function showParams(params) {
  for (const name of TUNABLE) {
    const slider = document.getElementById(name);
    slider.value = params[name];
    slider.nextElementSibling.textContent = params[name];
  }
  // Only show the sliders that belong to the current line type
  for (const radio of modeRadios) radio.checked = radio.value === params.MODE;
  document.querySelectorAll("#tune-panel [data-mode]").forEach(group => {
    group.hidden = group.dataset.mode !== params.MODE;
  });
}

for (const radio of modeRadios) {
  radio.addEventListener("change", () => tune(`MODE=${radio.value}`));
}

async function tune(query = "") {
  try {
    const res = await fetch(`${CAM_URL}/tune?${query}`);
    showParams(await res.json());
    tuneStatus.textContent = query.includes("save") ? "Sparat ✔" :
                             query.includes("expose") ? "Exponering omräknad" : "";
  } catch {
    tuneStatus.textContent = "Når inte kameran (körs camera.py?)";
  }
}

let tuneTimer = null;
for (const name of TUNABLE) {
  const slider = document.getElementById(name);
  slider.addEventListener("input", () => {
    slider.nextElementSibling.textContent = slider.value;
    clearTimeout(tuneTimer);    // wait until the slider rests, so we don't send 50 requests
    tuneTimer = setTimeout(() => tune(`${name}=${slider.value}`), 100);
  });
}

// Only stream the mask while the panel is open, so the Pi doesn't encode it for nothing
const tunePanel = document.getElementById("tune-panel");
const maskImg = document.getElementById("mask-img");
tunePanel.addEventListener("toggle", () => {
  if (tunePanel.open) {
    maskImg.src = `${CAM_URL}/mask.mjpg`;
    tune();                     // fetch the current values
  } else {
    maskImg.removeAttribute("src");
  }
});
