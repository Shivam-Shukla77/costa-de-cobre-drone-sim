"""Live IP Telemetry Server & Ground Control Station for MICRO-QUAD // FPV ARENA.

Receives 20 Hz UDP telemetry packets from quad_game.exe on 127.0.0.1:14550,
serves a live tactical web dashboard on 0.0.0.0:8080 (LAN + localhost),
and forwards optional remote control commands to quad_game.exe on 127.0.0.1:14551.
"""

from collections import deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import socket
import threading
import time

UDP_RX_HOST = "127.0.0.1"
UDP_RX_PORT = 14550
UDP_CMD_HOST = "127.0.0.1"
UDP_CMD_PORT = 14551
HTTP_HOST = "0.0.0.0"
HTTP_PORT = 8080

STATE_LOCK = threading.Lock()
LATEST_TELEMETRY = None
LATEST_RAW = ""
LAST_SRC = ""
LAST_RX_WALL = 0.0
RX_COUNT = 0
HISTORY = deque(maxlen=160)
RECENT_PACKETS = deque(maxlen=16)


def detect_lan_ips():
    ips = ["127.0.0.1"]
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("8.8.8.8", 80))
        lan_ip = s.getsockname()[0]
        if lan_ip not in ips:
            ips.append(lan_ip)
    except OSError:
        pass
    finally:
        s.close()
    try:
        for ip in socket.gethostbyname_ex(socket.gethostname())[2]:
            if not ip.startswith("127.") and ip not in ips:
                ips.append(ip)
    except OSError:
        pass
    return ips


LAN_IPS = detect_lan_ips()


def udp_listener_loop():
    global LATEST_TELEMETRY, LATEST_RAW, LAST_SRC, LAST_RX_WALL, RX_COUNT
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.bind((UDP_RX_HOST, UDP_RX_PORT))
    sock.settimeout(0.5)
    print(f"UDP_RX_LISTENING: {UDP_RX_HOST}:{UDP_RX_PORT}", flush=True)

    while True:
        try:
            data, addr = sock.recvfrom(4096)
        except socket.timeout:
            continue
        except OSError:
            break

        raw = data.decode("utf-8", errors="replace").strip()
        try:
            pkt = json.loads(raw)
        except json.JSONDecodeError:
            continue

        now = time.time()
        with STATE_LOCK:
            LATEST_TELEMETRY = pkt
            LATEST_RAW = raw
            LAST_SRC = f"{addr[0]}:{addr[1]}"
            LAST_RX_WALL = now
            RX_COUNT += 1
            HISTORY.append({
                "t": now,
                "alt": pkt.get("alt", 0.0),
                "spd": pkt.get("spd", 0.0),
                "bat": pkt.get("bat", 100.0),
                "pos": pkt.get("pos", [0.0, 0.0, 0.0]),
            })
            RECENT_PACKETS.appendleft({
                "src": LAST_SRC,
                "raw": raw,
            })


DASHBOARD_HTML = """<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>MICRO-QUAD // IP TELEMETRY GCS</title>
<style>
  :root {
    --bg: #080d16;
    --card: rgba(15, 24, 38, 0.92);
    --border: rgba(56, 189, 248, 0.28);
    --cyan: #00dcff;
    --amber: #ffaa28;
    --mint: #3aeb96;
    --crimson: #ff465c;
    --text: #ebf4ff;
    --muted: #8ea6c4;
  }
  * { box-sizing: border-box; font-family: 'Segoe UI', Consolas, monospace; }
  body {
    margin: 0; padding: 18px; background: radial-gradient(circle at top, #101d32 0%, var(--bg) 70%);
    color: var(--text); min-height: 100vh;
  }
  .header {
    display: flex; flex-wrap: wrap; justify-content: space-between; align-items: center;
    padding: 14px 18px; border: 1px solid var(--border); background: var(--card);
    border-radius: 10px; margin-bottom: 16px; gap: 12px;
  }
  .title { font-size: 20px; font-weight: 700; letter-spacing: 1px; color: var(--cyan); }
  .ips { font-size: 13px; color: var(--muted); }
  .pill {
    display: inline-block; padding: 4px 10px; border-radius: 999px; font-size: 12px;
    font-weight: 700; border: 1px solid var(--border); background: rgba(0,220,255,0.1);
  }
  .grid {
    display: grid; grid-template-columns: repeat(auto-fit, minmax(310px, 1fr)); gap: 14px;
  }
  .card {
    border: 1px solid var(--border); background: var(--card); border-radius: 10px; padding: 14px;
  }
  .card h3 {
    margin: 0 0 10px 0; font-size: 13px; letter-spacing: 1.2px; color: var(--cyan);
    text-transform: uppercase; border-bottom: 1px solid rgba(255,255,255,0.08); padding-bottom: 6px;
  }
  .kv { display: flex; justify-content: space-between; padding: 4px 0; font-size: 14px; }
  .kv span:first-child { color: var(--muted); }
  .bar-wrap { margin: 7px 0; }
  .bar-label { display: flex; justify-content: space-between; font-size: 12px; margin-bottom: 3px; }
  .bar-track { height: 10px; background: rgba(255,255,255,0.08); border-radius: 5px; overflow: hidden; }
  .bar-fill { height: 100%; background: var(--cyan); transition: width 0.06s linear; }
  .motors { display: grid; grid-template-columns: repeat(4, 1fr); gap: 10px; align-items: end; height: 130px; padding-top: 10px; }
  .m-col { display: flex; flex-direction: column; align-items: center; height: 100%; justify-content: flex-end; }
  .m-track { width: 28px; height: 92px; background: rgba(255,255,255,0.08); border-radius: 4px; display: flex; align-items: flex-end; overflow: hidden; }
  .m-fill { width: 100%; background: linear-gradient(to top, var(--cyan), var(--mint)); }
  .m-lbl { font-size: 11px; color: var(--muted); margin-top: 4px; }
  canvas { width: 100%; height: 150px; background: rgba(6, 10, 18, 0.75); border-radius: 6px; border: 1px solid rgba(255,255,255,0.06); }
  .cmd-grid { display: grid; grid-template-columns: repeat(3, 1fr); gap: 8px; margin-top: 8px; }
  button {
    background: rgba(0, 220, 255, 0.14); color: var(--text); border: 1px solid var(--border);
    padding: 8px 10px; border-radius: 6px; cursor: pointer; font-weight: 600; font-size: 12px;
  }
  button:hover { background: rgba(0, 220, 255, 0.28); }
  button.warn { background: rgba(255, 70, 92, 0.18); border-color: rgba(255, 70, 92, 0.5); }
  pre {
    margin: 0; font-size: 11px; color: #9ad8ff; max-height: 150px; overflow-y: auto;
    background: rgba(6, 10, 18, 0.8); padding: 8px; border-radius: 6px; white-space: pre-wrap; word-break: break-all;
  }
</style>
</head>
<body>
  <div class="header">
    <div>
      <div class="title">MICRO-QUAD // LIVE IP TELEMETRY GCS</div>
      <div class="ips" id="endpoints">Loading endpoints...</div>
    </div>
    <div>
      <span class="pill" id="linkBadge">LINK: WAITING</span>
      <span class="pill" id="modeBadge">MODE: --</span>
      <span class="pill" id="seqBadge">SEQ: 0</span>
    </div>
  </div>

  <div class="grid">
    <div class="card">
      <h3>Flight Telemetry</h3>
      <div class="kv"><span>Altitude</span><strong id="alt">0.00 m</strong></div>
      <div class="kv"><span>Speed</span><strong id="spd">0.00 m/s</strong></div>
      <div class="kv"><span>Position (X, Y, Z)</span><strong id="pos">0.00, 0.00, 0.00</strong></div>
      <div class="kv"><span>Attitude (P / R / Y)</span><strong id="att">0.0 / 0.0 / 0.0 deg</strong></div>
      <div class="kv"><span>RF Link (RSSI / LQ)</span><strong id="rf">-- dBm / --%</strong></div>
      <div class="bar-wrap">
        <div class="bar-label"><span>Battery</span><span id="batTxt">100%</span></div>
        <div class="bar-track"><div class="bar-fill" id="batBar" style="width:100%;background:var(--mint)"></div></div>
      </div>
      <div class="bar-wrap">
        <div class="bar-label"><span>Hull Integrity</span><span id="hullTxt">100%</span></div>
        <div class="bar-track"><div class="bar-fill" id="hullBar" style="width:100%;background:var(--cyan)"></div></div>
      </div>
    </div>

    <div class="card">
      <h3>Artificial Horizon & Motor Mixer</h3>
      <div style="display:flex; gap:14px; align-items:center;">
        <svg id="horizon" width="130" height="130" viewBox="-60 -60 120 120" style="background:#07101c;border-radius:50%;border:1px solid var(--border);flex-shrink:0;">
          <g id="horizonGrp">
            <rect x="-120" y="-120" width="240" height="120" fill="#133a5e"/>
            <rect x="-120" y="0" width="240" height="120" fill="#3a2514"/>
            <line x1="-100" y1="0" x2="100" y2="0" stroke="#00dcff" stroke-width="2"/>
          </g>
          <path d="M-16,0 L-5,0 L0,5 L5,0 L16,0" fill="none" stroke="#ffaa28" stroke-width="2.5"/>
        </svg>
        <div class="motors" style="flex:1;">
          <div class="m-col"><div class="m-track"><div class="m-fill" id="m0" style="height:0%"></div></div><div class="m-lbl" id="m0t">M1 0%</div></div>
          <div class="m-col"><div class="m-track"><div class="m-fill" id="m1" style="height:0%"></div></div><div class="m-lbl" id="m1t">M2 0%</div></div>
          <div class="m-col"><div class="m-track"><div class="m-fill" id="m2" style="height:0%"></div></div><div class="m-lbl" id="m2t">M3 0%</div></div>
          <div class="m-col"><div class="m-track"><div class="m-fill" id="m3" style="height:0%"></div></div><div class="m-lbl" id="m3t">M4 0%</div></div>
        </div>
      </div>
    </div>

    <div class="card">
      <h3>Altitude & Speed Oscilloscope</h3>
      <canvas id="scope" width="420" height="150"></canvas>
    </div>

    <div class="card">
      <h3>Arena Radar (Top-Down X/Z)</h3>
      <canvas id="radar" width="420" height="150"></canvas>
    </div>

    <div class="card">
      <h3>Remote IP Uplink (UDP 127.0.0.1:14551)</h3>
      <div style="font-size:12px; color:var(--muted);">Send direct flight commands to quad_game.exe over UDP:</div>
      <div class="cmd-grid">
        <button onclick="sendCmd('THROTTLE=0.9')">CLIMB +</button>
        <button onclick="sendCmd('PITCH=-0.5 THROTTLE=0.1')">PITCH FWD</button>
        <button onclick="sendCmd('YAW=0.6 THROTTLE=0.1')">YAW LEFT</button>
        <button onclick="sendCmd('ROLL=0.5 THROTTLE=0.1')">ROLL LEFT</button>
        <button onclick="sendCmd('BRAKE=1')">HOVER BRAKE</button>
        <button onclick="sendCmd('ROLL=-0.5 THROTTLE=0.1')">ROLL RIGHT</button>
        <button onclick="sendCmd('THROTTLE=-0.7')">DESCEND -</button>
        <button onclick="sendCmd('PITCH=0.5 THROTTLE=0.1')">PITCH BACK</button>
        <button class="warn" onclick="sendCmd('RELEASE')">RELEASE KEYBOARD</button>
      </div>
      <div id="cmdAck" style="margin-top:8px; font-size:12px; color:var(--mint);"></div>
    </div>

    <div class="card">
      <h3>Raw UDP Telemetry Packets</h3>
      <pre id="rawLog">Waiting for packets on UDP 127.0.0.1:14550...</pre>
    </div>
  </div>

<script>
const MODES = ["DISARMED", "STABILIZE HOVER", "SPORT ANGLE", "ACRO RATE", "AI PATROL"];

async function sendCmd(cmd) {
  const res = await fetch('/api/cmd', {
    method: 'POST',
    headers: {'Content-Type': 'application/json'},
    body: JSON.stringify({cmd})
  });
  const data = await res.json();
  document.getElementById('cmdAck').textContent = `Sent to ${data.target}: "${cmd}"`;
}

function drawScope(hist) {
  const c = document.getElementById('scope');
  const ctx = c.getContext('2d');
  ctx.clearRect(0, 0, c.width, c.height);
  if (!hist || hist.length < 2) return;
  ctx.strokeStyle = 'rgba(255,255,255,0.08)';
  for (let y = 30; y < c.height; y += 30) { ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(c.width, y); ctx.stroke(); }

  const plot = (fn, maxV, color) => {
    ctx.strokeStyle = color; ctx.lineWidth = 2; ctx.beginPath();
    hist.forEach((p, idx) => {
      const x = (idx / Math.max(1, hist.length - 1)) * c.width;
      const y = c.height - Math.min(1, Math.max(0, fn(p) / maxV)) * (c.height - 16) - 8;
      if (idx === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
    });
    ctx.stroke();
  };
  plot(p => p.alt, 15.0, '#00dcff');
  plot(p => p.spd, 25.0, '#ffaa28');
  plot(p => (p.bat / 100.0) * 10.0, 10.0, '#3aeb96');
  ctx.fillStyle = '#00dcff'; ctx.font = '11px monospace'; ctx.fillText('ALT(m)', 8, 14);
  ctx.fillStyle = '#ffaa28'; ctx.fillText('SPD(m/s)', 70, 14);
  ctx.fillStyle = '#3aeb96'; ctx.fillText('BAT(%)', 148, 14);
}

function drawRadar(hist, latest) {
  const c = document.getElementById('radar');
  const ctx = c.getContext('2d');
  ctx.clearRect(0, 0, c.width, c.height);
  const cx = c.width / 2, cy = c.height / 2, scale = 1.1;
  ctx.strokeStyle = 'rgba(0,220,255,0.2)';
  [25, 50].forEach(r => { ctx.beginPath(); ctx.arc(cx, cy, r * scale, 0, Math.PI * 2); ctx.stroke(); });
  if (hist && hist.length > 1) {
    ctx.strokeStyle = 'rgba(0,220,255,0.45)'; ctx.lineWidth = 1.5; ctx.beginPath();
    hist.forEach((p, i) => {
      const px = cx + p.pos[0] * scale, py = cy + p.pos[2] * scale;
      if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
    });
    ctx.stroke();
  }
  if (latest && latest.pos) {
    const px = cx + latest.pos[0] * scale, py = cy + latest.pos[2] * scale;
    ctx.fillStyle = '#ffaa28'; ctx.beginPath(); ctx.arc(px, py, 5, 0, Math.PI * 2); ctx.fill();
  }
}

async function poll() {
  try {
    const res = await fetch('/api/telemetry');
    const d = await res.json();
    document.getElementById('endpoints').textContent =
      `HTTP Dashboard: ${d.httpEndpoints.join('  |  ')}   •   UDP Stream: ${d.udpRx}`;

    const pkt = d.latest;
    const online = d.ageSec < 1.5;
    const lb = document.getElementById('linkBadge');
    lb.textContent = online ? `LINK: LIVE (${d.rxCount} pkts)` : 'LINK: IDLE / WAITING';
    lb.style.color = online ? 'var(--mint)' : 'var(--amber)';

    if (pkt) {
      const mIdx = pkt.mode ?? 0;
      document.getElementById('modeBadge').textContent =
        `${pkt.armed ? 'ARMED' : 'SAFE'} • ${MODES[mIdx] || 'MODE ' + mIdx}`;
      document.getElementById('seqBadge').textContent = `SEQ: ${pkt.seq}`;
      document.getElementById('alt').textContent = `${pkt.alt.toFixed(2)} m`;
      document.getElementById('spd').textContent = `${pkt.spd.toFixed(2)} m/s`;
      document.getElementById('pos').textContent = pkt.pos.map(v => v.toFixed(2)).join(', ');
      document.getElementById('att').textContent = pkt.att.map(v => v.toFixed(1)).join(' / ') + ' deg';
      document.getElementById('rf').textContent = `${pkt.rssi.toFixed(1)} dBm / ${pkt.lq.toFixed(0)}%`;

      document.getElementById('batTxt').textContent = `${pkt.bat.toFixed(1)}%`;
      const batBar = document.getElementById('batBar');
      batBar.style.width = `${Math.max(0, Math.min(100, pkt.bat))}%`;
      batBar.style.background = pkt.bat < 25 ? 'var(--crimson)' : 'var(--mint)';

      document.getElementById('hullTxt').textContent = `${pkt.hull.toFixed(1)}%`;
      document.getElementById('hullBar').style.width = `${Math.max(0, Math.min(100, pkt.hull))}%`;

      (pkt.mot || [0,0,0,0]).forEach((m, i) => {
        const pct = Math.round(Math.max(0, Math.min(1, m)) * 100);
        document.getElementById('m' + i).style.height = pct + '%';
        document.getElementById('m' + i + 't').textContent = `M${i+1} ${pct}%`;
      });

      const pitchPx = Math.max(-35, Math.min(35, pkt.att[0] * 1.1));
      const rollDeg = -pkt.att[1];
      document.getElementById('horizonGrp').setAttribute(
        'transform', `rotate(${rollDeg.toFixed(1)}) translate(0, ${pitchPx.toFixed(1)})`
      );
      drawScope(d.history);
      drawRadar(d.history, pkt);
    }

    if (d.recentPackets && d.recentPackets.length > 0) {
      document.getElementById('rawLog').textContent =
        d.recentPackets.map(p => `[${p.src}] ${p.raw}`).join('\\n');
    }
  } catch (e) {}
}

setInterval(poll, 60);
poll();
</script>
</body>
</html>
"""


class GcsHandler(BaseHTTPRequestHandler):
    def log_message(self, format, *args):
        return

    def _send_json(self, code, payload):
        body = json.dumps(payload).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path == "/" or self.path.startswith("/index"):
            body = DASHBOARD_HTML.encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return

        if self.path == "/api/telemetry":
            now = time.time()
            with STATE_LOCK:
                payload = {
                    "latest": LATEST_TELEMETRY,
                    "ageSec": (now - LAST_RX_WALL) if LAST_RX_WALL > 0 else 999.0,
                    "rxCount": RX_COUNT,
                    "udpRx": f"{UDP_RX_HOST}:{UDP_RX_PORT}",
                    "udpCmd": f"{UDP_CMD_HOST}:{UDP_CMD_PORT}",
                    "httpEndpoints": [f"http://{ip}:{HTTP_PORT}" for ip in LAN_IPS],
                    "history": list(HISTORY),
                    "recentPackets": list(RECENT_PACKETS),
                }
            self._send_json(200, payload)
            return

        self.send_error(404)

    def do_POST(self):
        if self.path == "/api/cmd":
            length = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(length).decode("utf-8", errors="replace")
            try:
                body = json.loads(raw)
                cmd = str(body.get("cmd", "")).strip()
            except json.JSONDecodeError:
                cmd = raw.strip()
            if cmd:
                s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                try:
                    s.sendto(cmd.encode("utf-8"), (UDP_CMD_HOST, UDP_CMD_PORT))
                finally:
                    s.close()
            self._send_json(200, {"ok": True, "cmd": cmd, "target": f"{UDP_CMD_HOST}:{UDP_CMD_PORT}"})
            return

        self.send_error(404)


def main():
    t = threading.Thread(target=udp_listener_loop, daemon=True)
    t.start()

    server = ThreadingHTTPServer((HTTP_HOST, HTTP_PORT), GcsHandler)
    for ip in LAN_IPS:
        print(f"GCS_HTTP_READY: http://{ip}:{HTTP_PORT}", flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
