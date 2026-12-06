// The head's device console page: status, following people, radar, head
// actions, and links to the body's console and the Pi's control panel. It
// works without the Pi (everything comes from the head's own /api/*).
// Same look as the body's console (the shared SpectraLab stylesheet).
#pragma once

#include <pgmspace.h>

static const char kHeadPage[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>StackChan Head</title>
<link rel="icon" type="image/svg+xml" href="data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'%3E%3Crect width='100' height='100' rx='20' fill='%230B1B4D'/%3E%3Crect x='14.5' y='31.5' width='71' height='39' rx='19.5' fill='none' stroke='%237FE6B3' stroke-width='5.5'/%3E%3Ccircle cx='36' cy='51' r='10' fill='%237FE6B3'/%3E%3Ccircle cx='41' cy='47.5' r='4' fill='%230B1B4D'/%3E%3Ccircle cx='64' cy='51' r='10' fill='%237FE6B3'/%3E%3Ccircle cx='69' cy='47.5' r='4' fill='%230B1B4D'/%3E%3C/svg%3E">
<link rel="stylesheet" href="/style.css">
<style>
  #plot { width: 100%; max-width: 520px; aspect-ratio: 13 / 8; display: block; margin: 8px auto;
          border-radius: 12px; background: rgba(127,127,127,0.08); }
  .row2 { display: flex; gap: 10px; flex-wrap: wrap; }
  .row2 .button { flex: 1 1 180px; margin-top: 0; }
  label.check { display: flex; gap: 10px; align-items: center; margin: 10px 0; }
  label.check input { width: auto; margin: 0; }
  .sl-nav a.ext::after { content: " \2197"; }
</style>
<script>
/* theme (as on the body's console) */
/* Colours: Auto (follows the system), Light or Dark. The button cycles through them; the choice is
   remembered in this browser ("theme"; an older "light" or "dark" still counts). */
var THEMES = ["auto", "light", "dark"];
var THEME_LABELS = { auto: "\u25D0 Auto", light: "\u2600\uFE0F Light", dark: "\uD83C\uDF19 Dark" };

function themeChoice() {
    var t = null;
    try { t = localStorage.getItem("theme"); } catch (e) {}
    return THEMES.indexOf(t) >= 0 ? t : "auto";
}

function applyTheme() {
    var choice = themeChoice();
    var dark = choice === "dark" || (choice === "auto" && window.matchMedia &&
               window.matchMedia("(prefers-color-scheme: dark)").matches);
    document.body.classList.toggle("dark-mode", dark);
    document.documentElement.style.colorScheme = dark ? "dark" : "light";
    var b = document.getElementById("themeToggle");
    if (b) { b.textContent = THEME_LABELS[choice]; b.title = "Colours: " + choice + " (tap to change)"; }
}

function toggleTheme() {
    var next = THEMES[(THEMES.indexOf(themeChoice()) + 1) % THEMES.length];
    try { localStorage.setItem("theme", next); } catch (e) {}
    applyTheme();
}

document.addEventListener("DOMContentLoaded", applyTheme);
if (window.matchMedia) {  // Auto follows the system as it changes
    var themeQuery = window.matchMedia("(prefers-color-scheme: dark)");
    if (themeQuery.addEventListener) themeQuery.addEventListener("change", applyTheme);
}

/* M1.4: "log in first" (the login ended, or Log out everywhere): to the login page, back here after. */
(function () {
  var plain = window.fetch.bind(window);
  window.fetch = function (url, opts) {
    return plain(url, opts).then(function (r) {
      if (r.status === 401) location.assign("/login?next=" + encodeURIComponent(location.pathname));
      return r;
    });
  };
})();

function $(id) { return document.getElementById(id); }
function row(label, value) { return label + ": " + (value === undefined || value === "" || value === null ? "—" : value); }
function msg(text, kind) { var m = $("msg"); m.textContent = text; m.className = "flash-stats" + (kind ? " " + kind : ""); }

var FACES = { above: 350, level: 0, below: -350 };
var STATES = { no_target: "nobody in view", acquired: "someone new", following: "following",
               temporarily_lost: "lost for a moment", reacquiring: "found again", released: "they left" };
var last = null;

/* Robot navigation: this head, the body's console, the Pi's control panel. */
function renderNav(s) {
  var nav = $("slNav"), items = [{ href: "/", label: "Head", here: true },
                                 { href: "/wifi-setup.html", label: "Network", own: true }];
  if (s && s.links && s.links.body) items.push({ href: s.links.body, label: "Body" });
  if (s && s.links && s.links.panel) items.push({ href: s.links.panel, label: "Control panel" });
  items.push({ href: "/logout", label: "Log out", own: true });
  var key = JSON.stringify(items);
  if (nav.dataset.key === key) return;
  nav.dataset.key = key;
  nav.innerHTML = "";
  items.forEach(function (it) {
    var a = document.createElement("a");
    a.href = it.href; a.textContent = it.label;
    a.className = "sl-nav-link" + (it.here ? " active" : it.own ? "" : " ext");
    nav.appendChild(a);
  });
}

function showPairing(s) {
  $("pairState").textContent = s.paired
    ? "Paired with the Pi: TLS link, one login for all three pages" +
      (s.auth === "shared" ? "" : " (login settings not received yet)") +
      (s.ca_fingerprint ? "\nRobot CA SHA-256 " + s.ca_fingerprint : "")
    : s.pairing_code ? "Waiting for Accept on Companion Control (Settings), code " + s.pairing_code
    : "Not paired: the head asks the Pi when it connects. Until then only the OTA password logs in.";
}

function showStatus(s) {
  last = s;
  renderNav(s);
  showPairing(s);
  if (s.board) { document.title = s.board; document.querySelectorAll("[data-board]").forEach(function (e) { e.textContent = s.board; }); }
  var pi = s.websocket ? "connected" + (s.rtt_ms >= 0 ? " (" + s.rtt_ms + " ms)" : "") : "not connected";
  $("status").textContent = [
    row("Firmware", s.firmware),
    row("Network", (s.wifi ? "Wi-Fi " + s.ip + " (" + s.rssi + " dBm)" : "Wi-Fi not connected")),
    row("Pi", s.pi_host + " · " + pi),
    row("Head", s.owner + " · yaw " + s.head.yaw + "°, pitch " + s.head.pitch + "° · servos " + (s.torque ? "on" : "limp")),
    row("Face", s.mood + (s.idle && s.idle !== "awake" ? " \u00b7 " + s.idle : "")),
    row("Memory", Math.round(s.free_heap / 1024) + " KB free"),
    row("Uptime", Math.round(s.uptime_ms / 1000) + " s")
  ].join("\n");

  var a = s.attention;
  if (document.activeElement !== $("follow")) $("follow").checked = a.enabled;
  if (document.activeElement !== $("faces")) {
    var preset = Object.keys(FACES).filter(function (k) { return FACES[k] === a.face_rise_mm; })[0];
    var custom = $("faces").querySelector('option[value="custom"]');
    custom.hidden = !!preset;
    custom.textContent = (a.face_rise_mm > 0 ? "+" : "") + Math.round(a.face_rise_mm / 10) + " cm from the eyes";
    $("faces").value = preset || "custom";
  }
  var where = a.x_mm === undefined ? "" : " at " + (Math.hypot(a.x_mm, a.y_mm) / 1000).toFixed(1) + " m, " +
      Math.abs(a.yaw_deg).toFixed(0) + "° to its " + (a.yaw_deg >= 0 ? "right" : "left");
  $("followState").textContent = (a.enabled ? "On: " : "Off: ") + (STATES[a.state] || a.state) + where +
      (a.ghosts ? " · " + a.ghosts + " reflection spot(s) ignored" : "");

  var r = s.radar, c = s.radar_cal;
  $("radarText").textContent = [
    row("Radar", r.status + " · " + r.hz + " Hz · " + r.valid + " frames, " + r.invalid + " invalid · from the " + r.source),
    row("Calibration", c.calibrated
      ? "left/right " + (c.x_sign === 1 ? "normal" : "flipped") + ", turned " + Math.abs(c.aim_deg) + "° to the " +
        (c.aim_deg >= 0 ? "left" : "right") + ", " + Math.abs(c.offset_x_mm / 10).toFixed(0) + " cm " +
        (c.offset_x_mm >= 0 ? "right" : "left") + " / " + Math.abs(c.offset_y_mm / 10).toFixed(0) + " cm " +
        (c.offset_y_mm >= 0 ? "in front" : "behind") + " of the head"
      : "not calibrated (run it from the body: ≡ Menu → Calibrate)")
  ].join("\n");
  drawPlot(s);
}

function drawPlot(s) {
  var cv = $("plot"), g = cv.getContext("2d");
  var W = cv.width = cv.clientWidth * (window.devicePixelRatio || 1);
  var H = cv.height = cv.clientHeight * (window.devicePixelRatio || 1);
  var range = 4000, k = Math.min(W / (2 * range), (H - 20) / range);
  var cx = W / 2, cy = H - 12, px = function (x) { return cx + x * k; }, py = function (y) { return cy - y * k; };
  var dark = document.body.classList.contains("dark-mode");
  var fg = dark ? "#cfd8e3" : "#334", grid = dark ? "rgba(255,255,255,0.15)" : "rgba(0,0,0,0.12)";
  g.clearRect(0, 0, W, H);
  g.strokeStyle = grid; g.fillStyle = fg; g.font = (11 * (window.devicePixelRatio || 1)) + "px system-ui";
  for (var m = 1; m <= 4; m++) {
    g.beginPath(); g.arc(cx, cy, m * 1000 * k, Math.PI, 2 * Math.PI); g.stroke();
    g.fillText(m + " m", cx + 4, py(m * 1000) + 12);
  }
  g.beginPath(); g.moveTo(cx, cy); g.lineTo(cx, py(range)); g.stroke();       /* straight ahead */
  g.fillStyle = "#4A90D9"; g.fillRect(cx - 8, cy - 2, 16, 8);                  /* the robot */
  (s.targets || []).forEach(function (t) {
    g.beginPath(); g.arc(px(t.x), py(t.y), 7, 0, 2 * Math.PI);
    g.fillStyle = dark ? "#9fb3c8" : "#667"; g.fill();
  });
  var a = s.attention;
  if (a.x_mm !== undefined) {
    g.beginPath(); g.arc(px(a.x_mm), py(a.y_mm), 15, 0, 2 * Math.PI);
    g.strokeStyle = "#2ecc71"; g.lineWidth = 3; g.stroke(); g.lineWidth = 1;
  }
}

function load() {
  fetch("/api/status").then(function (r) { return r.json(); }).then(showStatus)
    .catch(function () { $("status").textContent = "The head does not answer."; });
}

function post(path, body, done) {
  fetch(path, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) })
    .then(function (r) { return r.text().then(function (t) { msg(t, r.ok ? "" : "error"); if (done) done(); load(); }); })
    .catch(function (e) { msg(e.message, "error"); });
}

document.addEventListener("DOMContentLoaded", function () {
  renderNav(null);
  $("follow").onchange = function (e) {
    if (e.target.checked && !confirm("Follow people? The head will turn by itself whenever someone is in view.")) {
      e.target.checked = false; return;
    }
    post("/api/track", { enabled: e.target.checked }); e.target.blur();
  };
  $("faces").onchange = function (e) {
    if (e.target.value !== "custom") post("/api/track", { face_rise_mm: FACES[e.target.value] });
    e.target.blur();
  };
  $("btnForgetPi").onclick = function () {
    if (confirm("Forget the Pi? The head pairs again: accept it on Companion Control with the code on its screen.")) {
      post("/api/pair/forget", {});
    }
  };
  $("btnAuto").onclick = function () { post("/api/head", { action: "auto" }); };
  $("btnAhead").onclick = function () { post("/api/head", { action: "ahead" }); };
  $("btnSleep").onclick = function () { post("/api/head", { action: "sleep" }); };
  $("btnSelftest").onclick = function () {
    if (confirm("Run the servo self-test? The head moves left, right and up. Keep fingers clear.")) post("/api/head", { action: "selftest" });
  };
  load();
  setInterval(load, 700);
});
</script>
</head>
<body>
<button class="button theme-toggle" id="themeToggle" onclick="toggleTheme()" title="Toggle dark / light mode">Dark Mode</button>
<div class="wifi-setup-container">
  <h1><img alt="" width="36" height="36" style="vertical-align:middle;margin-right:10px;border-radius:22%" src="data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'%3E%3Crect width='100' height='100' rx='20' fill='%230B1B4D'/%3E%3Crect x='14.5' y='31.5' width='71' height='39' rx='19.5' fill='none' stroke='%237FE6B3' stroke-width='5.5'/%3E%3Ccircle cx='36' cy='51' r='10' fill='%237FE6B3'/%3E%3Ccircle cx='41' cy='47.5' r='4' fill='%230B1B4D'/%3E%3Ccircle cx='64' cy='51' r='10' fill='%237FE6B3'/%3E%3Ccircle cx='69' cy='47.5' r='4' fill='%230B1B4D'/%3E%3C/svg%3E"><span data-board>StackChan Head</span></h1>
  <nav class="sl-nav" id="slNav"></nav>
  <p>Head of the JFG3rd AI Companion (M5Stack CoreS3)</p>

  <h2>Status</h2>
  <div class="flash-stats" id="status" style="white-space: pre-line; text-align: left;">loading&hellip;</div>

  <hr style="margin: 24px 0;">
  <h2>Follow people</h2>
  <label class="check"><input type="checkbox" id="follow"> The head turns to the nearest person by itself (saved on the head)</label>
  <label><strong>People's faces are:</strong></label>
  <select id="faces">
    <option value="above">above the robot's eyes (robot on a table, people standing or sitting up)</option>
    <option value="level">level with its eyes</option>
    <option value="below">below its eyes (robot on a shelf)</option>
    <option value="custom" hidden>custom</option>
  </select>
  <div class="flash-stats" id="followState" style="text-align: left;"></div>

  <hr style="margin: 24px 0;">
  <h2>Radar</h2>
  <canvas id="plot"></canvas>
  <p style="text-align:center; margin-top:0;"><small>Top view in the robot's directions (+ = its right); grey = people seen, green ring = the one it attends to</small></p>
  <div class="flash-stats" id="radarText" style="white-space: pre-line; text-align: left;"></div>

  <hr style="margin: 24px 0;">
  <h2>Head</h2>
  <div class="row2">
    <button class="button btn-save" id="btnAuto">&#8634; Back to following</button>
    <button class="button btn-info" id="btnAhead">Look straight ahead</button>
    <button class="button btn-test" id="btnSelftest">Servo self-test</button>
    <button class="button btn-info" id="btnSleep">Fall asleep now</button>
  </div>
  <div class="flash-stats" id="msg" style="margin-top: 12px;"></div>

  <hr style="margin: 24px 0;">
  <h2>Pi pairing &amp; login</h2>
  <div class="flash-stats" id="pairState" style="white-space: pre-line; text-align: left;">&hellip;</div>
  <button class="button btn-info" id="btnForgetPi" title="Erase the Pi's CA and this head's certificate">Forget the Pi</button>

  <footer>
    <p class="disclaimer"><span data-board>StackChan Head</span> &mdash; JFG3rd-AI-Companion</p>
    <p class="disclaimer"><a href="https://github.com/JFG3rd/JFG3rd-AI-Companion" target="_blank" rel="noopener">GitHub</a> &middot; Apache&nbsp;2.0</p>
  </footer>
</div>
</body>
</html>
)HTML";
