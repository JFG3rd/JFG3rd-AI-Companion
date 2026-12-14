// Companion Control: talks to the Pi over one WebSocket (see web/server.py).
// Buttons and sliders send the same command lines as the terminal console.
"use strict";

const EMOTIONS = ["neutral", "happy", "sad", "surprised", "curious", "thinking", "sleepy", "excited", "angry"];
const $ = (id) => document.getElementById(id);

let ws = null;
let refusals = 0;
let nextId = 1;

// ------------------------------------------------------------------ link

function connect() {
  const proto = location.protocol === "https:" ? "wss" : "ws";
  ws = new WebSocket(`${proto}://${location.host}/ws`);  // the login cookie comes along (M1.4)
  ws.binaryType = "blob";  // binary messages: the camera's live view frames (JPEG)
  let opened = false;
  ws.onopen = () => {
    opened = true;
    refusals = 0;
    pill("pillLink", "panel connected", "ok");
    if (currentPage === "logs" && !logData) loadLogs();  // the page opened on Logs
    if (currentPage === "settings") hwShow();
  };
  ws.onclose = (ev) => {
    // Logged out (everywhere), or refused before opening (the login ended): to the login page.
    if (ev.code === 4001 || (!opened && ++refusals >= 2)) {
      pill("pillLink", "log in again…", "bad");
      setTimeout(() => location.assign(`/login?next=${encodeURIComponent(location.pathname + location.hash)}`), 800);
      return;
    }
    if (camLiveOn) camLiveStop(false);  // the view went with the link
    pill("pillLink", "panel reconnecting…", "bad");
    setTimeout(connect, 1500);
  };
  ws.onmessage = (ev) => {
    if (typeof ev.data !== "string") { camLiveFrame(ev.data); return; }
    const msg = JSON.parse(ev.data);
    if (msg.type === "result" && pending.has(msg.id)) {  // a question the page asked itself (ask)
      const cb = pending.get(msg.id);
      pending.delete(msg.id);
      cb(msg);
      return;
    }
    if (msg.type === "state") showState(msg);
    if (msg.type === "chat") onChat(msg);
    if (msg.type === "camera_live" && !msg.on && camLiveOn) {
      camLiveStop(false);
      $("camState").textContent = msg.why || "the live view ended";
    }
    if (msg.type === "result") logLine(msg.cmd || "", msg.text, msg.ok);
  };
}

// A typed message (not a console line) whose result the page reads itself.
function typed(payload, cb) {
  if (!ws || ws.readyState !== WebSocket.OPEN) { cb({ ok: false, text: "not connected to the Pi" }); return; }
  const id = nextId++;
  pending.set(id, cb);
  ws.send(JSON.stringify({ ...payload, id }));
}

// A console line whose answer the page reads itself instead of logging it.
const pending = new Map();
function ask(cmd, cb) {
  if (!ws || ws.readyState !== WebSocket.OPEN) return;
  const id = nextId++;
  pending.set(id, cb);
  ws.send(JSON.stringify({ id, cmd }));
}

function send(cmd) {
  if (!ws || ws.readyState !== WebSocket.OPEN) {
    logLine(cmd.replace(/^(claude key) (?!remove\b)\S+/i, "$1 ****"), "not connected to the Pi", false);
    return;
  }
  ws.send(JSON.stringify({ id: nextId++, cmd }));
}

function logLine(cmd, text, ok) {
  const log = $("log");
  const time = new Date().toLocaleTimeString();
  const entry = document.createElement("div");
  entry.className = ok ? "ok" : "err";
  entry.textContent = `${time}  ${cmd ? "> " + cmd + "\n" : ""}${text}`;
  log.prepend(entry);
  while (log.childElementCount > 80) log.lastElementChild.remove();
}

function pill(id, text, cls) {
  const el = $(id);
  el.textContent = text;
  el.className = "pill " + (cls || "");
}

// ------------------------------------------------------------------ state

// The menu's quick controls (volume, mute, privacy; the camera's buttons wait for the camera).
function showQuick(connected, b) {
  const vol = $("qVolume"), mute = $("qMute"), priv = $("qPrivacy");
  const has = connected && b.volume != null;
  mute.disabled = !has;
  vol.disabled = !has || !!b.muted;  // muted: the volume does nothing until the speaker is on again
  if (has && document.activeElement !== vol) {
    vol.value = b.volume;
    $("qVolumeOut").textContent = `${b.volume} %`;
  }
  if (!has) $("qVolumeOut").textContent = "–";
  const top = $("volumeMax");  // the speaker maximum (2026-12-07), from the body
  top.disabled = !connected || b.volume_max == null;
  if (b.volume_max != null && document.activeElement !== top) {
    top.value = b.volume_max;
    $("volumeMaxOut").textContent = b.volume_max;
  }
  mute.textContent = b.muted ? "🔇 Muted" : "Mute";
  mute.setAttribute("aria-pressed", b.muted ? "true" : "false");
  priv.disabled = !connected || !!b.privacy;  // the Pi may switch it on, only the red key switches it off
  priv.textContent = b.privacy ? "🔴 Privacy on" : "Privacy";
  priv.classList.toggle("alert", !!b.privacy);
  priv.title = b.privacy ? "Privacy is on: press the red key on the body to switch it off"
    : "Privacy on: the robot stops listening. Only the red key on the body switches it off again.";
}

function setupQuick() {
  $("qVolume").oninput = (e) => ($("qVolumeOut").textContent = `${e.target.value} %`);
  $("qVolume").onchange = (e) => { send(`volume ${e.target.value}`); e.target.blur(); };
  $("qMute").onclick = () => send(`mute ${$("qMute").getAttribute("aria-pressed") === "true" ? "off" : "on"}`);
  $("qPrivacy").onclick = () => {
    if (confirm("Switch privacy on? The robot stops listening. Only the red key on the body switches it off again.")) {
      send("privacy on");
    }
  };
}

// The body camera's buttons: the menu's, the workspace's (2026-12-04).
// The live view comes through the Pi (2026-12-05): JPEGs as binary messages on this page's WebSocket;
// the camera's key never reaches the browser.
let camLiveOn = false;
let camFrameUrl = null;
let camState = { body: null, head: null, privacy: false };  // the last status, for the camera choice
const camWhich = () => $("camWhich").value;  // "body" | "head" (2026-12-06)

function camLiveFrame(blob) {
  if (!camLiveOn) return;
  const url = URL.createObjectURL(blob.type ? blob : new Blob([blob], { type: "image/jpeg" }));
  const v = $("camView");
  v.src = url;
  v.hidden = false;
  if (camFrameUrl) URL.revokeObjectURL(camFrameUrl);
  camFrameUrl = url;
}

function camLiveStop(tell = true) {
  if (tell && camLiveOn && ws && ws.readyState === WebSocket.OPEN) ws.send(JSON.stringify({ type: "camera_live", on: false }));
  camLiveOn = false;
  const v = $("camView");
  v.removeAttribute("src");
  v.hidden = true;
  if (camFrameUrl) { URL.revokeObjectURL(camFrameUrl); camFrameUrl = null; }
  $("camLive").textContent = "▶ Live view";
}

function showCamera(body, head, privacy) {
  camState = { body, head, privacy };
  const isHead = camWhich() === "head";
  const cam = isHead ? head : body;
  const bodyOk = !!(body && body.available) && !privacy;
  const ok = !!(cam && cam.available) && !privacy;
  const where = isHead ? "head" : "body";
  const why = !cam || !cam.available ? `No camera on the ${where} (or the ${where} is offline)` : "Privacy is on: the camera is off";
  $("camState").textContent = !cam || !cam.available ? "no camera" : privacy ? "privacy on: off"
    : `${cam.sensor} · ${cam.pictures} photo${cam.pictures === 1 ? "" : "s"} this run`;
  if (!ok && camLiveOn) camLiveStop();
  const sel = $("camSize");
  const sizes = (cam && cam.sizes) || [];
  if (sel.dataset.key !== sizes.join(",")) {
    sel.dataset.key = sizes.join(",");
    sel.replaceChildren(...sizes.map((s) => Object.assign(document.createElement("option"), { value: s, textContent: s.replace("x", " × ") })));
  }
  if (document.activeElement !== sel && cam && cam.size) sel.value = cam.size;
  sel.disabled = isHead || !sizes.length;
  const cd = $("camCountdown");
  cd.disabled = isHead;  // the head has no viewfinder
  if (document.activeElement !== cd && body) cd.value = String(body.countdown ?? 3);
  $("camWhat").textContent = isHead ? "What do you see?" : "What is this?";
  // The menu's and the workspace's buttons stay on the body camera; the card's follow the choice.
  for (const id of ["qWhat", "qScan", "chatCamera"]) {
    const b = $(id);
    if (!b) continue;
    b.disabled = !bodyOk || b.dataset.busy === "1";
  }
  for (const id of ["camLive", "camSnap", "camWhat", "camScan"]) {
    const b = $(id);
    b.disabled = !ok || b.dataset.busy === "1" || (isHead && id === "camScan");
    b.title = !ok ? why : CAM_TIPS[id][isHead ? 1 : 0];
  }
  showEyeContact(head && head.eye_contact, isHead);
}

// Eye contact (M9 slice 2): the Pi's face finder; the boxes over the Head live view.
function showEyeContact(ec, isHead) {
  $("camView").style.aspectRatio = isHead ? "4 / 3" : "";  // the head's picture is 4:3 (the boxes must fit it)
  const on = $("eyeOn");
  if (!ec) { on.disabled = true; $("eyeState").textContent = "no face finder"; return; }
  on.disabled = false;
  if (document.activeElement !== on) on.checked = !!ec.enabled;
  const head = ec.head || {};
  const steer = head.active ? ` · steering ${head.yaw >= 0 ? "+" : ""}${head.yaw}° / ${head.pitch >= 0 ? "+" : ""}${head.pitch}°` : "";
  $("eyeState").textContent = !ec.enabled ? "off"
    : ec.running ? `looking · ${ec.fps} frames/s · ${ec.detect_ms} ms · ${ec.faces.length} face${ec.faces.length === 1 ? "" : "s"}${steer}`
    : ec.why;
  const boxes = $("camBoxes");
  const show = isHead && camLiveOn ? ec.faces || [] : [];
  boxes.replaceChildren(...show.map(([cx, cy, w, h]) => {
    const d = document.createElement("div");
    Object.assign(d.style, { left: `${(cx - w / 2) * 100}%`, top: `${(cy - h / 2) * 100}%`, width: `${w * 100}%`, height: `${h * 100}%` });
    return d;
  }));
}

// The camera card's buttons, for the body camera and for the head camera.
const CAM_TIPS = {
  camLive: ["A live picture from the body camera (~8 frames a second); stops when you close this page, after 5 minutes, or with privacy on",
            "A live picture from the head camera; stops when you close this page, after 5 minutes, or with privacy on"],
  camSnap: ["A photo from the body camera after the countdown (the viewfinder on the body), shown here",
            "A photo from the head camera, shown here"],
  camWhat: ["A photo from the body camera after the countdown; Claude says what it sees",
            "A photo from the head camera; Claude says what the robot sees"],
  camScan: ["A photo of a document after the countdown: the text on the Workspace page, a summary spoken",
            "Scan needs the body camera: choose Body above"],
};

function setupCamera() {
  const look = (id, what) => {
    const b = $(id);
    b.onclick = () => {
      b.dataset.busy = "1"; b.disabled = true;
      ask(`camera ${what}`, (r) => { b.dataset.busy = ""; logLine(`camera ${what}`, r.text, r.ok); });
    };
  };
  look("qWhat", "what");
  look("qScan", "scan");
  $("camWhat").onclick = () => {
    const b = $("camWhat"), what = camWhich() === "head" ? "head see" : "what";
    b.dataset.busy = "1"; b.disabled = true;
    ask(`camera ${what}`, (r) => { b.dataset.busy = ""; logLine(`camera ${what}`, r.text, r.ok); });
  };
  look("camScan", "scan");
  $("eyeOn").onchange = (e) => { send(`vision faces ${e.target.checked ? "on" : "off"}`); e.target.blur(); };
  $("camWhich").onchange = (e) => {
    if (camLiveOn) camLiveStop();
    showCamera(camState.body, camState.head, camState.privacy);
    e.target.blur();
  };
  $("camSnap").onclick = () => {
    if (!ws || ws.readyState !== WebSocket.OPEN) return;
    const b = $("camSnap");
    b.dataset.busy = "1"; b.disabled = true;
    const head = camWhich() === "head";
    $("camState").textContent = head ? "taking a picture…" : "aim at the body's screen: 3, 2, 1…";
    const id = nextId++;
    pending.set(id, (r) => {
      b.dataset.busy = "";
      if (!r.ok || !r.data) { $("camState").textContent = r.text; return; }
      if (camLiveOn) camLiveStop();
      const v = $("camView");
      v.src = r.data;
      v.hidden = false;
    });
    ws.send(JSON.stringify({ type: "camera_snap", id, camera: head ? "head" : "body" }));
  };
  $("camLive").onclick = () => {
    if (camLiveOn) { camLiveStop(); return; }
    if (!ws || ws.readyState !== WebSocket.OPEN) return;
    camLiveOn = true;
    ws.send(JSON.stringify({ type: "camera_live", on: true, camera: camWhich() }));
    $("camState").textContent = "live view starting…";
    $("camLive").textContent = "■ Stop live view";
  };
  window.addEventListener("pagehide", camLiveStop);
  $("camSize").onchange = (e) => { send(`camera size ${e.target.value}`); e.target.blur(); };
  $("camCountdown").onchange = (e) => { send(`camera countdown ${e.target.value}`); e.target.blur(); };
  $("chatCamera").onclick = () => {
    if (!ws || ws.readyState !== WebSocket.OPEN) return;
    if (chat.pics.length >= MAX_PICS) { $("chatState").textContent = `at most ${MAX_PICS} pictures per message`; return; }
    const b = $("chatCamera");
    b.dataset.busy = "1"; b.disabled = true;
    $("chatState").textContent = "taking a picture…";
    const id = nextId++;
    pending.set(id, (r) => {
      b.dataset.busy = "";
      if (r.ok && r.data) { chat.pics.push(r.data); showPics(); $("chatState").textContent = ""; }
      else $("chatState").textContent = r.text;
    });
    ws.send(JSON.stringify({ type: "camera_snap", id }));
  };
}

function showState(s) {
  const h = s.head, b = s.body;
  pill("pillHead", s.connected.head ? `head ${h.rtt_ms ?? "–"} ms` : "head offline", s.connected.head ? "ok" : "bad");
  pill("pillBody", s.connected.body ? `body ${b.rtt_ms ?? "–"} ms` : "body offline", s.connected.body ? "ok" : "bad");

  showPages(s.pages || {});
  showSecurity(s.security);
  showQuick(s.connected.body, b);
  showCamera(s.camera, s.head_camera, !!b.privacy);
  const idle = h.idle && h.idle !== "awake" ? ` · ${h.idle}` : "";
  $("headOwner").textContent = s.connected.head ? `${h.owner ?? ""} · torque ${h.torque ? "on" : "off"}${idle}` : "";
  const pose = h.pose || {};
  $("headLive").textContent = s.connected.head
    ? `reported pose: yaw ${fmt(pose.yaw_deg)}° pitch ${fmt(pose.pitch_deg)}°${h.selftest ? " · self-test running" : ""}`
    : "head not connected";

  const kv = $("bodyLive");
  kv.innerHTML = "";
  const rows = s.connected.body
    ? [["screen", b.screen], ["emotion", b.emotion], ["card", b.card || "–"], ["privacy", b.privacy ? "ON" : "off"],
       ["speaker", b.volume == null ? "–" : `${b.volume} %${b.muted ? " (muted)" : ""}`],
       ["fps", b.fps], ["last touch", b.last_touch || "–"], ["last key", b.last_button || "–"],
       ["network", `${b.net ?? "?"} ${b.ip ?? ""}`]]
    : [["status", "body not connected"]];
  for (const [k, v] of rows) {
    const dt = document.createElement("dt"); dt.textContent = k;
    const dd = document.createElement("dd"); dd.textContent = v ?? "–";
    kv.append(dt, dd);
  }

  const bar = $("statusBar"), shownBar = b.detail && b.detail.status_bar;
  bar.disabled = !s.connected.body || !shownBar;
  if (shownBar && document.activeElement !== bar) bar.value = shownBar;
  const shift = $("bodyShift"), shownShift = b.detail ? b.detail.shift : null;
  shift.disabled = !s.connected.body || shownShift == null;
  if (shownShift != null && document.activeElement !== shift && shift.dataset.saved !== String(shownShift)) {
    shift.value = shownShift;
    shift.dataset.saved = String(shownShift);
    $("bodyShiftOut").textContent = shownShift;
  }
  const heart = $("bodyHeart"), shownHeart = b.detail ? b.detail.heart : null;  // the heartbeat (2026-12-14)
  heart.disabled = !s.connected.body || typeof shownHeart !== "boolean";
  if (typeof shownHeart === "boolean" && heart.dataset.saved !== String(shownHeart)) {
    heart.checked = shownHeart;
    heart.dataset.saved = String(shownHeart);
  }
  document.querySelectorAll("input[data-body-shape]").forEach((el) => {  // the proportions (2026-12-12)
    const shown = b.detail ? b.detail[el.dataset.bodyShape] : null;
    el.disabled = !s.connected.body || shown == null;
    if (shown != null && document.activeElement !== el && el.dataset.saved !== String(shown)) {
      el.value = shown;
      el.dataset.saved = String(shown);
      $(`${el.id}Out`).textContent = shown;
    }
  });

  $("radarStatus").textContent = h.radar ? `${h.radar} ${fmt(h.radar_hz)} Hz · ${h.targets} target(s)` : "";
  if (currentPage === "radar") drawRadar(h, s.radar_cal);  // only while it is seen
  showOverview(s);
  showRadarCal(s.radar_cal, s.connected && s.connected.head);
  lastHeadStill = typeof h.still === "boolean" ? h.still : undefined;
  showAttention(h.attention, s.connected && s.connected.head);
  showVoice(s.voice || {});
  showListening(s.listen);
  showClaude(s.claude);
  showProfile(s.profile);
  showCosts(s.costs);
  showArchive(s.archive);
  setNumberIfIdle("weatherKeep", s.weather_keep_min);
  showWarnings(s.warnings, s.quiet);
  showSchedule(s.schedule);
  if (document.activeElement !== $("captions")) $("captions").checked = !!s.captions;
  if (s.caption_style && document.activeElement !== $("captionStyle")) $("captionStyle").value = s.caption_style;
}

let voiceState = null;

// ------------------------------------------------------------------ listening

const LISTEN_STATES = { idle: "ready", waiting: "waiting", listening: "listening…", thinking: "turning it into text…" };
const REPLY_NAMES = { off: "no replies", echo: "says it back", canned: "simple answers", claude: "Claude answers" };

let lastListen = null;

function showListening(l) {
  lastListen = l;
  if (!l) { $("listenState").textContent = "not running"; return; }
  const wake = l.mode === "wake" ? ` · say "${l.wake_phrase}"` : "";
  $("listenState").textContent = l.privacy ? "privacy on: not listening"
    : `${l.asking ? "Claude is thinking…" : LISTEN_STATES[l.state] || l.state} · ${l.mode}${wake}`
      + ` · ${REPLY_NAMES[l.reply] || l.reply} · speech model ${l.model}` + (l.error ? ` · ${l.error}` : "");
  for (const b of document.querySelectorAll("#listenModes button")) b.classList.toggle("on", b.dataset.mode === l.mode);
  for (const b of document.querySelectorAll("#listenReplies button")) b.classList.toggle("on", b.dataset.reply === l.reply);
  if (document.activeElement !== $("bargeIn")) $("bargeIn").checked = !!l.barge_in;
  for (const b of document.querySelectorAll("#listenFollow button")) b.classList.toggle("on", Number(b.dataset.follow) === (l.follow_up_s ?? 0));
  $("wakeNow").textContent = (l.wake_phrase || "–") + (l.wake_typed ? " (typed; Whisper listens for it)" : "");
  $("wakeLast").textContent = l.last_wake ? `Last woken ${l.last_wake}` : "";
  const t = l.training;
  $("wakeTrainStop").hidden = !(t && t.running);
  $("wakeTrainState").textContent = !t ? ""
    : t.running ? `Training "${t.phrase}": ${t.message || t.stage} (${t.pct ?? 0} %)`
    : t.stage === "done" ? `Trained "${t.phrase}": ${t.message.replace(/^done: /, "")}`
    : `Training "${t.phrase}" ${t.stage === "failed" ? t.message : "stopped at " + (t.message || t.stage)}`;
  const sel = $("wakeSel"), phrases = l.wake_phrases || [], pkey = JSON.stringify(phrases);
  if (sel.dataset.key !== pkey && document.activeElement !== sel) {
    sel.dataset.key = pkey;
    sel.replaceChildren(...phrases.map((p) => {
      const o = document.createElement("option");
      o.value = p.id;
      o.textContent = p.typed ? `${p.name} (typed)` : p.name;
      return o;
    }));
    sel.value = l.wake_model;
  }
  const touch = $("topTouch");
  touch.disabled = l.top_touch == null;
  if (l.top_touch != null && document.activeElement !== touch) {
    touch.value = l.top_touch;
    $("topTouchOut").textContent = l.top_touch;
  } else if (l.top_touch == null) $("topTouchOut").textContent = "– (head offline)";
  const list = $("listenHistory"), key = JSON.stringify(l.history);
  if (list.dataset.key === key) return;
  list.dataset.key = key;
  list.replaceChildren(...[...l.history].reverse().map((h) => {
    const li = document.createElement("li");
    const timing = (h.speech_s ? `${h.language}, ${h.speech_s} s of speech, ${h.stt_s} s to text` : h.language)
      + (h.claude_s != null ? `, Claude ${h.claude_s} s` : "") + (h.cost != null ? `, ${money(h.cost)}` : "");
    li.textContent = `${h.when} (${timing}): ${h.text}` + (h.reply ? `  → ${h.reply}` : "");
    return li;
  }));
}

function showClaude(c) {
  if (!c) { $("claudeState").textContent = "not set up"; return; }
  const model = (c.models || []).find((m) => m.id === c.model);
  $("claudeState").textContent = (c.key ? "ready" : "no API key") + (model ? ` · ${model.name}` : "")
    + (c.turns ? ` · ${c.turns} turns` : "") + (c.error ? ` · ${c.error}` : "");
  $("claudeKeyNow").textContent = c.key
    ? `set, ends in ${c.key.replace("…", "")}` + (c.key_source === "environment" ? " (from ANTHROPIC_API_KEY)" : "")
    : "not set";
  $("claudeKeyRemove").disabled = c.key_source !== "panel";
  $("claudeTest").textContent = c.last_test ? `Test: ${c.last_test}` : "";
  const l = c.last;
  $("claudeLast").textContent = l
    ? `Last answer ${l.when}: first words after ${l.first_s} s, ${l.total_s} s in all · ${l.input_tokens ?? "–"} tokens in`
      + ` (${l.cached_tokens ?? 0} cached), ${l.output_tokens ?? "–"} out`
      + (l.cost_usd != null ? ` · ${money(l.cost_usd)}` : "")
      + (l.tools && l.tools.length ? ` · used ${[...new Set(l.tools)].map((t) => t === "get_weather" ? "the weather" : t === "web_search" ? `web search ×${l.searches}` : t).join(", ")}` : "")
    : "";
  const src = $("claudeSources"), skey = JSON.stringify(l ? l.sources : []);
  if (src.dataset.key !== skey) {
    src.dataset.key = skey;
    src.replaceChildren(...((l && l.sources) || []).map((x) => {
      const li = document.createElement("li");
      const a = Object.assign(document.createElement("a"), { href: x.url, title: x.url, target: "_blank", rel: "noopener noreferrer", textContent: x.title || x.url });
      li.append("Source: ", a);
      return li;
    }));
  }
  if (document.activeElement !== $("claudeSearch")) $("claudeSearch").checked = !!c.web_search;
  if (document.activeElement !== $("claudeSmallTalk")) $("claudeSmallTalk").checked = !!c.small_talk;
  if (document.activeElement !== $("claudeEmotions")) $("claudeEmotions").checked = c.emotions !== false;
  if (document.activeElement !== $("claudeMode") && c.mode) $("claudeMode").value = c.mode;
  const sel = $("claudeModel"), key = JSON.stringify(c.models);
  if (sel.dataset.key !== key) {
    sel.dataset.key = key;
    sel.replaceChildren(...(c.models || []).map((m) => {
      const o = document.createElement("option");
      o.value = m.id;
      o.textContent = `${m.name} (${m.id})`;
      return o;
    }));
  }
  if (document.activeElement !== sel) sel.value = c.model;
}

function setupClaude() {
  const save = () => {
    const key = $("claudeKey").value.trim();
    if (!key) return;
    $("claudeKey").value = "";
    send(`claude key ${key}`);  // the Pi echoes it as "claude key ****"
  };
  $("claudeKeySave").onclick = save;
  $("claudeKey").onkeydown = (e) => { if (e.key === "Enter") { e.preventDefault(); save(); } };
  $("claudeKeyRemove").onclick = () => { if (confirm("Remove the saved API key from the Pi?")) send("claude key remove"); };
  $("claudeModel").onchange = (e) => { send(`claude model ${e.target.value}`); e.target.blur(); };
  $("claudeSearch").onchange = (e) => { send(`claude search ${e.target.checked ? "on" : "off"}`); e.target.blur(); };
  $("claudeMode").onchange = (e) => { send(`claude mode ${e.target.value}`); e.target.blur(); };
  $("claudeSmallTalk").onchange = (e) => { send(`claude smalltalk ${e.target.checked ? "on" : "off"}`); e.target.blur(); };
  $("bargeIn").onchange = (e) => { send(`listen bargein ${e.target.checked ? "on" : "off"}`); e.target.blur(); };
  $("claudeEmotions").onchange = (e) => { send(`claude emotions ${e.target.checked ? "on" : "off"}`); e.target.blur(); };
}

// ------------------------------------------------------------------ pages and the menu

const PAGES = ["home", "talk", "workspace", "robot", "radar", "settings", "logs", "console"];
let currentPage = "home";

function showPage(page) {
  if (!PAGES.includes(page)) page = "home";
  currentPage = page;
  for (const el of document.querySelectorAll(".page")) el.classList.toggle("shown", el.dataset.page === page);
  for (const a of document.querySelectorAll("#menu a")) {
    if (a.dataset.page === page) a.setAttribute("aria-current", "page");
    else a.removeAttribute("aria-current");
  }
  const shown = document.querySelector(`.page[data-page="${page}"]`);
  $("pageTitle").textContent = shown ? shown.dataset.title : "";
  document.title = `${shown ? shown.dataset.title + " · " : ""}Companion Control`;
  try { localStorage.setItem("page", page); } catch (e) { /* private window */ }
  openMenu(false);
}

function openMenu(open) {
  $("sidebar").classList.toggle("open", open);
  $("scrim").classList.toggle("open", open);
}

function setupPages() {
  let start = location.hash.slice(1);
  if (!start && location.pathname === "/workspace") start = "workspace";
  if (!start) {
    try { start = localStorage.getItem("page") || "home"; } catch (e) { start = "home"; }
  }
  window.addEventListener("hashchange", () => showPage(location.hash.slice(1)));
  $("menuToggle").onclick = () => openMenu(!$("sidebar").classList.contains("open"));
  $("scrim").onclick = () => openMenu(false);
  document.addEventListener("keydown", (e) => { if (e.key === "Escape") openMenu(false); });
  showPage(start);
}

// ------------------------------------------------------------------ the workspace (T5)

const chat = { conv: 0, turns: new Map(), pics: [], files: [], frame: 0, dirty: new Set() };
const MAX_PICS = 4;
const MAX_FILES = 3;
const MAX_FILE_BYTES = 8e6;
const MAX_TOTAL_BYTES = 15e6;
const DOC_TYPES = { pdf: "application/pdf", docx: "application/vnd.openxmlformats-officedocument.wordprocessingml.document",
  txt: "text/plain", md: "text/markdown", csv: "text/csv" };
const PIC_PX = 1568;  // the longest side Claude reads without shrinking it itself

function esc(text) {
  return text.replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);
}

function inlineMd(text) {
  // text is already escaped; only http(s) links become links
  return text
    .replace(/`([^`]+)`/g, "<code>$1</code>")
    .replace(/\*\*([^*]+)\*\*/g, "<b>$1</b>")
    .replace(/(^|[^*\w])\*([^*\s][^*]*)\*/g, "$1<i>$2</i>")
    .replace(/\[([^\]]+)\]\((https?:\/\/[^\s)]+)\)/g, '<a href="$2" title="$2" target="_blank" rel="noopener noreferrer">$1</a>');
}

// A small, safe markdown reader for Claude's written answers: paragraphs, headings, lists, code.
function renderMd(source) {
  const out = [];
  const lines = esc(source).split("\n");
  let para = [], list = null;
  const flushPara = () => { if (para.length) out.push(`<p>${inlineMd(para.join("<br>"))}</p>`); para = []; };
  const flushList = () => { if (list) out.push(`<${list.tag}>${list.items.map((i) => `<li>${inlineMd(i)}</li>`).join("")}</${list.tag}>`); list = null; };
  for (let i = 0; i < lines.length; i++) {
    const line = lines[i];
    if (/^\s*```/.test(line)) {
      flushPara(); flushList();
      const code = [];
      while (++i < lines.length && !/^\s*```/.test(lines[i])) code.push(lines[i]);
      out.push(`<pre><code>${code.join("\n")}</code></pre>`);
      continue;
    }
    const h = line.match(/^(#{1,6})\s+(.*)$/);
    const li = line.match(/^\s*(?:[-*•]|(\d+)[.)])\s+(.*)$/);
    if (h) { flushPara(); flushList(); out.push(`<h${h[1].length > 2 ? 4 : 3}>${inlineMd(h[2])}</h${h[1].length > 2 ? 4 : 3}>`); }
    else if (li) {
      flushPara();
      const tag = li[1] ? "ol" : "ul";
      if (!list || list.tag !== tag) { flushList(); list = { tag, items: [] }; }
      list.items.push(li[2]);
    } else if (!line.trim()) { flushPara(); flushList(); }
    else { flushList(); para.push(line); }
  }
  flushPara(); flushList();
  return out.join("");
}

function chatNearBottom() {
  const log = $("chatLog");
  return log.scrollHeight - log.scrollTop - log.clientHeight < 80;
}

function chatTurnEl(t) {
  const el = document.createElement("div");
  el.className = `msg ${t.role}`;
  el.id = `turn-${t.id}`;
  const meta = document.createElement("div");
  meta.className = "msg-meta";
  const body = document.createElement("div");
  body.className = "msg-body";
  el.append(meta, body);
  if (t.role === "user") {
    for (const src of t.images || []) el.insertBefore(Object.assign(document.createElement("img"), { src, alt: "picture" }), body);
    for (const name of t.files || []) el.insertBefore(Object.assign(document.createElement("div"), { className: "file-chip", textContent: `📄 ${name}` }), body);
  }
  chatFill(el, t);
  return el;
}

function chatFill(el, t) {
  const meta = el.querySelector(".msg-meta");
  const body = el.querySelector(".msg-body");
  if (t.role === "user") {
    meta.textContent = [t.when, t.source === "workspace" ? "written" : t.source === "voice" ? "said" : t.source].join(" · ");
    body.textContent = t.text;
    return;
  }
  meta.textContent = [t.when, t.model ? t.model.replace(/^claude-/, "") : "",
    t.cost != null ? money(t.cost) : "", t.interrupted ? "stopped" : "", t.error ? `error: ${t.error}` : ""]
    .filter(Boolean).join(" · ");
  if (!t.busy && t.text) {
    const copy = Object.assign(document.createElement("button"), { textContent: "Copy", title: "Copy this answer" });
    copy.onclick = () => copyText(t.text, copy);
    meta.append(copy);
  }
  el.classList.toggle("error", Boolean(t.error));
  body.innerHTML = t.text ? renderMd(t.text) : t.busy ? "<p>…</p>" : "";
  body.classList.toggle("typing", Boolean(t.busy));
  const old = el.querySelector(".msg-src");
  if (old) old.remove();
  if (t.sources && t.sources.length) {
    const src = document.createElement("div");
    src.className = "msg-src";
    src.append("Sources: ");
    t.sources.forEach((s, i) => {
      if (i) src.append(", ");
      src.append(Object.assign(document.createElement("a"),
        { href: s.url, title: s.url, textContent: s.title || s.url, target: "_blank", rel: "noopener noreferrer" }));
    });
    el.append(src);
  }
}

function chatRedraw() {
  chat.frame = 0;
  const stick = chatNearBottom();
  for (const id of chat.dirty) {
    const t = chat.turns.get(id), el = document.getElementById(`turn-${id}`);
    if (t && el) chatFill(el, t);
  }
  chat.dirty.clear();
  if (stick) $("chatLog").scrollTop = $("chatLog").scrollHeight;
}

function chatTouch(id) {
  chat.dirty.add(id);
  if (!chat.frame) chat.frame = requestAnimationFrame(chatRedraw);
}

function chatStateLine() {
  const busy = [...chat.turns.values()].some((t) => t.busy);
  $("chatState").textContent = busy ? "Claude is writing…" : chat.turns.size ? `${chat.turns.size} messages` : "nothing yet";
  $("chatSend").disabled = busy;
}

function onChat(m) {
  const log = $("chatLog");
  if (m.op === "reset") {
    chat.conv = m.conv;
    chat.turns.clear();
    log.replaceChildren();
    for (const t of m.turns) { chat.turns.set(t.id, t); log.append(chatTurnEl(t)); }
    log.scrollTop = log.scrollHeight;
  } else if (m.conv !== chat.conv) {
    return;  // an event of a conversation this page has not seen start: the next reset brings it
  } else if (m.op === "add") {
    const stick = chatNearBottom();
    chat.turns.set(m.turn.id, m.turn);
    log.append(chatTurnEl(m.turn));
    if (stick || m.turn.role === "user") log.scrollTop = log.scrollHeight;
  } else if (m.op === "delta") {
    const t = chat.turns.get(m.id);
    if (t) { t.text += m.text; chatTouch(m.id); }
  } else if (m.op === "done") {
    const t = chat.turns.get(m.id);
    if (t) { Object.assign(t, m, { busy: false }); delete t.op; chatTouch(m.id); }
  }
  chatStateLine();
}

function loadPicture(file) {
  // Made smaller here (JPEG, at most PIC_PX on the longest side): less to send and to pay for.
  return new Promise((resolve, reject) => {
    const url = URL.createObjectURL(file);
    const img = new Image();
    img.onload = () => {
      const k = Math.min(1, PIC_PX / Math.max(img.naturalWidth, img.naturalHeight));
      const c = Object.assign(document.createElement("canvas"),
        { width: Math.round(img.naturalWidth * k), height: Math.round(img.naturalHeight * k) });
      const g = c.getContext("2d");
      g.fillStyle = "#fff";
      g.fillRect(0, 0, c.width, c.height);
      g.drawImage(img, 0, 0, c.width, c.height);
      URL.revokeObjectURL(url);
      resolve(c.toDataURL("image/jpeg", 0.85));
    };
    img.onerror = () => { URL.revokeObjectURL(url); reject(new Error("not a picture this browser can read")); };
    img.src = url;
  });
}

function readBase64(file) {
  return new Promise((resolve, reject) => {
    const r = new FileReader();
    r.onload = () => resolve(String(r.result).slice(String(r.result).indexOf(",") + 1));
    r.onerror = () => reject(new Error(`${file.name}: could not be read`));
    r.readAsDataURL(file);
  });
}

function docType(file) {
  const ext = (file.name.split(".").pop() || "").toLowerCase();
  return DOC_TYPES[ext] || (Object.values(DOC_TYPES).includes(file.type) ? file.type : null);
}

async function addFiles(files) {
  const say = (t) => { $("chatState").textContent = t; };
  for (const f of files) {
    if (f.type.startsWith("image/")) {
      if (chat.pics.length >= MAX_PICS) { say(`at most ${MAX_PICS} pictures per message`); continue; }
      try { chat.pics.push(await loadPicture(f)); } catch (e) { say(e.message); }
      continue;
    }
    const kind = docType(f);
    if (!kind) { say(`${f.name}: pictures, PDF, Word (.docx) or text files only`); continue; }
    if (chat.files.length >= MAX_FILES) { say(`at most ${MAX_FILES} documents per message`); continue; }
    if (f.size > MAX_FILE_BYTES) { say(`${f.name} is larger than ${MAX_FILE_BYTES / 1e6} MB`); continue; }
    if (chat.files.reduce((n, x) => n + x.size, 0) + f.size > MAX_TOTAL_BYTES) { say(`together larger than ${MAX_TOTAL_BYTES / 1e6} MB`); continue; }
    try { chat.files.push({ name: f.name, media_type: kind, size: f.size, data: await readBase64(f) }); } catch (e) { say(e.message); }
  }
  showPics();
}

function showPics() {
  const pics = chat.pics.map((src, i) => {
    const d = Object.assign(document.createElement("div"), { className: "chat-pic" });
    const x = Object.assign(document.createElement("button"), { textContent: "×", title: "Remove this picture" });
    x.onclick = () => { chat.pics.splice(i, 1); showPics(); };
    d.append(Object.assign(document.createElement("img"), { src, alt: "picture" }), x);
    return d;
  });
  const docs = chat.files.map((f, i) => {
    const d = Object.assign(document.createElement("div"), { className: "chat-pic file-chip", textContent: `📄 ${f.name} (${fileSize(f.size)})` });
    const x = Object.assign(document.createElement("button"), { textContent: "×", title: "Remove this document" });
    x.onclick = () => { chat.files.splice(i, 1); showPics(); };
    d.append(x);
    return d;
  });
  $("chatPics").replaceChildren(...pics, ...docs);
}

function chatSend() {
  const text = $("chatText").value.trim();
  if (!text && !chat.pics.length && !chat.files.length) return;
  if (!ws || ws.readyState !== WebSocket.OPEN) { $("chatState").textContent = "not connected to the Pi"; return; }
  const images = chat.pics.map((d) => ({ media_type: "image/jpeg", data: d.slice(d.indexOf(",") + 1) }));
  const id = nextId++;
  pending.set(id, (r) => { if (!r.ok) $("chatState").textContent = r.text; });
  const files = chat.files.map(({ name, media_type, data }) => ({ name, media_type, data }));
  ws.send(JSON.stringify({ type: "chat", id, text, images, files, speak: $("chatSpeak").checked, lang: $("chatLang").value }));
  $("chatText").value = "";
  chat.pics = [];
  chat.files = [];
  showPics();
}

function setupChat() {
  const remember = (el, key, prop) => {
    try { const v = localStorage.getItem(key); if (v !== null) el[prop] = prop === "checked" ? v === "1" : v; } catch (e) { /* private window */ }
    el.onchange = () => { try { localStorage.setItem(key, prop === "checked" ? (el.checked ? "1" : "0") : el.value); } catch (e) { /* */ } };
  };
  remember($("chatSpeak"), "chatSpeak", "checked");
  remember($("chatLang"), "chatLang", "value");
  $("chatSend").onclick = chatSend;
  $("chatStop").onclick = () => { if (ws && ws.readyState === WebSocket.OPEN) ws.send(JSON.stringify({ type: "chat_stop", id: nextId++ })); };
  $("chatText").addEventListener("keydown", (e) => {
    if (e.key === "Enter" && !e.shiftKey && !e.isComposing) { e.preventDefault(); chatSend(); }
  });
  $("chatText").addEventListener("paste", (e) => {
    const files = [...(e.clipboardData ? e.clipboardData.files : [])];
    if (files.length) { e.preventDefault(); addFiles(files); }
  });
  $("chatAddPic").onclick = () => $("chatFile").click();
  $("chatFile").onchange = () => { addFiles([...$("chatFile").files]); $("chatFile").value = ""; };
  const drop = $("chatDrop");
  drop.addEventListener("dragover", (e) => { e.preventDefault(); drop.classList.add("drag"); });
  drop.addEventListener("dragleave", () => drop.classList.remove("drag"));
  drop.addEventListener("drop", (e) => {
    e.preventDefault();
    drop.classList.remove("drag");
    addFiles([...e.dataTransfer.files]);
  });
}

// ------------------------------------------------------------------ colours: Auto, Light, Dark

function applyTheme(choice) {
  if (choice === "light" || choice === "dark") document.documentElement.dataset.theme = choice;
  else delete document.documentElement.dataset.theme;
  for (const b of document.querySelectorAll("#themeSwitch button")) {
    b.setAttribute("aria-pressed", String(b.dataset.themeSet === (choice || "auto")));
  }
}

function setupTheme() {
  let saved = "auto";
  try { saved = localStorage.getItem("theme") || "auto"; } catch (e) { /* private window */ }
  applyTheme(saved);
  for (const b of document.querySelectorAll("#themeSwitch button")) {
    b.onclick = () => {
      try { localStorage.setItem("theme", b.dataset.themeSet); } catch (e) { /* private window */ }
      applyTheme(b.dataset.themeSet);
    };
  }
}

// ------------------------------------------------------------------ home: the overview

let overviewCount = null;

function showOverview(s) {
  const listen = s.listen || {}, claude = s.claude || {}, costs = s.costs, b = s.body || {};
  const modes = { haiku: "Haiku, Opus on “think harder”", auto: "Auto (Haiku, Opus when needed)", fixed: "always one model" };
  const rows = [
    ["head", s.connected && s.connected.head ? "connected" : "offline"],
    ["body", s.connected && s.connected.body ? "connected" : "offline"],
    ["listening", listen.privacy ? "privacy on: not listening" : `${listen.mode || "–"} · replies ${listen.reply || "–"}`],
    ["Claude", claude.key ? `${modes[claude.mode] || claude.mode || ""}${claude.small_talk ? " · small talk" : ""}` : "no API key (Settings)"],
    ["costs", costs ? `today ${money(costs.today)}` + (costs.credit != null ? ` · about ${money(costs.left)} left` : "") : "–"],
  ];
  const kv = $("ovFacts"), key = JSON.stringify(rows);
  if (kv.dataset.key !== key) {
    kv.dataset.key = key;
    kv.replaceChildren(...rows.flatMap(([k, v]) => [
      Object.assign(document.createElement("dt"), { textContent: k }),
      Object.assign(document.createElement("dd"), { textContent: v }),
    ]));
  }
  $("ovState").textContent = b.privacy ? "privacy on" : "";
  const count = s.archive ? s.archive.count : null;
  if (count !== overviewCount) {
    overviewCount = count;
    ask("archive search", (msg) => {
      let entries = [];
      try { entries = JSON.parse(msg.text).archive || []; } catch (e) { return; }
      const list = $("ovAnswers");
      list.replaceChildren(...entries.slice(0, 3).map(archiveEntry));
      if (!entries.length) list.append(Object.assign(document.createElement("li"), { textContent: "No answers kept yet." }));
    });
  }
}

// ------------------------------------------------------------------ archive (T4)

let archiveQuery = "", archiveLast = null, archiveCount = null;

// Copy text: the clipboard API needs https, so on the panel's plain http the old way.
function copyText(text, button) {
  const done = () => { const t = button.textContent; button.textContent = "Copied"; setTimeout(() => (button.textContent = t), 1200); };
  if (navigator.clipboard && window.isSecureContext) {
    navigator.clipboard.writeText(text).then(done, () => {});
    return;
  }
  const area = Object.assign(document.createElement("textarea"), { value: text });
  area.style.position = "fixed"; area.style.opacity = "0";
  document.body.append(area);
  area.select();
  try { if (document.execCommand("copy")) done(); } catch (e) { /* nothing to do */ }
  area.remove();
}

function attachmentLinks(e) {
  // The pictures and documents kept with a workspace question: pictures small, a click opens them.
  const box = Object.assign(document.createElement("div"), { className: "archive-files" });
  for (const f of e.attachments) {
    const href = `/archive-file/${e.id}/${f.n}`;
    const link = Object.assign(document.createElement("a"), { href, target: "_blank", rel: "noopener", title: f.name });
    if (f.media_type.startsWith("image/")) {
      link.append(Object.assign(document.createElement("img"), { src: href, alt: f.name, loading: "lazy" }));
    } else {
      link.className = "file-chip";
      link.textContent = `📄 ${f.name} (${fileSize(f.size)})`;
    }
    box.append(link);
  }
  return box;
}

function fileSize(n) {
  return n >= 1e6 ? `${(n / 1e6).toFixed(1)} MB` : `${Math.max(1, Math.round(n / 1e3))} kB`;
}

function archiveEntry(e) {
  const li = document.createElement("li");
  const meta = document.createElement("div");
  meta.className = "archive-meta";
  meta.textContent = [e.when, e.lang, e.source !== "voice" ? e.source : "", e.model || "",
    e.cost != null ? money(e.cost) : "", e.tools && e.tools.length ? e.tools.join(", ") : "",
    e.interrupted ? "interrupted" : ""].filter(Boolean).join(" · ");
  const q = Object.assign(document.createElement("div"), { className: "archive-q", textContent: e.question });
  const a = Object.assign(document.createElement("div"), { className: "archive-a", textContent: e.answer });
  li.append(meta, q);
  if (e.attachments && e.attachments.length) li.append(attachmentLinks(e));
  li.append(a);
  if (e.sources && e.sources.length) {
    const src = document.createElement("div");
    src.className = "archive-src";
    src.append("Sources: ");
    e.sources.forEach((x, i) => {
      if (i) src.append(" · ");
      src.append(Object.assign(document.createElement("a"), { href: x.url, title: x.url, target: "_blank", rel: "noopener noreferrer", textContent: x.title || x.url }));
    });
    li.append(src);
  }
  const actions = document.createElement("div");
  actions.className = "archive-actions";
  const both = smallButton("Copy", () => copyText(`${e.question}\n\n${e.answer}`, both), "Question and answer");
  const only = smallButton("Copy answer", () => copyText(e.answer, only), "Only the answer");
  actions.append(both, only, sureButton("Delete", () => { send(`archive delete ${e.id}`); li.remove(); },
    "Delete this question and answer from the archive (asks Sure? first)"));
  li.append(actions);
  return li;
}

function archiveLoad(query, more) {
  const cmd = more && archiveLast ? `archive more ${archiveLast} ${query}` : `archive search ${query}`;
  ask(cmd.trim(), (msg) => {
    let entries = [];
    try { entries = JSON.parse(msg.text).archive || []; } catch (e) { return; }
    const list = $("archiveList");
    if (!more) list.replaceChildren();
    if (!entries.length && !more) {
      list.append(Object.assign(document.createElement("li"), { textContent: query ? "Nothing found." : "No answers kept yet." }));
    }
    entries.forEach((e) => list.append(archiveEntry(e)));
    archiveLast = entries.length ? entries[entries.length - 1].id : archiveLast;
    $("archiveMore").hidden = entries.length < 50;
  });
}

function showArchive(a) {
  if (!a) { $("archiveState").textContent = "not set up"; return; }
  $("archiveState").textContent = `${a.count} answers${a.on ? "" : " · off"}`;
  if (document.activeElement !== $("archiveOn")) $("archiveOn").checked = !!a.on;
  setNumberIfIdle("archiveKeep", a.keep_days);
  // New answers show by themselves while no search is shown.
  if (a.count !== archiveCount) {
    archiveCount = a.count;
    if (!archiveQuery) archiveLoad("", false);
  }
}

function setupArchive() {
  const find = () => { archiveQuery = $("archiveSearch").value.trim(); archiveLast = null; archiveLoad(archiveQuery, false); };
  $("archiveFind").onclick = find;
  $("archiveSearch").onkeydown = (e) => { if (e.key === "Enter") find(); };
  $("archiveAll").onclick = () => { $("archiveSearch").value = ""; find(); };
  $("archiveMore").onclick = () => archiveLoad(archiveQuery, true);
  $("archiveOn").onchange = (e) => { send(`archive ${e.target.checked ? "on" : "off"}`); e.target.blur(); };
  $("archiveKeep").onchange = (e) => { if (e.target.value !== "") send(`archive keep ${Math.round(e.target.value)}`); };
  const clear = sureButton("Delete all", () => { send("archive clear"); $("archiveList").replaceChildren(); },
    $("archiveClear").title);
  clear.id = "archiveClear";
  $("archiveClear").replaceWith(clear);
}

// ------------------------------------------------------------------ costs (M6)

function money(x) {
  if (x == null) return "–";
  return x !== 0 && Math.abs(x) < 0.01 ? `${(x * 100).toFixed(2)}¢` : `$${x.toFixed(2)}`;
}

function setNumberIfIdle(id, value) {
  const el = $(id), v = value == null ? "" : String(value);
  if (document.activeElement !== el && el.dataset.saved !== v) { el.value = v; el.dataset.saved = v; }
}

function showCosts(c) {
  if (!c) { $("costState").textContent = "not counted"; return; }
  const which = { day: "today's budget", month: "this month's budget", credit: "the credit", low: "credit low" }[c.which] || "";
  $("costState").textContent = c.level === "over" ? `${which} used up` : c.level === "near" ? `near ${which}` : "";
  $("costState").className = c.level === "ok" ? "" : `cost-${c.level}`;
  $("costLine").textContent = `Today ${money(c.today)}` + (c.day_budget ? ` of ${money(c.day_budget)}` : "")
    + ` · this month ${money(c.month)}` + (c.month_budget ? ` of ${money(c.month_budget)}` : "")
    + (c.credit != null ? ` · about ${money(c.left)} left (of ${money(c.credit)} entered ${c.credit_since})` : " · credit not entered");
  setNumberIfIdle("costCredit", c.credit);
  setNumberIfIdle("costDay", c.day_budget);
  setNumberIfIdle("costMonth", c.month_budget);
  setNumberIfIdle("costWarn", c.warn_below);
  if (document.activeElement !== $("costLimit")) $("costLimit").value = c.limit_action;
  if (document.activeElement !== $("costBody")) $("costBody").value = c.body;
}

function setupCosts() {
  const amount = (id) => { const v = $(id).value.trim(); return v === "" ? "off" : v; };
  $("costCreditSet").onclick = () => send(`cost credit ${amount("costCredit")}`);
  $("costBudgetSave").onclick = () => { send(`cost budget day ${amount("costDay")}`); send(`cost budget month ${amount("costMonth")}`); };
  $("costLimit").onchange = (e) => { send(`cost limit ${e.target.value}`); e.target.blur(); };
  $("costWarn").onchange = (e) => { if (e.target.value !== "") send(`cost warn ${e.target.value}`); };
  $("costBody").onchange = (e) => { send(`cost body ${e.target.value}`); e.target.blur(); };
  $("weatherKeep").onchange = (e) => { if (e.target.value !== "") send(`weather keep ${Math.round(e.target.value)}`); };
  $("warnOn").onchange = (e) => send(`weather warnings ${e.target.checked ? "on" : "off"}`);
  $("warnLevel").onchange = (e) => { send(`weather warnings level ${e.target.value}`); e.target.blur(); };
  $("warnTest").onclick = () => send("weather warnings test");
  const quiet = () => { if ($("quietFrom").value && $("quietTo").value) send(`quiet ${$("quietFrom").value} ${$("quietTo").value}`); };
  $("quietFrom").onchange = quiet;
  $("quietTo").onchange = quiet;
}

// Official weather warnings and the quiet hours (2026-12-08)
function showWarnings(w, quiet) {
  if (w) {
    if (document.activeElement !== $("warnOn")) $("warnOn").checked = !!w.enabled;
    if (document.activeElement !== $("warnLevel")) $("warnLevel").value = w.level;
    const now = (w.active || []).map((a) => `⚠ ${a.event} (${a.severity}) ${a.span ? a.span.en : ""}`);
    $("warnNow").textContent = !w.enabled ? "Warnings off."
      : now.length ? now.join(" · ") : `No warning at this level (${w.service}).`;
  }
  if (quiet) {
    if (document.activeElement !== $("quietFrom")) $("quietFrom").value = quiet[0].padStart(5, "0");
    if (document.activeElement !== $("quietTo")) $("quietTo").value = quiet[1].padStart(5, "0");
  }
}

// ------------------------------------------------------------------ timers, alarms, reminders (2026-12-08)

const KIND_ICON = { timer: "⏲", alarm: "⏰", reminder: "🔔" };

function leftText(sec) {
  sec = Math.max(0, sec);
  const h = Math.floor(sec / 3600), m = Math.floor((sec % 3600) / 60), x = sec % 60;
  return h ? `${h}:${String(m).padStart(2, "0")}:${String(x).padStart(2, "0")}` : `${m}:${String(x).padStart(2, "0")}`;
}

function showSchedule(sc) {
  if (!sc) return;
  const list = $("remList"), key = JSON.stringify(sc.items.map((i) => [i.id, i.due, i.ringing, i.kind === "timer" ? i.left_s : 0]));
  $("remCount").textContent = sc.items.length ? `${sc.items.length}` : "";
  if (list.dataset.key !== key) {
    list.dataset.key = key;
    list.replaceChildren(...sc.items.map((i) => {
      const li = document.createElement("li");
      const span = document.createElement("span");
      const when = i.kind === "timer" ? `${leftText(i.left_s)} left` : i.when;
      span.textContent = `${KIND_ICON[i.kind] || ""} ${when}${i.text ? " — " + i.text : ""}${i.ringing ? "  (ringing)" : ""}`;
      if (i.ringing) span.style.fontWeight = "600";
      li.append(span, smallButton("Delete", () => send(`remind cancel ${i.id}`), `Cancel this ${i.kind}`));
      return li;
    }));
    if (!sc.items.length) list.replaceChildren(Object.assign(document.createElement("li"), { textContent: "Nothing set." }));
  }
  $("remMissed").textContent = (sc.missed || []).length
    ? "Not answered: " + sc.missed.map((m) => `${m.when} ${m.text || m.kind}`).join(" · ") : "";
}

function setupSchedule() {
  const add = () => {
    const kind = $("remKind").value, text = $("remText").value.replace(/\|/g, " ").trim();
    let when = $("remWhen").value.replace(/\|/g, " ").trim();
    if (!when) { $("remWhen").focus(); return; }
    if (kind === "reminder" && !text) { $("remText").focus(); return; }
    const rep = $("remRepeat").value;
    if (kind === "timer" && /^\d+(\.\d+)?$/.test(when)) when = `+${when}`;
    if (rep === "weekly") when = `weekly ${$("remDay").value} ${when}`;
    else if (rep !== "none") when = `${rep} ${when}`;
    send(`remind add ${kind} ${when}${text ? " | " + text : ""}`);
    $("remText").value = ""; $("remWhen").value = "";
  };
  $("remAdd").onclick = add;
  $("remWhen").onkeydown = (e) => { if (e.key === "Enter") add(); };
  $("remRepeat").onchange = (e) => { $("remDay").hidden = e.target.value !== "weekly"; };
  $("remKind").onchange = (e) => {
    $("remWhen").placeholder = e.target.value === "timer" ? "Minutes, e.g. 10" : "When: 20:00, +20, tomorrow at 8";
    $("remRepeat").disabled = e.target.value === "timer";
  };
  $("remDone").onclick = () => send("remind done");
}

// ------------------------------------------------------------------ profile (T1)

function setIfIdle(id, value) {
  const el = $(id);
  if (document.activeElement !== el && el.dataset.saved !== value) { el.value = value; el.dataset.saved = value; }
}

function smallButton(label, onclick, title) {
  const b = document.createElement("button");
  b.textContent = label;
  if (title) b.title = title;
  b.onclick = onclick;
  return b;
}

// A button that asks "Sure?" on the first tap and acts on the second (no browser dialogs:
// some browsers, e.g. VS Code's, block them).
function sureButton(label, act, title) {
  const b = smallButton(label, () => {
    if (b.dataset.armed) { act(); return; }
    b.dataset.armed = "1";
    b.textContent = "Sure?";
    setTimeout(() => { delete b.dataset.armed; b.textContent = label; }, 3000);
  }, title);
  return b;
}

function textInput(value, maxlength, placeholder) {
  const i = Object.assign(document.createElement("input"), { type: "text", value, maxLength: maxlength, placeholder, title: placeholder });
  return i;
}

// Edit a list row in place: inputs, Save and Cancel; Enter saves, Escape cancels.
function editRow(li, inputs, save, rerender) {
  const ok = smallButton("Save", () => { if (save(inputs.map((i) => i.value.replace(/[|]/g, " ").replace(/\s+/g, " ").trim())) !== false) rerender(); },
    "Save the change (Enter)");
  const cancel = smallButton("Cancel", rerender, "Keep it as it was (Escape)");
  li.classList.add("editing");
  li.replaceChildren(...inputs, ok, cancel);
  for (const i of inputs) i.onkeydown = (e) => { if (e.key === "Enter") ok.click(); if (e.key === "Escape") cancel.click(); };
  inputs[0].focus();
}

let lastProfile = null;
function redrawProfile() {
  $("profPlaces").dataset.key = ""; $("profNotes").dataset.key = "";
  showProfile(lastProfile);
}

function showProfile(p) {
  lastProfile = p;
  if (!p) { $("profileState").textContent = "not set up"; return; }
  setIfIdle("profName", p.name);
  setIfIdle("profLangs", p.languages);
  setIfIdle("profAbout", p.about);
  const here = p.places.find((x) => x.id === p.here);
  $("profileState").textContent = here ? `at ${here.name}` : "";
  $("profNet").textContent = p.network ? `this network: ${p.network}.x` : "no network";
  $("profNoteCount").textContent = p.notes.length ? `${p.notes.length}` : "";
  const places = $("profPlaces"), pkey = JSON.stringify([p.places, p.here, p.network]);
  if (places.dataset.key !== pkey && !places.querySelector("li.editing")) {
    places.dataset.key = pkey;
    places.replaceChildren(...p.places.map((x) => {
      const li = document.createElement("li");
      li.classList.toggle("here", x.id === p.here);
      const span = document.createElement("span");
      span.textContent = `${x.name}: ${x.city}` + (x.network ? ` (network ${x.network}.x)` : " (no network)")
        + (x.id === p.here ? " ← here" : "");
      li.append(span,
        smallButton("Here now", () => send(`profile place here ${x.id}`), "The robot is at this place on the network the Pi is on now"),
        smallButton("Edit", () => editRow(li, [textInput(x.name, 40, "Place"), textInput(x.city, 80, "City")], ([name, city]) => {
          if (!name || !city) return false;
          send(`profile place set ${x.id} ${name} | ${city}`);
        }, redrawProfile), "Change the place's name or city"),
        sureButton("Remove", () => send(`profile place remove ${x.id}`), "Remove this place (asks Sure? first)"));
      return li;
    }));
    if (!p.places.length) places.replaceChildren(Object.assign(document.createElement("li"), { textContent: "No places yet." }));
  }
  const notes = $("profNotes"), nkey = JSON.stringify(p.notes);
  if (notes.dataset.key !== nkey && !notes.querySelector("li.editing")) {
    notes.dataset.key = nkey;
    notes.replaceChildren(...[...p.notes].reverse().map((n) => {
      const li = document.createElement("li");
      const span = document.createElement("span");
      span.textContent = n.text;
      span.title = `noted ${n.when}`;
      li.append(span,
        smallButton("Edit", () => editRow(li, [textInput(n.text, 300, "Note")], ([t]) => {
          if (!t) return false;
          send(`profile note edit ${n.id} ${t}`);
        }, redrawProfile), "Change this note"),
        sureButton("Remove", () => send(`profile note remove ${n.id}`), "Forget this note (asks Sure? first)"));
      return li;
    }));
    if (!p.notes.length) notes.replaceChildren(Object.assign(document.createElement("li"), { textContent: "No notes yet." }));
  }
}

function setupProfile() {
  $("profSave").onclick = () => {
    for (const [id, field] of [["profName", "name"], ["profLangs", "languages"], ["profAbout", "about"]]) {
      const el = $(id), v = el.value.replace(/\s+/g, " ").trim();
      if (v !== (el.dataset.saved || "")) { el.dataset.saved = v; send(`profile ${field} ${v}`.trim()); }
    }
  };
  const addPlace = () => {
    const name = $("placeName").value.replace(/\|/g, " ").trim(), city = $("placeCity").value.replace(/\|/g, " ").trim();
    if (!name || !city) { $(name ? "placeCity" : "placeName").focus(); return; }
    send(`profile place add ${name} | ${city}`);
    $("placeName").value = ""; $("placeCity").value = "";
  };
  $("placeAdd").onclick = addPlace;
  $("placeCity").onkeydown = (e) => { if (e.key === "Enter") addPlace(); };
  const addNote = () => {
    const t = $("noteText").value.trim();
    if (!t) { $("noteText").focus(); return; }
    send(`profile note add ${t}`);
    $("noteText").value = "";
  };
  $("noteAdd").onclick = addNote;
  $("noteText").onkeydown = (e) => { if (e.key === "Enter") addNote(); };
}

function showVoice(v) {
  voiceState = v;
  const missing = Object.keys(v.voices || {}).filter((k) => !v.voices[k]);
  $("voiceState").textContent = !v.connected ? "body's audio link offline"
    : (v.playing ? "speaking…" : "ready") + (missing.length ? ` · no voice for ${missing.join(", ")}` : "");
  fillVoices(false);
}

// The voice list for the chosen language, grouped; only downloaded voices can be picked.
function fillVoices(force) {
  const v = voiceState;
  if (!v || !v.catalogue) return;
  const lang = $("sayLang").value, sel = $("voiceSel"), choice = (v.choice || {})[lang];
  const key = lang + JSON.stringify(v.catalogue.map((c) => c.installed)) + (choice ? choice.voice : "");
  if (force || sel.dataset.key !== key) {
    sel.dataset.key = key;
    sel.innerHTML = "";
    const groups = { female: "Women's voices", male: "Men's voices", many: "Many speakers (pick a number)", "": "Others" };
    for (const [kind, title] of Object.entries(groups)) {
      const og = document.createElement("optgroup");
      og.label = title;
      v.catalogue.filter((c) => c.lang === lang && c.kind === kind).forEach((c) => {
        const o = document.createElement("option");
        o.value = c.id;
        o.textContent = c.label + (c.installed ? "" : " (not downloaded)");
        o.disabled = !c.installed;
        o.dataset.speakers = c.speakers;
        og.appendChild(o);
      });
      if (og.children.length) sel.appendChild(og);
    }
    if (choice) sel.value = choice.voice;
    voiceSelChanged();
  }
  if (choice) {
    const active = document.activeElement;
    if (active !== $("voicePitch")) { $("voicePitch").value = choice.pitch; $("voicePitchOut").textContent = choice.pitch; }
    if (active !== $("voiceSpeed")) { $("voiceSpeed").value = choice.speed; $("voiceSpeedOut").textContent = choice.speed; }
    const c = v.catalogue.find((x) => x.id === choice.voice);
    $("voiceNow").textContent = `Speaking ${lang === "de" ? "German" : "English"} with: ` +
      (c ? c.label : choice.voice) + (c && c.speakers > 1 ? `, speaker ${choice.speaker}` : "") +
      ` · pitch ${choice.pitch > 0 ? "+" : ""}${choice.pitch} % · speed ${choice.speed} %`;
  }
}

function voiceSelChanged() {
  const o = $("voiceSel").selectedOptions[0];
  const n = o ? Number(o.dataset.speakers) : 1;
  $("speakerWrap").hidden = n <= 1;
  $("voiceSpeaker").max = n - 1;
  const choice = voiceState && voiceState.choice && voiceState.choice[$("sayLang").value];
  if (choice && o && choice.voice === o.value && document.activeElement !== $("voiceSpeaker")) {
    $("voiceSpeaker").value = choice.speaker;
  }
}

function voicePick() {
  const lang = $("sayLang").value, id = $("voiceSel").value;
  const name = id.split("-")[1];
  const speakers = Number($("voiceSel").selectedOptions[0]?.dataset.speakers || 1);
  const n = Math.min(Math.max(parseInt($("voiceSpeaker").value, 10) || 0, 0), speakers - 1);
  return `${lang} ${name}` + (speakers > 1 ? ` ${n}` : "");
}

function setupVoice() {
  const say = () => {
    const text = $("sayText").value.trim().replace(/\s+/g, " ");
    if (text) send(`say ${$("sayLang").value} ${text}`);
  };
  $("sayGo").onclick = say;
  $("sayText").onkeydown = (e) => { if (e.key === "Enter" && !e.shiftKey) { e.preventDefault(); say(); } };
  $("volume").oninput = (e) => ($("volumeOut").textContent = e.target.value);
  $("volume").onchange = (e) => send(`volume ${e.target.value}`);
  $("volumeMax").oninput = (e) => ($("volumeMaxOut").textContent = e.target.value);
  $("volumeMax").onchange = (e) => { send(`volume max ${e.target.value}`); e.target.blur(); };
  $("captions").onchange = (e) => send(`body captions ${e.target.checked ? "on" : "off"}`);
  $("captionStyle").onchange = (e) => { send(`body captions style ${e.target.value}`); e.target.blur(); };
  $("statusBar").onchange = (e) => { send(`body statusbar ${e.target.value}`); e.target.blur(); };
  $("topTouch").oninput = (e) => ($("topTouchOut").textContent = e.target.value);
  $("topTouch").onchange = (e) => { send(`listen touch ${e.target.value}`); e.target.blur(); };
  $("wakeUse").onclick = () => { if ($("wakeSel").value) send(`listen phrase ${$("wakeSel").value}`); };
  const useTyped = () => {
    const text = $("wakeText").value.trim().replace(/\s+/g, " ");
    if (text) { send(`listen phrase ${text}`); $("wakeText").value = ""; }
  };
  $("wakeTextUse").onclick = useTyped;
  $("wakeTrain").onclick = () => {
    const text = $("wakeText").value.trim().replace(/\s+/g, " ") || (lastListen && lastListen.wake_typed ? lastListen.wake_phrase : "");
    if (text) send(`listen train ${text}`);
  };
  $("wakeTrainStop").onclick = () => send("listen train stop");
  $("wakeText").onkeydown = (e) => { if (e.key === "Enter") { e.preventDefault(); useTyped(); } };
  $("sayLang").onchange = () => fillVoices(true);
  $("voiceSel").onchange = voiceSelChanged;
  $("voicePreview").onclick = () => send(`voice try ${voicePick()}`);
  $("voiceUse").onclick = () => send(`voice use ${voicePick()}`);
  $("voicePitch").oninput = (e) => ($("voicePitchOut").textContent = e.target.value);
  $("voicePitch").onchange = (e) => { send(`voice pitch ${$("sayLang").value} ${e.target.value}`); e.target.blur(); };
  $("voiceSpeed").oninput = (e) => ($("voiceSpeedOut").textContent = e.target.value);
  $("voiceSpeed").onchange = (e) => { send(`voice speed ${$("sayLang").value} ${e.target.value}`); e.target.blur(); };
}

// ------------------------------------------------------------------ login & security (M1.4)

function showSecurity(sec) {
  if (!sec) return;
  $("caFp").textContent = sec.ca_fingerprint;
  $("caLink").href = `http://${location.hostname}:8080/ca`;
  $("pairPill").hidden = !sec.pending.length;
  const reqs = $("pairRequests");
  const key = JSON.stringify(sec.pending.map((r) => [r.device_id, r.code]));
  if (reqs.dataset.key !== key) {
    reqs.dataset.key = key;
    reqs.replaceChildren();
    for (const r of sec.pending) {
      const box = document.createElement("div");
      box.className = "pair-request";
      const what = document.createElement("p");
      what.innerHTML = `<b></b> wants to join: <span></span><br>Code <b class="code"></b> — accept only if the same code is on its screen.`;
      what.querySelector("b").textContent = r.role === "head" ? "The head" : r.role === "body" ? "The body" : r.role;
      what.querySelector("span").textContent = `${r.name} (${r.device_id}, ${r.address})`;
      what.querySelector(".code").textContent = r.code;
      const yes = document.createElement("button");
      yes.textContent = "Accept";
      yes.title = "Let it join, only if the same code is on its screen";
      yes.onclick = () => typed({ type: "pair", device_id: r.device_id, accept: true }, (m) => logLine("pair", m.text, m.ok));
      const no = document.createElement("button");
      no.textContent = "Reject";
      no.title = "Refuse it: it gets no secrets";
      no.onclick = () => typed({ type: "pair", device_id: r.device_id, accept: false }, (m) => logLine("pair", m.text, m.ok));
      box.append(what, yes, no);
      reqs.append(box);
    }
  }
  const list = $("pairedList");
  const pkey = JSON.stringify(sec.paired);
  if (list.dataset.key !== pkey) {
    list.dataset.key = pkey;
    list.replaceChildren();
    if (!sec.paired.length) list.innerHTML = "<li>none yet: devices ask to pair when they connect</li>";
    for (const p of sec.paired) {
      const li = document.createElement("li");
      li.textContent = `${p.role}: ${p.name} (${p.device_id}) `;
      const forget = document.createElement("button");
      forget.textContent = "Forget";
      forget.title = "It gets no secrets any more and has to pair again";
      forget.onclick = () => {
        if (confirm(`Forget ${p.name}? It has to pair again (with the code on its screen).`)) {
          typed({ type: "forget_device", device_id: p.device_id }, (m) => logLine("forget", m.text, m.ok));
        }
      };
      li.append(forget);
      list.append(li);
    }
  }
}

// ------------------------------------------------------------------ the head's Wi-Fi (2026-12-07)
// Which access point of the mesh the head is on, and the pin (`wifi head`, stackchan/head_wifi.py).
function hwShow() {
  ask("wifi head", (msg) => { $("hwState").textContent = msg.text; });
}

function hwPin(what) {
  $("hwState").textContent = "…";
  ask(`wifi head pin ${what}`, (msg) => {
    $("hwState").textContent = msg.text;
    setTimeout(hwShow, 8000);  // after a move the head is back on the network in a few seconds
  });
}

function setupHeadWifi() {
  $("hwRefresh").onclick = hwShow;
  $("hwHere").onclick = () => hwPin("here");
  $("hwAuto").onclick = () => hwPin("auto");
  $("hwForm").onsubmit = (e) => {
    e.preventDefault();
    const v = $("hwBssid").value.trim();
    if (!/^[0-9A-Fa-f]{2}(:[0-9A-Fa-f]{2}){5}$/.test(v)) { $("hwState").textContent = "An access point looks like AA:BB:CC:DD:EE:FF."; return; }
    hwPin(v);
  };
  window.addEventListener("hashchange", () => { if (location.hash === "#settings") hwShow(); });
}

function setupSecurity() {
  $("pwSave").onclick = () => {
    const cur = $("pwCurrent").value, a = $("pwNew").value, b = $("pwNew2").value;
    if (a !== b) { $("pwState").textContent = "the two new passwords differ"; return; }
    $("pwState").textContent = "changing…";
    typed({ type: "login_password", current: cur, new: a }, (m) => {
      $("pwState").textContent = m.text;
      if (m.ok) for (const id of ["pwCurrent", "pwNew", "pwNew2"]) $(id).value = "";
    });
  };
  $("logoutAll").onclick = () => {
    if (confirm("Log out everywhere? Every login on all three pages ends, here too.")) {
      typed({ type: "logout_all" }, () => {});
    }
  };
}

// ------------------------------------------------------------------ device pages

function showPages(pages) {
  const nav = $("devicePages");
  const key = JSON.stringify(pages);
  if (nav.dataset.key === key) return;
  nav.dataset.key = key;
  nav.replaceChildren();
  for (const [role, label] of [["head", "Head's page"], ["body", "Body's page"]]) {
    if (!pages[role]) continue;
    const a = document.createElement("a");
    a.href = pages[role];
    a.target = "_blank";
    a.rel = "noopener";
    a.textContent = `${label} ↗`;
    a.title = `The ${role}'s own web page, in a new tab`;
    nav.append(a);
  }
}

// ------------------------------------------------------------------ follow people

const FACE_PRESETS_MM = { above: 350, level: 0, below: -350 };
const ATTENTION_TEXT = {
  no_target: "nobody in view", acquired: "someone new", following: "following",
  temporarily_lost: "lost for a moment", reacquiring: "found again", released: "they left",
};

function showAttention(a, headConnected) {
  // The side menu's switch (2026-12-07): on or off at a glance, one click to change.
  const follow = $("qFollow");
  follow.disabled = !headConnected || !a;
  follow.setAttribute("aria-pressed", a && a.enabled ? "true" : "false");
  follow.textContent = !headConnected || !a ? "Follow people" : a.enabled ? "👀 Following: on" : "Following: off";
  follow.title = !headConnected ? "The head is not connected"
    : a && a.enabled ? "The head turns to the nearest person. Click: stop following"
    : "The head holds still. Click: follow people (it turns to the nearest person)";
  showStill(headConnected ? lastHeadStill : undefined);
  const box = $("trackEnable"), faces = $("trackFaces");
  box.disabled = faces.disabled = !headConnected || !a;
  if (!a) {
    $("trackLive").textContent = headConnected ? "This head firmware cannot follow people yet." : "";
    return;
  }
  if (document.activeElement !== box) box.checked = a.enabled;
  if (document.activeElement !== faces) {
    const preset = Object.keys(FACE_PRESETS_MM).find((k) => FACE_PRESETS_MM[k] === a.face_rise_mm);
    const custom = faces.querySelector('option[value="custom"]');
    custom.hidden = !!preset;
    custom.textContent = `${a.face_rise_mm > 0 ? "+" : ""}${Math.round(a.face_rise_mm / 10)} cm from the eyes`;
    faces.value = preset || "custom";
  }
  const where = a.x_mm === undefined ? "" :
    ` at ${(Math.hypot(a.x_mm, a.y_mm) / 1000).toFixed(1)} m, ${Math.abs(a.yaw_deg).toFixed(0)}° to its ${a.yaw_deg >= 0 ? "right" : "left"}`;
  const ghosts = a.ghosts ? ` · ${a.ghosts} reflection spot${a.ghosts > 1 ? "s" : ""} ignored` : "";
  $("trackLive").textContent =
    `${a.enabled ? "On" : "Off"}: ${ATTENTION_TEXT[a.state] || a.state}${where}${ghosts}`;
}

// Hold still (2026-12-07): no head motion at all. Red when on, like privacy.
let lastHeadStill;
function showStill(still) {
  const b = $("qStill");
  b.disabled = still === undefined;
  b.classList.toggle("alert", still === true);
  b.setAttribute("aria-pressed", still === true ? "true" : "false");
  b.textContent = still === true ? "✋ Head still: on" : "Head still";
  b.title = still === undefined ? "The head is not connected (or its firmware has no hold still)"
    : still ? "The head holds still: nothing moves it. Click: let it move again"
    : "Hold the head still: no following, gestures or moves (saved on the head)";
}

function setupTracking() {
  $("qStill").onclick = () => send(`still ${$("qStill").getAttribute("aria-pressed") === "true" ? "off" : "on"}`);
  $("qFollow").onclick = () => send(`track ${$("qFollow").getAttribute("aria-pressed") === "true" ? "off" : "on"}`);
  $("trackEnable").onchange = (e) => {
    if (e.target.checked && !confirm("Follow people? The head will turn by itself whenever someone is in view.")) {
      e.target.checked = false;
      return;
    }
    send(`track ${e.target.checked ? "on" : "off"}`);
    e.target.blur();
  };
  $("trackFaces").onchange = (e) => {
    if (e.target.value !== "custom") send(`track faces ${e.target.value}`);
    e.target.blur();
  };
}

// ------------------------------------------------------------------ radar calibration

let calHeightTouched = false;
const calOffsetTouched = { x: false, y: false };

function showRadarCal(rc, headConnected) {
  if (!rc) return;
  $("calState").textContent = rc.calibrated ? "calibrated" : "not calibrated";
  $("calCurrent").textContent = rc.current_text ? `Now: ${rc.current_text}.` : "";
  $("radarHint").textContent = rc.active
    ? "Calibrating: the raw radar view; violet = your walk, ring = you, yellow = the fitted line."
    : rc.calibrated
    ? "Top view in the robot's frame (+x = its right), origin under the head; grey rings = raw sensor."
    : "Top view, raw sensor coordinates (not calibrated yet); rings every metre.";
  if (!calHeightTouched && rc.current && document.activeElement !== $("calHeight")) {
    $("calHeight").value = Math.round(rc.current.height_mm / 10);
  }
  for (const k of ["x", "y"]) {                          // the ruler values the head has
    const input = $(k === "x" ? "calOffsetX" : "calOffsetY");
    if (!calOffsetTouched[k] && rc.current && document.activeElement !== input) {
      input.value = rc.current[`offset_${k}_mm`] / 10;
    }
  }
  const text = rc.active || rc.step === "done" || rc.step === "cancelled" ? rc.text : null;
  if (text) $("calText").textContent = rc.error && !text.includes(rc.error) ? `${text} (${rc.error})` : text;

  // Buttons: the routine's actions while it runs, otherwise Start and Reset.
  const want = rc.active
    ? rc.actions.map((a) => ({ label: a.label, cmd: `radar cal ${a.id}` }))
    : [{ label: "Start calibration", cmd: "start" }, { label: "Reset to defaults", cmd: "radar cal reset", confirm: true }];
  const CAL_TIPS = {
    start: "Start the guided calibration with the distance and the radar position entered above",
    reset: "Forget the head's radar calibration: back to the defaults (asks first)",
    go: "Go on to the next step", next: "Go on to the next step", retry: "Do this walk again",
    save: "Save the calibration on the head", cancel: "Stop the calibration; nothing is changed",
  };
  const box = $("calButtons");
  const key = JSON.stringify(want) + headConnected;
  if (box.dataset.key === key) return;                    // don't rebuild under the pointer
  box.dataset.key = key;
  box.replaceChildren();
  for (const w of want) {
    const b = document.createElement("button");
    b.textContent = w.label;
    b.title = w.title || CAL_TIPS[w.cmd.split(" ").pop()] || w.label;
    b.disabled = !headConnected;
    b.onclick = () => {
      if (w.confirm && !confirm("Forget the radar calibration on the head?")) return;
      if (w.cmd === "start") startCalibration();
      else send(w.cmd);
    };
    box.append(b);
  }
}

function startCalibration() {
  const d = Number($("calDistance").value), h = Number($("calHeight").value);
  if (calHeightTouched) send(`radar cal set height ${h}`);
  calHeightTouched = false;
  for (const k of ["x", "y"]) {
    if (calOffsetTouched[k]) send(`radar cal set ${k} ${Number($(k === "x" ? "calOffsetX" : "calOffsetY").value)}`);
    calOffsetTouched[k] = false;
  }
  send(`radar cal start ${d}`);
}

function fmt(v) {
  return typeof v === "number" ? (Math.round(v * 10) / 10).toString() : "–";
}

// ------------------------------------------------------------------ radar plot

function drawRadar(h, rc) {
  const c = $("radarPlot"), g = c.getContext("2d");
  const css = getComputedStyle(document.body);
  const W = c.width, H = c.height, range = 6000;              // mm shown ahead of the radar
  const sx = W / (2 * range) * 1.6, sy = (H - 20) / range;     // wider than deep
  const toX = (x) => W / 2 + x * sx, toY = (y) => H - 10 - y * sy;
  g.clearRect(0, 0, W, H);
  g.strokeStyle = css.getPropertyValue("--grid");
  g.fillStyle = css.getPropertyValue("--muted");
  g.font = "11px system-ui";
  for (let m = 1; m <= 6; m++) {
    g.beginPath();
    g.ellipse(W / 2, H - 10, m * 1000 * sx, m * 1000 * sy, 0, Math.PI, 2 * Math.PI);
    g.stroke();
    g.fillText(`${m} m`, W / 2 + 3, toY(m * 1000) + 12);
  }
  g.fillStyle = css.getPropertyValue("--accent");
  g.fillRect(W / 2 - 8, H - 12, 16, 6);                          // the radar
  if (rc && rc.active) {                                        // calibrating: the raw view and the walk
    drawCalibration(g, css, h, rc, toX, toY);
    return;
  }
  if (h.radar_calibrated) {                                     // raw sensor points, for comparison
    g.strokeStyle = css.getPropertyValue("--muted");
    for (const t of h.target_list || []) {
      if (!t.raw) continue;
      g.beginPath();
      g.arc(toX(t.raw[0]), toY(t.raw[1]), 6, 0, 2 * Math.PI);
      g.stroke();
    }
  }
  const att = h.attention;
  if (att && att.x_mm !== undefined) {                          // where the head attends to
    g.strokeStyle = css.getPropertyValue("--accent");
    g.lineWidth = 2;
    g.beginPath();
    g.arc(toX(att.x_mm), toY(att.y_mm), 14, 0, 2 * Math.PI);
    g.stroke();
    g.lineWidth = 1;
  }
  for (const t of h.target_list || []) {
    const active = t.id === h.active_id;
    g.beginPath();
    g.arc(toX(t.x_mm), toY(t.y_mm), active ? 9 : 6, 0, 2 * Math.PI);
    g.fillStyle = active ? css.getPropertyValue("--accent") : css.getPropertyValue("--muted");
    g.fill();
    g.fillStyle = css.getPropertyValue("--fg");
    g.fillText(`#${t.id} ${(t.y_mm / 1000).toFixed(1)} m`, toX(t.x_mm) + 11, toY(t.y_mm) + 4);
  }
}

// During the calibration: what the radar sees (raw), the walk so far and the fitted line.
function drawCalibration(g, css, h, rc, toX, toY) {
  const line = (pts, color, width) => {
    if (!pts || pts.length < 2) return;
    g.strokeStyle = color;
    g.lineWidth = width;
    g.beginPath();
    pts.forEach(([x, y], i) => (i ? g.lineTo(toX(x), toY(y)) : g.moveTo(toX(x), toY(y))));
    g.stroke();
    g.lineWidth = 1;
  };
  line(rc.line, "#f0d040", 3);
  line(rc.path, "#8060f0", 3);
  for (const t of h.target_list || []) {
    const [x, y] = t.raw || [t.x_mm, t.y_mm];
    g.beginPath();
    g.arc(toX(x), toY(y), 6, 0, 2 * Math.PI);
    g.fillStyle = css.getPropertyValue("--muted");
    g.fill();
  }
  if (rc.you) {
    g.strokeStyle = css.getPropertyValue("--fg");
    g.lineWidth = 2;
    g.beginPath();
    g.arc(toX(rc.you[0]), toY(rc.you[1]), 12, 0, 2 * Math.PI);
    g.stroke();
    g.lineWidth = 1;
  }
}

// ------------------------------------------------------------------ controls

function setupEmotions() {
  const box = $("emotionButtons");
  for (const name of EMOTIONS) {
    const b = document.createElement("button");
    b.textContent = name;
    b.title = `Show ${name} on every device at the intensity above${name === "angry" ? " (from 0.85 the tantrum too)" : ""}`
      + `\nConsole: emotion ${name} 0.7`;
    b.onclick = () => send(`emotion ${name} ${$("intensity").value}`);
    box.append(b);
  }
  $("intensity").oninput = (e) => ($("intensityOut").textContent = e.target.value);
}

function setupHead() {
  const sliders = ["yaw", "pitch", "speed"].map($);
  let timer = null;
  const sendPose = () => {
    send(`head ${$("yaw").value} ${$("pitch").value} ${$("speed").value}`);
    timer = null;
  };
  // While dragging, send at most every 150 ms; always send the final value.
  const schedule = () => {
    if (!timer) timer = setTimeout(sendPose, 150);
  };
  for (const s of sliders) {
    s.oninput = () => {
      $(s.id + "Out").textContent = s.value;
      if (s.id !== "speed") schedule();
    };
  }
  $("headEnable").onchange = (e) => {
    const on = e.target.checked;
    sliders.forEach((s) => (s.disabled = !on));
    document.querySelectorAll("[data-head], [data-needs-head]").forEach((b) => (b.disabled = !on));
  };
  document.querySelector("[data-head=neutral]").onclick = () => {
    $("yaw").value = 0; $("pitch").value = 0;
    $("yawOut").textContent = 0; $("pitchOut").textContent = 0;
    sendPose();
  };

  // Gaze pad: x -1..1 left..right, y -1..1 down..up.
  const pad = $("lookPad"), dot = $("lookDot");
  let dragging = false;
  let lastLook = 0;
  const look = (ev, force) => {
    const r = pad.getBoundingClientRect();
    const px = Math.min(Math.max(ev.clientX - r.left, 0), r.width);
    const py = Math.min(Math.max(ev.clientY - r.top, 0), r.height);
    dot.style.left = `${px}px`; dot.style.top = `${py}px`;
    const x = (px / r.width) * 2 - 1, y = 1 - (py / r.height) * 2;
    const now = Date.now();
    if (force || now - lastLook > 150) {
      lastLook = now;
      send(`look ${x.toFixed(2)} ${y.toFixed(2)}`);
    }
  };
  pad.onpointerdown = (ev) => {
    if (!$("headEnable").checked) { logLine("look", "enable head control first", false); return; }
    dragging = true; pad.setPointerCapture(ev.pointerId); look(ev, true);
  };
  pad.onpointermove = (ev) => dragging && look(ev, false);
  pad.onpointerup = (ev) => { if (dragging) look(ev, true); dragging = false; };
}

// Face looks: each preset is a few console commands.
const FACE_PRESETS = {
  classic: { shape: "full", hair: "none", nose: "button", color: "#000000", eyes: "#FFFFFF",
             pupils: "#14204A", features: "#FFFFFF" },
  peach:   { shape: "oval", hair: "long", nose: "natural", color: "#F2C9A0", background: "#1B2433",
             "hair-color": "#5A3825", eyes: "#FFFFFF", pupils: "#2B1A10", features: "#5A3A28" },
  kid:     { shape: "round", hair: "short", nose: "dot", color: "#C68E6A", background: "#20304A",
             "hair-color": "#1E1410", eyes: "#FFFFFF", pupils: "#1E1410", features: "#3A2418" },
  robot:   { shape: "square", hair: "none", nose: "none", color: "#EEF1F5", background: "#10151C",
             eyes: "#1C2230", pupils: "#EEF1F5", features: "#1C2230" },
  pink:    { shape: "oval", hair: "bun", nose: "round", color: "#F8B6C8", background: "#2A1830",
             "hair-color": "#7A2040", eyes: "#FFFFFF", pupils: "#3A1020", features: "#7A2040" },
};

// Face + body together. Named by the look, never by a nationality.
const LOOKS = [
  { group: "Robots", label: "Classic robot", voice: { en: ["john", 0, -10, 95], de: ["thorsten", 0, -10, 95] }, reset: true, face: {},
    body: { figure: "robot", top: "#B0BEC5", bottom: "#546E7A" } },
  { group: "Robots", label: "White robot (modern)", voice: { en: ["kristin", 0, 12, 105], de: ["kerstin", 0, 10, 105] }, reset: true,
    // Between Eilik and "Robots": a white helmet with a teal stripe and ear bolts, a black visor in
    // which the cyan eyes and mouth glow, navy brows on the shell.
    face: { shape: "helmet", nose: "none", color: "#05080B", background: "#000000", eyes: "#4FE3F0",
            pupils: "#4FE3F0", features: "#22346B", lips: "#4FE3F0", shell: "#F2F4F5", accent: "#5FD3CC",
            brows: "on" },
    body: { figure: "modern", top: "#F4F6F7", bottom: "#6FD6CF" } },
  { group: "Women", reset: true, label: "Light skin, blonde, pink dress", voice: { en: ["amy", 0, 0, 100], de: ["kerstin", 0, 0, 100] },
    face: { shape: "oval", hair: "long", nose: "dot", color: "#F5D5BE", background: "#1B2433",
            "hair-color": "#E0B860", eyes: "#FFFFFF", pupils: "#3A5A90", features: "#6A4A3A",
            lashes: "on", lips: "#D0506A" },
    body: { figure: "feminine", outfit: "dress", top: "#E05A8A" } },
  { group: "Women", reset: true, label: "Medium skin, black hair, scrubs", voice: { en: ["lessac", 0, 0, 100], de: ["ramona", 0, 0, 100] },
    face: { shape: "oval", hair: "bangs", nose: "natural", color: "#D9A67A", background: "#16263A",
            "hair-color": "#1A1414", eyes: "#FFFFFF", pupils: "#2A1A12", features: "#4A2E22",
            lashes: "on", lips: "#B8485A" },
    body: { figure: "feminine", outfit: "pants", shirt: "tshirt", top: "#1FA59A", bottom: "#1FA59A" } },
  { group: "Women", reset: true, label: "Tan skin, brown buns, white blouse, skirt", voice: { en: ["kristin", 0, 0, 100], de: ["kerstin", 0, 5, 100] },
    face: { shape: "round", hair: "bun", nose: "dot", color: "#B97A55", background: "#2A1C2E",
            "hair-color": "#3A2418", eyes: "#FFFFFF", pupils: "#2A1810", features: "#3E2418",
            lashes: "on", lips: "#A83E50" },
    body: { figure: "feminine", outfit: "skirt", shirt: "shortsleeve", top: "#FFFFFF", bottom: "#2F6BD8" } },
  { group: "Women", reset: true, label: "Deep skin, long black hair, yellow dress", voice: { en: ["ljspeech", 0, -3, 100], de: ["ramona", 0, -3, 100] },
    face: { shape: "oval", hair: "long", nose: "natural", color: "#7A4A30", background: "#1E1A2E",
            "hair-color": "#140E0C", eyes: "#FFFFFF", pupils: "#1A0E08", features: "#2A1810",
            lashes: "on", lips: "#8E2E42" },
    body: { figure: "feminine", outfit: "dress", top: "#F2B632" } },
  { group: "Women", reset: true, label: "Light skin, auburn bangs, purple turtleneck", voice: { en: ["alba", 0, 0, 100], de: ["eva_k", 0, 0, 100] },
    face: { shape: "oval", hair: "bangs", nose: "dot", color: "#F2C9A0", background: "#1B2433",
            "hair-color": "#8A3A1E", eyes: "#FFFFFF", pupils: "#2E5A3A", features: "#5A3A28",
            lashes: "on", lips: "#C8506A" },
    body: { figure: "feminine", outfit: "skirt", shirt: "turtleneck", top: "#7B4FCF", bottom: "#283593" } },
  { group: "Women", reset: true, label: "Brown skin, short hair, green dress", voice: { en: ["cori", 0, 0, 100], de: ["ramona", 0, 4, 100] },
    face: { shape: "round", hair: "short", nose: "triangle", color: "#A0694A", background: "#1A2A24",
            "hair-color": "#1E1410", eyes: "#FFFFFF", pupils: "#1E1410", features: "#3A2418",
            lashes: "on", lips: "#9E3A4A" },
    body: { figure: "feminine", outfit: "dress", top: "#2E9E5E" } },
  // Men: the masculine figure, no lashes or lips, men's voices.
  { group: "Men", reset: true, label: "Light skin, short brown hair, blue shirt", voice: { en: ["ryan", 0, 0, 100], de: ["thorsten", 0, 0, 100] },
    face: { shape: "square", hair: "short", nose: "natural", color: "#F0C8A8", background: "#1B2433",
            "hair-color": "#5A3825", eyes: "#FFFFFF", pupils: "#3A5A90", features: "#5A3A28" },
    body: { figure: "masculine", outfit: "pants", shirt: "longsleeve", top: "#2F6BD8", bottom: "#2B2F3A" } },
  { group: "Men", reset: true, label: "Medium skin, black spiky hair, scrubs", voice: { en: ["joe", 0, 0, 100], de: ["karlsson", 0, 0, 100] },
    face: { shape: "full", hair: "spiky", nose: "triangle", color: "#D9A67A", background: "#16263A",
            "hair-color": "#1A1414", eyes: "#FFFFFF", pupils: "#2A1A12", features: "#3A2418" },
    body: { figure: "masculine", outfit: "pants", shirt: "tshirt", top: "#1FA59A", bottom: "#1FA59A" } },
  { group: "Men", reset: true, label: "Deep skin, short black hair, grey suit and tie", voice: { en: ["norman", 0, 0, 100], de: ["pavoque", 0, 0, 100] },
    face: { shape: "square", hair: "short", nose: "round", color: "#6E4028", background: "#1E1A2E",
            "hair-color": "#120C0A", eyes: "#FFFFFF", pupils: "#1A0E08", features: "#24140C" },
    body: { figure: "masculine", outfit: "pants", shirt: "tie", top: "#6B7280", bottom: "#374151" } },
  { group: "Men", reset: true, label: "Tan skin, bald, orange short-sleeve shirt (British)", voice: { en: ["alan", 0, 0, 100], de: ["thorsten", 0, -6, 100] },
    face: { shape: "round", hair: "none", nose: "triangle", color: "#B97A55", background: "#2A1C2E",
            eyes: "#FFFFFF", pupils: "#2A1810", features: "#3E2418" },
    body: { figure: "masculine", outfit: "pants", shirt: "shortsleeve", top: "#E07B2E", bottom: "#3A3A3A" } },
  { group: "Men", reset: true, label: "Light skin, red bangs, green T-shirt (Northern English)",
    voice: { en: ["northern_english_male", 0, 0, 100], de: ["karlsson", 0, 4, 100] },
    face: { shape: "full", hair: "bangs", nose: "dot", color: "#F5D5BE", background: "#1A2A24",
            "hair-color": "#A0461E", eyes: "#FFFFFF", pupils: "#2E5A3A", features: "#6A3A22" },
    body: { figure: "masculine", outfit: "pants", shirt: "tshirt", top: "#2E9E5E", bottom: "#283593" } },
  // More tops (2026-12-14): shirts with collars and buttons, a tie, turtlenecks, T-shirts.
  { group: "Women", reset: true, label: "Medium skin, black bun, black turtleneck",
    voice: { en: ["lessac", 0, 0, 100], de: ["eva_k", 0, 0, 100] },
    face: { shape: "oval", hair: "bun", nose: "natural", color: "#D9A67A", background: "#1B2433",
            "hair-color": "#1A1414", eyes: "#FFFFFF", pupils: "#2A1A12", features: "#4A2E22",
            lashes: "on", lips: "#A8404E" },
    body: { figure: "feminine", outfit: "pants", shirt: "turtleneck", top: "#23232B", bottom: "#3A3F4C" } },
  { group: "Women", reset: true, label: "Light skin, long brown hair, light blue blouse",
    voice: { en: ["amy", 0, 0, 100], de: ["kerstin", 0, 0, 100] },
    face: { shape: "oval", hair: "long", nose: "dot", color: "#F2C9A0", background: "#16263A",
            "hair-color": "#5A3825", eyes: "#FFFFFF", pupils: "#3A6A4A", features: "#5A3A28",
            lashes: "on", lips: "#C8506A" },
    body: { figure: "feminine", outfit: "skirt", shirt: "longsleeve", top: "#9EC9F0", bottom: "#2B2F3A" } },
  { group: "Women", reset: true, label: "Deep skin, short black hair, red T-shirt",
    voice: { en: ["cori", 0, 0, 100], de: ["ramona", 0, 0, 100] },
    face: { shape: "round", hair: "short", nose: "natural", color: "#7A4A30", background: "#1E1A2E",
            "hair-color": "#140E0C", eyes: "#FFFFFF", pupils: "#1A0E08", features: "#2A1810",
            lashes: "on", lips: "#8E2E42" },
    body: { figure: "feminine", outfit: "pants", shirt: "tshirt", top: "#D32F2F", bottom: "#2F4A7A" } },
  { group: "Men", reset: true, label: "Light skin, short blonde hair, white shirt and tie",
    voice: { en: ["ryan", 0, 0, 100], de: ["thorsten", 0, 0, 100] },
    face: { shape: "square", hair: "short", nose: "natural", color: "#F5D5BE", background: "#1B2433",
            "hair-color": "#D8B060", eyes: "#FFFFFF", pupils: "#3A5A90", features: "#6A4A3A" },
    body: { figure: "masculine", outfit: "pants", shirt: "tie", top: "#F4F4F2", bottom: "#1F2A44" } },
  { group: "Men", reset: true, label: "Brown skin, black hair, cream turtleneck",
    voice: { en: ["joe", 0, 0, 100], de: ["karlsson", 0, 0, 100] },
    face: { shape: "full", hair: "short", nose: "round", color: "#A0694A", background: "#2A1C2E",
            "hair-color": "#1E1410", eyes: "#FFFFFF", pupils: "#1E1410", features: "#3A2418" },
    body: { figure: "masculine", outfit: "pants", shirt: "turtleneck", top: "#EFE6D2", bottom: "#4A3A2E" } },
  { group: "Men", reset: true, label: "Medium skin, spiky hair, navy T-shirt",
    voice: { en: ["norman", 0, 0, 100], de: ["pavoque", 0, 0, 100] },
    face: { shape: "full", hair: "spiky", nose: "triangle", color: "#D9A67A", background: "#16263A",
            "hair-color": "#3A2418", eyes: "#FFFFFF", pupils: "#2A1A12", features: "#3A2418" },
    body: { figure: "masculine", outfit: "pants", shirt: "tshirt", top: "#1F3A68", bottom: "#4A5568" } },
  // Clothes only: the face, the figure and the voice stay.
  { group: "Clothes only", label: "Nurse scrubs",
    face: {},
    body: { outfit: "pants", shirt: "tshirt", top: "#1FA59A", bottom: "#1FA59A" } },
  { group: "Clothes only", label: "Office: light blue shirt and tie",
    face: {},
    body: { outfit: "pants", shirt: "tie", top: "#A9CCEB", bottom: "#2B2F3A" } },
  { group: "Clothes only", label: "Casual: white T-shirt and jeans",
    face: {},
    body: { outfit: "pants", shirt: "tshirt", top: "#F4F4F2", bottom: "#2F4A7A" } },
  { group: "Clothes only", label: "Cosy: green turtleneck",
    face: {},
    body: { outfit: "pants", shirt: "turtleneck", top: "#2E7D4F", bottom: "#3A3A3A" } },
];

function applyLook(look) {
  // A full look starts clean, so lips or lashes from the previous one don't linger.
  if (look.reset) {
    send("face reset");
    send("body look reset");
    $("faceLashes").checked = false;
  }
  for (const [what, value] of Object.entries(look.face)) {
    send(`face ${what} ${value}`);
    const input = document.querySelector(`input[data-face="${what}"]`);
    if (input) input.value = String(value).toLowerCase();
    const sel = document.querySelector(`select[data-face-choice="${what}"]`);
    if (sel) sel.value = value;
    if (what === "lashes") $("faceLashes").checked = value === "on";
  }
  // The look's voice in each language: [name, speaker, pitch %, speed %].
  for (const [lang, [name, speaker, pitch, speed]] of Object.entries(look.voice || {})) {
    send(`voice use ${lang} ${name}${speaker ? " " + speaker : ""}`);
    send(`voice pitch ${lang} ${pitch}`);
    send(`voice speed ${lang} ${speed}`);
  }
  for (const [what, value] of Object.entries(look.body)) {
    send(`body ${what} ${value}`);
    const input = document.querySelector(`input[data-body-color="${what}"]`);
    if (input) input.value = String(value).toLowerCase();
    const sel = document.querySelector(`select[data-body-choice="${what}"]`);
    if (sel) sel.value = value;
  }
}

function lookInfo(look) {
  const what = look.reset ? "the face, the figure and the clothes" : "the clothes (face and figure stay)";
  return look.voice ? `${what}, and the voice: ${look.voice.en[0]} (English), ${look.voice.de[0]} (German)`
    : `${what}; the voice stays`;
}

function setupLooks() {
  // A dropdown, grouped (2026-12-14: buttons took too much room as the looks grew).
  const sel = $("lookSelect");
  const groups = new Map();
  LOOKS.forEach((look, i) => {
    const name = look.group || "Other";
    if (!groups.has(name)) {
      const g = document.createElement("optgroup");
      g.label = name;
      groups.set(name, g);
      sel.append(g);
    }
    const o = document.createElement("option");
    o.value = String(i);
    o.textContent = look.label;
    o.title = lookInfo(look);
    groups.get(name).append(o);
  });
  sel.onchange = () => {
    const look = LOOKS[Number(sel.value)];
    if (!look) return;
    applyLook(look);
    $("lookInfo").textContent = `${look.label}: ${lookInfo(look)}`;
  };
  document.querySelectorAll("select[data-body-choice]").forEach((sel) => {
    sel.onchange = () => send(`body ${sel.dataset.bodyChoice} ${sel.value}`);
  });
  document.querySelectorAll("input[data-body-color]").forEach((input) => {
    input.onchange = () => send(`body ${input.dataset.bodyColor} ${input.value}`);
  });
}

// The screenshot buttons: both screens in one PNG. The Looks card's shows it on the card (Save as … keeps it);
// the menu's quick button downloads it at once (and the card shows it too).
function setupScreenshot() {
  const buttons = [...document.querySelectorAll("button[data-screenshot]")];
  const quickLabel = $("qScreenshot").querySelector("span");
  let shot = null; // { blob, name, url }
  let clear = null;
  const state = (text) => {
    $("screenshotState").textContent = text;
    quickLabel.textContent = text ? text.replace(/ …$/, "…") : "Screenshot";
  };
  const download = (blob, name) => {
    const url = URL.createObjectURL(blob);
    const a = Object.assign(document.createElement("a"), { href: url, download: name });
    document.body.append(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(url), 10000);
  };
  const take = async (andDownload) => {
    buttons.forEach((b) => (b.disabled = true));
    clearTimeout(clear);
    state("taking …");
    try {
      const resp = await fetch("/screenshot.png", { cache: "no-store" });
      if (!resp.ok) throw new Error(`HTTP ${resp.status}`);
      const m = (resp.headers.get("Content-Disposition") || "").match(/filename="([^"]+)"/);
      const blob = await resp.blob();
      if (shot) URL.revokeObjectURL(shot.url);
      shot = { blob, name: m ? m[1] : "robot-screens.png", url: URL.createObjectURL(blob) };
      $("screenshotImg").src = shot.url;
      $("screenshotTime").textContent = shot.name;
      $("screenshotShot").hidden = false;
      if (andDownload) download(blob, shot.name);
      state(andDownload ? "downloaded" : "");
    } catch (e) {
      state(`failed: ${e.message}`);
    } finally {
      buttons.forEach((b) => (b.disabled = false));
      clear = setTimeout(() => state(""), 6000);
    }
  };
  $("screenshotBtn").onclick = () => take(false);
  $("qScreenshot").onclick = () => take(true);
  $("screenshotSave").onclick = async () => {
    if (!shot) return;
    if (window.showSaveFilePicker) {
      // A real "Save as" dialog where the browser has one (Chrome, Edge); elsewhere a download.
      try {
        const handle = await window.showSaveFilePicker({
          suggestedName: shot.name,
          types: [{ description: "PNG picture", accept: { "image/png": [".png"] } }],
        });
        const file = await handle.createWritable();
        await file.write(shot.blob);
        await file.close();
        state("saved");
      } catch (e) {
        if (e.name !== "AbortError") state(`not saved: ${e.message}`);
      }
      return;
    }
    download(shot.blob, shot.name);
    state("downloaded");
  };
}

function setupFace() {
  document.querySelectorAll("input[data-face]").forEach((input) => {
    input.onchange = () => send(`face ${input.dataset.face} ${input.value}`);
  });
  document.querySelectorAll("select[data-face-choice]").forEach((sel) => {
    sel.onchange = () => send(`face ${sel.dataset.faceChoice} ${sel.value}`);
  });
  $("faceBrows").onchange = (e) => send(`face brows ${e.target.checked ? "on" : "off"}`);
  $("faceLashes").onchange = (e) => send(`face lashes ${e.target.checked ? "on" : "off"}`);
  // Sizes: the number follows the slider, the device gets the value when it is let go.
  for (const [id, what] of [["faceWidth", "width"], ["faceHeight", "height"], ["faceNoseSize", "nose-size"]]) {
    $(id).oninput = (e) => ($(`${id}Out`).textContent = e.target.value);
    $(id).onchange = (e) => send(`face ${what} ${e.target.value}`);
  }
  $("bodyScale").oninput = (e) => ($("bodyScaleOut").textContent = e.target.value);
  $("bodyScale").onchange = (e) => send(`body scale ${e.target.value}`);
  $("bodyShift").oninput = (e) => ($("bodyShiftOut").textContent = e.target.value);
  $("bodyShift").onchange = (e) => send(`body shift ${e.target.value}`);
  $("bodyHeart").onchange = (e) => send(`body heart ${e.target.checked ? "on" : "off"}`);
  document.querySelectorAll("input[data-body-shape]").forEach((el) => {
    el.oninput = (e) => ($(`${el.id}Out`).textContent = e.target.value);
    el.onchange = (e) => send(`body ${el.dataset.bodyShape} ${e.target.value}`);
  });
  document.querySelectorAll("button[data-preset]").forEach((b) => {
    b.onclick = () => {
      const preset = FACE_PRESETS[b.dataset.preset];
      for (const [what, value] of Object.entries(preset)) {
        send(`face ${what} ${value}`);
        const input = document.querySelector(`input[data-face="${what}"]`);
        if (input) input.value = value.toLowerCase();
        const sel = document.querySelector(`select[data-face-choice="${what}"]`);
        if (sel) sel.value = value;
      }
    };
  });
}

// ------------------------------------------------------------------ logs (2026-12-07)
// All the logs (web/server.py -> logview.py): the Pi's own, the head's and the body's (their /api/log), the
// head's power and the Pi's timings. Sync time: one timeline on the Pi's clock (the devices count from their
// start; the Pi converts), and a click on a line measures the time from it to every other line.
// Off: each log in its own pane with its own clock.

const LOG_NAMES = { pi: "Pi", head: "Head", body: "Body", power: "Power", latency: "Latency" };
const LOG_RANK = { D: 0, I: 1, W: 2, E: 3 };
let logData = null;
let logPin = null;  // the pinned line's time (Pi clock, seconds)
let logTimer = null;

function logTime(ts) {
  if (ts == null) return "–";
  const d = new Date(ts * 1000);
  const p = (n, w = 2) => String(n).padStart(w, "0");
  const t = `${p(d.getHours())}:${p(d.getMinutes())}:${p(d.getSeconds())}.${p(d.getMilliseconds(), 3)}`;
  return d.toDateString() === new Date().toDateString() ? t : `${p(d.getMonth() + 1)}-${p(d.getDate())} ${t}`;
}

function logUptime(ms) {  // a device's own clock: time since it started
  if (ms == null) return "–";
  const s = ms / 1000;
  const h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60);
  return `+${h ? h + "h" : ""}${h || m ? String(m).padStart(h ? 2 : 1, "0") + "m" : ""}${(s % 60).toFixed(3).padStart(6, "0")}s`;
}

function logDelta(ts) {
  if (logPin == null || ts == null) return "";
  const d = ts - logPin;
  const a = Math.abs(d);
  const txt = a < 60 ? `${a.toFixed(3)} s` : a < 3600 ? `${(a / 60).toFixed(1)} min` : `${(a / 3600).toFixed(2)} h`;
  return d === 0 ? "Δ 0" : `Δ ${d < 0 ? "−" : "+"}${txt}`;
}

function logRows(entries, synced) {
  const min = LOG_RANK[$("logLevel").value] ?? 1;
  const words = $("logFilter").value.trim().toLowerCase();
  return entries.filter((e) => (LOG_RANK[e.level] ?? 1) >= min && (!words || e.text.toLowerCase().includes(words)));
}

function logRow(e, synced) {
  const row = document.createElement("div");
  row.className = `logrow ${e.level}${synced ? " sync" : " nodelta"}`;
  if (synced && logPin != null && e.ts === logPin) row.classList.add("pin");
  const cell = (cls, text) => {
    const c = document.createElement("span");
    c.className = cls;
    c.textContent = text;
    row.append(c);
  };
  // Synced: the Pi's clock for all. Not synced: each log's own (the devices count from their start).
  const own = (e.src === "head" || e.src === "body") ? logUptime(e.up_ms) : logTime(e.ts);
  cell("t", synced ? logTime(e.ts) : own);
  if (synced) cell("d", logDelta(e.ts));
  cell(`s src-${e.src}`, LOG_NAMES[e.src] || e.src);
  cell("x", e.text);
  if (synced) row.onclick = () => { logPin = logPin === e.ts ? null : e.ts; showLogs(true); };
  return row;
}

function showLogs(keepScroll) {
  const view = $("logView");
  if (!logData) return;
  const synced = $("logSync").checked;
  const scrollers = [...view.querySelectorAll(".rows")];
  const atBottom = scrollers.map((r) => r.scrollTop + r.clientHeight >= r.scrollHeight - 4);
  const tops = scrollers.map((r) => r.scrollTop);
  view.replaceChildren();
  view.classList.toggle("split", !synced);
  const panes = synced
    ? [{ title: "One timeline on the Pi's clock", entries: logData.entries }]
    : Object.keys(logData.sources).map((src) => ({
        title: LOG_NAMES[src] || src, src, entries: logData.entries.filter((e) => e.src === src),
      }));
  panes.forEach((pane, i) => {
    let entries = logRows(pane.entries, synced);
    // Synced: by time (lines whose time is not known last); otherwise in each log's own order.
    if (synced) entries = entries.slice().sort((a, b) => (a.ts ?? Infinity) - (b.ts ?? Infinity));
    const box = document.createElement("div");
    box.className = "pane";
    const h = document.createElement("h3");
    h.textContent = pane.title + " ";
    const small = document.createElement("small");
    small.textContent = `${entries.length} line${entries.length === 1 ? "" : "s"}`
      + (!synced && (pane.src === "head" || pane.src === "body") ? " · time since it started" : "");
    h.append(small);
    const rows = document.createElement("div");
    rows.className = "rows";
    const frag = document.createDocumentFragment();
    for (const e of entries) frag.append(logRow(e, synced));
    rows.append(frag);
    box.append(h, rows);
    view.append(box);
    // Stay at the newest lines (the bottom) unless the reader scrolled up.
    rows.scrollTop = keepScroll && i < tops.length && !atBottom[i] ? tops[i] : rows.scrollHeight;
  });
}

function logInfoText(data) {
  const parts = [];
  for (const [src, info] of Object.entries(data.sources)) {
    let t = `${LOG_NAMES[src] || src}: `;
    if (!info.ok) t += info.error || "not available";
    else {
      t += `${info.count} lines`;
      if (info.started_at) t += `, started ${logTime(info.started_at)} (synced ±${info.sync_error_ms} ms)`;
      if (info.error) t += ` (${info.error})`;
    }
    parts.push(t);
  }
  return `${parts.join(" · ")} — read ${logTime(data.now)}`;
}

function loadLogs() {
  const sources = [...document.querySelectorAll("#logSources input:checked")].map((c) => c.value);
  if (!sources.length) { $("logInfo").textContent = "Choose at least one log."; return; }
  $("logRefresh").disabled = true;
  typed({ type: "logs", sources, limit: Number($("logLimit").value) }, (msg) => {
    $("logRefresh").disabled = false;
    if (!msg.ok || !msg.logs) { $("logInfo").textContent = msg.text || "the logs could not be read"; return; }
    const first = logData == null;
    logData = msg.logs;
    $("logInfo").textContent = logInfoText(logData);
    showLogs(!first);
  });
}

function setupLogs() {
  $("logRefresh").onclick = loadLogs;
  $("logSync").onchange = () => { logPin = null; showLogs(false); };
  $("logLevel").onchange = () => showLogs(true);
  $("logFilter").oninput = () => showLogs(true);
  $("logLimit").onchange = loadLogs;
  for (const c of document.querySelectorAll("#logSources input")) c.onchange = loadLogs;
  $("logAuto").onchange = (e) => {
    clearInterval(logTimer);
    logTimer = e.target.checked ? setInterval(() => { if (currentPage === "logs") loadLogs(); }, 5000) : null;
  };
  // The first look at the page reads the logs.
  window.addEventListener("hashchange", () => { if (location.hash === "#logs" && !logData) loadLogs(); });
}

function setupGeneric() {
  document.querySelectorAll("button[data-cmd]").forEach((b) => {
    // The tooltip says what it does, and the console command that does the same.
    b.title = `${b.title ? b.title + "\n" : ""}Console: ${b.dataset.cmd}`;
    b.onclick = () => {
      if (b.dataset.confirm && !confirm(b.dataset.confirm)) return;
      send(b.dataset.cmd);
    };
  });
  $("rotationApply").onclick = () => {
    const deg = $("rotation").value;
    const kind = deg === "90" || deg === "270" ? "portrait" : "landscape";
    if (confirm(`Switch the body to ${kind} (${deg}°)? It restarts and is back in about 10 s.`)) {
      send(`body rotate ${deg}`);
    }
  };
  $("cardShow").onclick = () => {
    const text = $("cardText").value.trim().replace(/\s+/g, " ");
    if (text) send(`body show ${text}`);
  };
  $("cmdForm").onsubmit = (e) => {
    e.preventDefault();
    const cmd = $("cmdInput").value.trim();
    if (cmd) send(cmd);
    $("cmdInput").select();
  };
}

setupEmotions();
setupHead();
setupGeneric();
setupFace();
setupScreenshot();
setupLooks();
setupTracking();
setupVoice();
setupClaude();
setupQuick();
setupCamera();
setupProfile();
setupSchedule();
setupCosts();
setupArchive();
setupChat();
setupPages();
setupTheme();
setupSecurity();
setupLogs();
setupHeadWifi();
$("calHeight").oninput = () => (calHeightTouched = true);
$("calOffsetX").oninput = () => (calOffsetTouched.x = true);
$("calOffsetY").oninput = () => (calOffsetTouched.y = true);
connect();
