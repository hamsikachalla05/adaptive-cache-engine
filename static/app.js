// app.js - dashboard UI. It only DRAWS state returned by the C engine (via Flask):
// snapshots, traces, statistics and switch history. No cache algorithm runs in JavaScript.
const $ = (id) => document.getElementById(id);
const esc = (s) => String(s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// One colour per policy/mode (optimized variants = lighter shade of the original).
const COLORS = {
  "LRU": "#4c8dff", "LFU": "#f0883e", "LFU + aging": "#f6b26b", "Second Chance": "#2fbfc9",
  "Adaptive (fixed)": "#a371f7", "Adaptive (dynamic)": "#c8a7ff",
};
const STATUS = { hit: "#3fb950", miss: "#f85149", evict: "#d29922", expire: "#db61a2", none: "#6b7381" };

async function post(url, body) {
  const res = await fetch(url, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body || {}) });
  const data = await res.json();
  if (!res.ok) throw new Error(data.error || res.statusText);
  return data;
}

// ---------------- tabs & tooltip ----------------
function showTab(name) {
  document.querySelectorAll(".tab, .panel").forEach((el) => el.classList.remove("active"));
  document.querySelector(`.tab[data-tab="${name}"]`).classList.add("active");
  $(name).classList.add("active");
}
document.querySelectorAll(".tab").forEach((tab) => tab.addEventListener("click", () => showTab(tab.dataset.tab)));

document.addEventListener("mousemove", (e) => {
  const target = e.target.closest("[data-tip]"), tip = $("tooltip");
  if (!target) { tip.classList.add("hidden"); return; }
  tip.innerHTML = target.dataset.tip;
  tip.classList.remove("hidden");
  tip.style.left = Math.min(e.clientX + 14, window.innerWidth - 340) + "px";
  tip.style.top = e.clientY + 16 + "px";
});

function tiles(target, items) {
  $(target).innerHTML = items.map(([label, value, cls, sub]) =>
    `<div class="stat ${cls || ""}"><div class="v">${value}</div><div class="l">${label}</div>${sub ? `<div class="s">${sub}</div>` : ""}</div>`).join("");
}

// Gantt-style timeline: rows of [{policy, start, end, hit_rate, reason}] from the C switch history.
function gantt(container, rows) {
  const total = Math.max(...rows.map((r) => r.total), 1);
  $(container).innerHTML = rows.map((row) => `<div class="gantt-row"><div class="label">${esc(row.label)}</div>
    <div class="gantt-track">${row.segments.map((s) => {
      const length = s.end - s.start + 1;
      const tip = `<b>${esc(s.policy)}</b>Requests ${s.start.toLocaleString()}–${s.end.toLocaleString()} (${length.toLocaleString()})<br>
        Live hit rate: ${s.hit_rate}%<br><span class="muted">${esc(s.reason)}</span>`;
      return `<div class="seg" style="flex:${length};background:${COLORS[s.policy]}" data-tip="${esc(tip)}">${length / total > 0.08 ? esc(s.policy) : ""}</div>`;
    }).join("")}</div></div>`).join("") +
    `<div class="gantt-axis"><div></div><div><span>request 1</span><span>${total.toLocaleString()}</span></div></div>`;
}

// ================= A. SIMULATOR =================
let queue = [], outcomes = [], queuePos = 0, playing = false, lastState = null, history = [];

// One row per request: what each frame holds AFTER the request (from the C snapshot).
function historyRow(state, key) {
  const s = state.stats, facts = traceFacts(state.trace);
  const frame = (e, i) => {
    if (!e.in_use) return '<span class="frame empty">—</span>';
    const meta = s.policy === "LFU" ? ` f=${e.frequency}` : s.policy === "Second Chance" ? ` r=${e.ref_bit}` : "";
    const cls = e.key === key ? (state.hit ? "used" : "new") : "";
    const hand = s.policy === "Second Chance" && i === s.hand ? " at-hand" : "";
    return `<span class="frame ${cls}${hand}">${esc(e.key)}${meta}</span>`;
  };
  const result = facts.expired ? '<span class="pill EXPIRED">EXPIRED</span>' : state.hit ? '<span class="pill HIT">HIT</span>' : '<span class="pill MISS">MISS</span>';
  const note = facts.adaptive && facts.adaptive.includes("Switched") ? `switched to ${s.policy}` : facts.aging ? "counts halved (aging)" : "";
  return { key, result, frames: state.entries.map(frame).join(""), evicted: facts.evicted || "—", policy: s.policy, note };
}

function drawHistory() {
  const policy = lastState ? lastState.stats.policy : "LRU";
  $("history-hint").textContent = policy === "LRU" ? "order = MRU → LRU (left is most recent)"
    : policy === "LFU" ? "frames in slot order · f = frequency" : "frames in slot order · r = reference bit · underline = hand";
  $("sim-history").innerHTML = "<tr><th>#</th><th>Request</th><th>Result</th><th>Frames after</th><th>Evicted</th><th>Policy</th><th>Note</th></tr>" +
    (history.length ? history.map((h, i) => `<tr><td>${i + 1}</td><td class="mono">${esc(h.key)}</td><td>${h.result}</td><td>${h.frames}</td>
      <td class="mono">${esc(h.evicted)}</td><td>${h.policy}</td><td class="muted">${h.note}</td></tr>`).join("")
      : '<tr><td colspan="7" class="muted">Send a request or press Step / Play to fill this table.</td></tr>');
  const box = document.querySelector(".history");
  box.scrollTop = box.scrollHeight;                 // keep the newest row in view
}

// Pause between Play steps in ms (slider value). Slow by default so each step can be explained.
function speed() { return Number($("sim-speed").value); }
$("sim-speed").oninput = () => ($("sim-speed-label").textContent = (speed() / 1000).toFixed(2).replace(/\.?0+$/, "") + " s");

async function simReset() {
  stopPlay();
  const policy = $("sim-policy").value;
  $("adaptive-config").classList.toggle("hidden", !policy.startsWith("adaptive"));
  $("aging-config").classList.toggle("hidden", policy !== "lfu_aging");
  const state = await post("/api/sim/reset", {
    policy, capacity: $("sim-capacity").value, window: $("sim-window").value,
    interval: $("sim-interval").value, threshold: $("sim-threshold").value, aging: $("sim-aging").value,
  });
  lastState = null;
  history = [];
  loadQueue();
  render(state, null);
  drawHistory();
}

async function simSend(key) {
  if (!key) return null;
  try {
    const state = await post("/api/sim/request", { key });
    await animateSweep(state);
    render(state, key);
    history.push(historyRow(state, key));
    drawHistory();
    return state;
  } catch (err) { alert(err.message); stopPlay(); return null; }
}

function loadQueue() {
  queue = $("sim-seq").value.split(/[\s,]+/).filter(Boolean);
  outcomes = [];
  queuePos = 0;
  drawQueue();
}

function drawQueue() {
  $("sim-queue").innerHTML = queue.map((k, i) =>
    `<span class="${i < queuePos ? "done " + (outcomes[i] ? "h" : "m") : i === queuePos ? "next" : ""}">${esc(k)}</span>`).join("");
}

async function step() {
  if (queuePos >= queue.length) { stopPlay(); return false; }
  const index = queuePos++;
  const state = await simSend(queue[index]);
  outcomes[index] = state && state.hit;
  drawQueue();
  return true;
}

async function play() {
  if (playing) { stopPlay(); return; }
  if (queuePos >= queue.length) loadQueue();
  playing = true;
  $("sim-play").textContent = "Pause";
  while (playing && await step()) await sleep(speed());
  stopPlay();
}

function stopPlay() { playing = false; $("sim-play").textContent = "Play"; }

// Second Chance: replay the hand movement described by the C trace before drawing the result.
async function animateSweep(state) {
  if (state.stats.policy !== "Second Chance" || !lastState || lastState.stats.policy !== "Second Chance") return;
  const visited = state.trace.filter((l) => /^(SECOND CHANCE|EVICT): hand at slot/.test(l))
    .map((l) => Number(l.match(/slot (\d+)/)[1]));
  for (const slot of visited) {
    rotateHand(slot, lastState.entries.length);
    document.querySelectorAll(".clock .node").forEach((n) => n.classList.toggle("sweep", Number(n.dataset.slot) === slot));
    await sleep(Math.min(1200, speed() / 3));        // one clock-hand move at a time, visibly
  }
}

function rotateHand(slot, n) {
  const hand = document.querySelector(".hand");
  if (hand) hand.style.transform = `rotate(${-90 + (360 * slot) / n}deg)`;
}

// Facts about the last operation, read from the C trace lines.
function traceFacts(trace) {
  const quoted = (prefix) => { const line = trace.find((l) => l.startsWith(prefix)); const m = line && line.match(/'([^']+)'/); return m ? m[1] : null; };
  return { evicted: quoted("EVICT"), inserted: quoted("INSERT"), expired: quoted("EXPIRED"), aging: trace.some((l) => l.startsWith("AGING")),
    adaptive: trace.find((l) => l.startsWith("ADAPTIVE")) };
}

function render(state, key) {
  const s = state.stats, policy = s.policy, facts = traceFacts(state.trace);
  const modeTiles = state.mode_label === policy ? [["Policy", policy]] : [["Mode", state.mode_label], ["Active policy", policy]];
  tiles("sim-stats", modeTiles.concat([["Hits", s.hits, "hit"], ["Misses", s.misses, "miss"], ["Hit rate", s.hit_rate + "%"],
    ["Evictions", s.evictions, "evict"], ["Expirations", s.expirations, "expire"], ["Size", `${s.size} / ${s.capacity}`]]));

  let outcome = "";
  if (key) {
    outcome = `<span class="req">request</span><span class="chip ins" style="background:none;border:1px solid var(--line-strong);color:var(--text)">${esc(key)}</span>`;
    outcome += facts.expired ? '<span class="chip expire">EXPIRED → MISS</span>' : state.hit ? '<span class="chip hit">HIT</span>' : '<span class="chip miss">MISS</span>';
    if (facts.inserted) outcome += `<span class="chip ins">inserted ${esc(facts.inserted)}</span>`;
    if (facts.evicted) outcome += `<span class="chip evict">evicted ${esc(facts.evicted)}</span>`;
    if (facts.aging) outcome += '<span class="chip evict">frequencies aged</span>';
    if (facts.adaptive && facts.adaptive.includes("Switched")) outcome += '<span class="chip adapt">policy switched</span>';
  }
  $("sim-outcome").innerHTML = outcome;

  const cls = (e) => [e.key === key ? (state.hit ? "touched" : "inserted") : "", e.next_victim ? "victim" : ""].join(" ");
  const before = positions();
  if (policy === "LRU") drawLRU(state, cls, facts);
  else if (policy === "LFU") drawLFU(state, cls);
  else drawClock(state, cls);
  if (lastState && lastState.stats.policy === policy) animateMoves(before);
  lastState = state;

  const buckets = {};
  state.entries.filter((e) => e.in_use).forEach((e) => (buckets[e.bucket] = buckets[e.bucket] || []).push(e.key));
  $("hash-view").innerHTML = `<span class="muted">Hash table (${s.capacity * 2} buckets) key → bucket:</span>` +
    Object.keys(buckets).sort((a, b) => a - b).map((b) =>
      `<span class="bk ${buckets[b].length > 1 ? "col" : ""}" ${buckets[b].length > 1 ? 'title="collision: chained in one bucket"' : ""}>[${b}] ${buckets[b].map(esc).join(" → ")}</span>`).join("");

  $("sim-trace").innerHTML = state.trace.length ? state.trace.map((l) => `<li>${esc(l)}</li>`).join("") : '<li class="muted">No operation yet</li>';
  const adaptive = state.mode.startsWith("adaptive");
  $("adaptive-card").classList.toggle("hidden", !adaptive);
  if (adaptive) renderAdaptive(state);
}

function drawLRU(state, cls, facts) {
  $("viz-title").textContent = "LRU · doubly linked list (left = most recent, right = next to evict)";
  const last = state.entries.length - 1;
  const conn = '<div class="conn"><b>→</b>next<br>prev<b>←</b></div>';
  const nodes = state.entries.map((e, i) => `<div class="node ${cls(e)}" data-key="${esc(e.key)}">
      ${i === 0 ? '<span class="tag mru">MRU</span>' : i === last ? '<span class="tag lru">LRU</span>' : ""}
      <div class="k">${esc(e.key)}</div><div class="m">bucket ${e.bucket}</div></div>`);
  const ghost = facts.evicted ? `${conn.replace("next", "&nbsp;").replace("prev", "&nbsp;")}<div class="node ghost"><span class="tag gone">EVICTED</span><div class="k">${esc(facts.evicted)}</div><div class="m">freed</div></div>` : "";
  $("viz").innerHTML = `<div class="list"><span class="sentinel">head</span>${conn}${nodes.join(conn)}${nodes.length ? conn : ""}<span class="sentinel">tail</span>${ghost}</div>`;
}

function drawLFU(state, cls) {
  const s = state.stats;
  $("viz-title").textContent = "LFU · frequency per entry" + (s.lfu_aging_interval ? ` · aging every ${s.lfu_aging_interval} lookups (${s.agings} so far)` : " · no aging");
  const maxFreq = Math.max(1, ...state.entries.map((e) => e.frequency));
  $("viz").innerHTML = `<div class="lfu">${state.entries.map((e) => e.in_use
    ? `<div class="lfu-row ${cls(e)}" data-key="${esc(e.key)}"><span class="slot">slot ${e.slot}</span><span class="k">${esc(e.key)}</span>
       <div class="track"><div class="fill" style="width:${(100 * e.frequency) / maxFreq}%"></div></div>
       <span class="info">freq ${e.frequency} · t=${e.last_used}</span></div>`
    : `<div class="lfu-row empty"><span class="slot">slot ${e.slot}</span><span class="k">—</span><div></div><span class="info">empty</span></div>`).join("")}</div>`;
}

function drawClock(state, cls) {
  const s = state.stats, n = state.entries.length, r = 125;
  $("viz-title").textContent = "Second Chance · circular array with reference bits and a clock hand";
  const nodes = state.entries.map((e, i) => {
    const a = (-90 + (360 * i) / n) * Math.PI / 180;
    const pos = `left:${190 + r * Math.cos(a)}px;top:${165 + r * Math.sin(a)}px`;
    return e.in_use
      ? `<div class="node ${cls(e)}" data-slot="${i}" style="${pos}"><div class="m">slot ${i}</div><div class="k">${esc(e.key)}</div>
         <span class="bit b${e.ref_bit}"><i></i>ref ${e.ref_bit}</span></div>`
      : `<div class="node empty" data-slot="${i}" style="${pos}"><div class="m">slot ${i}</div><div class="k">—</div></div>`;
  });
  $("viz").innerHTML = `<div class="clock"><div class="ring"></div><div class="hand"></div><div class="hub">hand → slot ${s.hand}</div>${nodes.join("")}</div>`;
  rotateHand(s.hand, n);
}

// FLIP animation: remember where each keyed node was, then slide it from there to its new place.
function positions() {
  const map = {};
  document.querySelectorAll("#viz [data-key]").forEach((el) => (map[el.dataset.key] = el.getBoundingClientRect()));
  return map;
}
function animateMoves(before) {
  document.querySelectorAll("#viz [data-key]").forEach((el) => {
    const old = before[el.dataset.key];
    if (!old) { el.classList.add("enter"); requestAnimationFrame(() => requestAnimationFrame(() => el.classList.remove("enter"))); return; }
    const now = el.getBoundingClientRect();
    const dx = old.left - now.left, dy = old.top - now.top;
    if (!dx && !dy) return;
    const base = el.style.transform || "";
    el.style.transition = "none";
    el.style.transform = `translate(${dx}px, ${dy}px) ${base}`;
    el.offsetWidth;                                   // force layout so the next change animates
    el.style.transition = "";
    el.style.transform = base;
  });
}

function rateBars(rates, active) {
  return `<div class="bars">${Object.entries(rates).map(([name, rate]) =>
    `<div class="bar ${name === active ? "active" : ""}"><span>${name}</span><div class="track"><div class="fill" style="width:${rate}%;background:${COLORS[name]}"></div></div><span>${rate.toFixed(1)}%</span></div>`).join("")}</div>`;
}

function renderAdaptive(state) {
  const s = state.stats;
  $("adaptive-meta").textContent = s.dynamic
    ? `dynamic schedule · next check in ${s.current_interval} requests · ${s.early_evaluations} early checks`
    : `fixed schedule · checks every ${s.current_interval} requests`;
  $("adaptive-active").textContent = s.policy;
  $("adaptive-active").style.color = COLORS[s.policy];
  $("adaptive-counts").textContent = `${s.evaluations} evaluations · ${s.switches} switches · ${s.eval_ms} ms overhead`;
  $("adaptive-reason").textContent = state.reason;
  $("adaptive-rates").innerHTML = rateBars(s.last_rates, s.policy);
  gantt("sim-gantt", [{ label: state.mode_label, segments: state.segments, total: s.hits + s.misses }]);
}

$("sim-apply").onclick = simReset;
$("sim-policy").onchange = simReset;
$("sim-send").onclick = () => { simSend($("sim-key").value.trim()); $("sim-key").select(); };
$("sim-key").onkeydown = (e) => { if (e.key === "Enter") $("sim-send").click(); };
$("sim-seq").onchange = loadQueue;
$("sim-step").onclick = () => { stopPlay(); step(); };
$("sim-play").onclick = play;
$("sim-random").onclick = () => {
  const letters = "ABCDEFGH";
  $("sim-seq").value = Array.from({ length: 20 }, () => letters[Math.floor(Math.random() * letters.length)]).join(" ");
  loadQueue();
};

// ================= B. BENCHMARK =================
const charts = {};
let lastBench = null;
if (window.Chart) {
  Chart.defaults.font.family = '"Inter", "Segoe UI", system-ui, sans-serif';
  Chart.defaults.color = "#8d96a5";
  Chart.defaults.borderColor = "#2a2f38";
}

function chart(id, config) {
  if (!window.Chart) return;
  if (charts[id]) charts[id].destroy();
  charts[id] = new Chart($(id), config);
}

function barChart(id, labels, values, unit) {
  chart(id, { type: "bar",
    data: { labels, datasets: [{ data: values, backgroundColor: labels.map((l) => COLORS[l]), borderRadius: 4, maxBarThickness: 44 }] },
    options: { plugins: { legend: { display: false }, tooltip: { callbacks: { label: (c) => `${c.parsed.y.toLocaleString()} ${unit}` } } },
      animation: { duration: 300 }, scales: { y: { beginAtZero: true }, x: { grid: { display: false }, ticks: { font: { size: 11 } } } } } });
}

$("b-workload").onchange = () => $("b-custom-wrap").classList.toggle("hidden", $("b-workload").value !== "custom");

async function runBenchmark() {
  const body = {};
  ["workload", "capacity", "requests", "unique", "seed", "interval", "threshold", "aging", "repeats", "custom"]
    .forEach((f) => (body[f] = $("b-" + f).value));
  $("b-run").disabled = true;
  $("b-status").textContent = "Running in C…";
  try {
    const data = await post("/api/benchmark", body);
    lastBench = { ...data, workload: body.workload };
    renderBench(data);
    $("b-status").textContent = `${data.results[0].requests.toLocaleString()} requests · ${data.unique_keys} unique keys · median of ${data.repeats} runs`;
  } catch (err) { $("b-status").textContent = "Error: " + err.message; }
  $("b-run").disabled = false;
}
$("b-run").onclick = runBenchmark;

function delta(after, before, higherIsBetter, unit) {
  const d = after - before;
  if (Math.abs(d) < 1e-9) return '<span class="muted">no change</span>';
  const good = higherIsBetter ? d > 0 : d < 0;
  return `<span class="delta ${good ? "up" : "down"}">${d > 0 ? "+" : ""}${d.toFixed(2)}${unit}</span>`;
}

function compareCard(title, a, b, rows) {
  return `<div class="card"><h4>${title}</h4><table><tr><th></th><th>${a.policy}</th><th>${b.policy}</th><th>Change</th></tr>${
    rows.map(([label, field, higher, unit]) => `<tr><td>${label}</td><td>${a[field]}</td><td>${b[field]}</td><td>${delta(b[field], a[field], higher, unit)}</td></tr>`).join("")
  }</table></div>`;
}

function renderBench(data) {
  $("b-output").classList.remove("hidden");
  $("b-csv").disabled = false;
  const r = data.results, labels = r.map((x) => x.policy);
  const m = Object.fromEntries(r.map((x) => [x.mode, x]));
  const best = r.reduce((a, b) => (b.hit_rate > a.hit_rate ? b : a));
  const fastest = r.reduce((a, b) => (b.ns_per_request < a.ns_per_request ? b : a));
  const evalCut = m.adaptive.eval_ms ? 100 * (1 - m.adaptive_dynamic.eval_ms / m.adaptive.eval_ms) : 0;
  const metric = (label, value, sub, color) => `<div class="stat" style="border-left-color:${color}"><div class="l">${label}</div><div class="v">${value}</div><div class="s">${sub}</div></div>`;
  $("b-metrics").innerHTML =
    metric("Highest hit rate", `${best.hit_rate}%`, best.policy, COLORS[best.policy]) +
    metric("Fastest C time", `${fastest.ns_per_request} ns/req`, fastest.policy, COLORS[fastest.policy]) +
    metric("Dynamic adaptive: evaluation overhead", `${evalCut >= 0 ? "−" : "+"}${Math.abs(evalCut).toFixed(0)}%`,
      `${m.adaptive.evaluations} → ${m.adaptive_dynamic.evaluations} evaluations · hit rate ${delta(m.adaptive_dynamic.hit_rate, m.adaptive.hit_rate, true, " pts")}`, COLORS["Adaptive (dynamic)"]) +
    metric("LFU aging vs standard LFU", `${(m.lfu_aging.hit_rate - m.lfu.hit_rate >= 0 ? "+" : "")}${(m.lfu_aging.hit_rate - m.lfu.hit_rate).toFixed(2)} pts`,
      `hit rate ${m.lfu.hit_rate}% → ${m.lfu_aging.hit_rate}%`, COLORS["LFU + aging"]);

  barChart("c-hit", labels, r.map((x) => x.hit_rate), "%");
  barChart("c-time", labels, r.map((x) => x.ns_per_request), "ns/request");
  barChart("c-evict", labels, r.map((x) => x.evictions), "evictions");
  chart("c-curve", { type: "line",
    data: { labels: r[0].curve.map((_, i) => ((i + 1) * data.curve_step).toLocaleString()),
      datasets: r.map((x) => ({ label: x.policy, data: x.curve, borderColor: COLORS[x.policy], backgroundColor: COLORS[x.policy],
        borderWidth: x.mode.startsWith("adaptive") ? 2.5 : 1.5, pointRadius: 0, tension: 0.25 })) },
    options: { interaction: { mode: "index", intersect: false }, animation: { duration: 300 },
      plugins: { legend: { position: "bottom", labels: { boxWidth: 10, boxHeight: 10 } } },
      scales: { y: { beginAtZero: true, max: 100, title: { display: true, text: "hit rate %" } },
        x: { title: { display: true, text: "requests processed" }, ticks: { maxTicksLimit: 10 }, grid: { display: false } } } } });
  gantt("b-gantt", [{ label: "Adaptive (fixed)", segments: m.adaptive.segments, total: m.adaptive.requests },
    { label: "Adaptive (dynamic)", segments: m.adaptive_dynamic.segments, total: m.adaptive_dynamic.requests }]);

  $("b-compare").innerHTML =
    compareCard("Original LFU vs LFU + aging", m.lfu, m.lfu_aging,
      [["Hit rate %", "hit_rate", true, ""], ["Evictions", "evictions", false, ""], ["ns / request", "ns_per_request", false, ""]]) +
    compareCard("Adaptive: fixed vs dynamic interval", m.adaptive, m.adaptive_dynamic,
      [["Hit rate %", "hit_rate", true, ""], ["C time (ms)", "time_ms", false, ""], ["Evaluation overhead (ms)", "eval_ms", false, ""],
       ["Evaluations", "evaluations", false, ""], ["Switches", "switches", false, ""]]);

  const adaptiveCell = (x, v) => (x.mode.startsWith("adaptive") ? v : "—");
  const head = ["Mode", "Hits", "Misses", "Hit rate", "Evictions", "C time (ms)", "ns/req", "Est. memory (KB)", "Evaluations (early)", "Eval (ms)", "Switches", "LFU agings", "Final policy"];
  $("b-table").innerHTML = `<tr>${head.map((h) => `<th>${h}</th>`).join("")}</tr>` + r.map((x) =>
    `<tr class="${x.hit_rate === best.hit_rate ? "best" : ""}"><td><span class="dot" style="background:${COLORS[x.policy]}"></span>${x.policy}</td>
     <td>${x.hits}</td><td>${x.misses}</td><td>${x.hit_rate}%</td><td>${x.evictions}</td><td>${x.time_ms}</td><td>${x.ns_per_request}</td>
     <td>${(x.memory_bytes_estimate / 1024).toFixed(1)}</td><td>${adaptiveCell(x, `${x.evaluations} (${x.early_evaluations})`)}</td>
     <td>${adaptiveCell(x, x.eval_ms)}</td><td>${adaptiveCell(x, x.switches)}</td><td>${x.mode === "lfu_aging" ? x.agings : "—"}</td><td>${x.final_policy}</td></tr>`).join("");
}

$("b-csv").onclick = () => {
  const cols = ["policy", "requests", "hits", "misses", "hit_rate", "evictions", "time_ms", "ns_per_request",
    "memory_bytes_estimate", "evaluations", "early_evaluations", "eval_ms", "switches", "agings", "final_policy"];
  const rows = [["workload", ...cols].join(",")].concat(lastBench.results.map((x) => [lastBench.workload, ...cols.map((c) => x[c])].join(",")));
  const link = document.createElement("a");
  link.href = URL.createObjectURL(new Blob([rows.join("\n")], { type: "text/csv" }));
  link.download = `benchmark_${lastBench.workload}.csv`;
  link.click();
};

// ================= D. API DEMO =================
const apiLog = [];

async function applyApiConfig() {
  const data = await post("/api/demo/config", { policy: $("a-policy").value, ttl: $("a-ttl").value });
  $("a-response").textContent = `Cache recreated: ${data.policy}, TTL ${data.ttl ? data.ttl + " s" : "off"}`;
}
$("a-apply").onclick = applyApiConfig;

async function apiFetch(key) {
  try {
    const data = await post("/api/demo/fetch", { key, mode: $("a-mode").value, delay_ms: $("a-delay").value });
    apiLog.push(data);
    $("a-response").textContent = JSON.stringify(data.response, null, 2);
    renderApi();
  } catch (err) { $("a-response").textContent = "Error: " + err.message; }
}

function avg(list) { return list.length ? list.reduce((a, b) => a + b, 0) / list.length : 0; }
const STATUS_COLOR = { HIT: STATUS.hit, MISS: STATUS.miss, EXPIRED: STATUS.expire, "NO CACHE": STATUS.none };

function renderApi() {
  const by = (...st) => apiLog.filter((x) => st.includes(x.status)).map((x) => x.latency_ms);
  const hit = avg(by("HIT")), miss = avg(by("MISS", "EXPIRED")), uncached = avg(by("NO CACHE"));
  const slow = uncached || miss, last = apiLog[apiLog.length - 1];
  tiles("a-summary", [["Requests", apiLog.length], ["Hits", by("HIT").length, "hit"], ["Misses", by("MISS").length, "miss"],
    ["Expired", by("EXPIRED").length, "expire"], ["Speed-up on hit", hit && slow ? (slow / hit).toFixed(0) + "×" : "—"],
    ["Policy · TTL", `${last.policy} · ${last.ttl ? last.ttl + "s" : "off"}`]]);

  const rows = [["Cache hit (C engine)", hit, STATUS.hit, by("HIT").length], ["Cache miss / expired", miss, STATUS.miss, by("MISS", "EXPIRED").length],
    ["No cache", uncached, STATUS.none, by("NO CACHE").length]].filter((x) => x[3]);
  const max = Math.max(...rows.map((x) => x[1]), 1e-9);
  $("a-versus").innerHTML = rows.map(([label, value, color, n]) => `<div class="bar"><span>${label} <span class="muted">(${n})</span></span>
    <div class="track"><div class="fill" style="width:${Math.max(0.6, (100 * value) / max)}%;background:${color}"></div></div><span>${value < 1 ? value.toFixed(3) : value.toFixed(1)} ms</span></div>`).join("");

  $("a-log").innerHTML = "<tr><th>#</th><th>Key</th><th>Status</th><th>Latency (ms)</th></tr>" +
    apiLog.slice().reverse().slice(0, 12).map((x, i) => `<tr><td>${apiLog.length - i}</td><td>${esc(x.key)}</td>
      <td><span class="pill ${x.status.split(" ")[0]}">${x.status}</span></td><td>${x.latency_ms}</td></tr>`).join("");
  if (!window.Chart) return;
  const data = { labels: apiLog.map((x, i) => `${i + 1}: ${x.key}`),
    datasets: [{ data: apiLog.map((x) => x.latency_ms), backgroundColor: apiLog.map((x) => STATUS_COLOR[x.status]), borderRadius: 3, maxBarThickness: 28,
      minBarLength: 4 }] };   // keep sub-millisecond hits visible next to slow misses
  if (charts.latency) { charts.latency.data = data; charts.latency.update(); return; }
  chart("c-latency", { type: "bar", data,
    options: { plugins: { legend: { display: false }, tooltip: { callbacks: { label: (c) => `${apiLog[c.dataIndex].status}: ${c.parsed.y} ms` } } },
      animation: { duration: 200 }, scales: { y: { beginAtZero: true, title: { display: true, text: "ms" } }, x: { grid: { display: false } } } } });
  charts.latency = charts["c-latency"];
}

$("a-send").onclick = () => apiFetch($("a-key").value.trim());
$("a-batch").onclick = async () => {
  for (const key of $("a-batch-keys").value.split(/\s+/).filter(Boolean)) await apiFetch(key);
};

// ================= scripted demos: /?demo=lru|lfu|sc|adaptive|bench|api =================
// Replays a fixed scenario (used for screenshots and as a quick live-demo shortcut).
const DEMOS = {
  lru: { policy: "lru", capacity: 4, seq: "A B C D A E" },
  lfu: { policy: "lfu", capacity: 4, seq: "A A A B B C D E" },
  sc: { policy: "second_chance", capacity: 5, seq: "A B C D E B F" },
  adaptive: { policy: "adaptive_dynamic", capacity: 2, seq: "H H X1 X2 H X3 X4 H X5 X6 H X7 H X8 X9 H X10 X11 H" },
};

async function runDemo(name) {
  if (DEMOS[name]) {
    const d = DEMOS[name];
    $("sim-policy").value = d.policy;
    $("sim-capacity").value = d.capacity;
    $("sim-seq").value = d.seq;
    await simReset();
    while (await step()) await sleep(60);
  } else if (name === "bench") {
    showTab("bench");
    $("b-workload").value = "changing";
    await runBenchmark();
  } else if (name === "api") {
    showTab("api");
    $("a-ttl").value = 0.5;
    $("a-delay").value = 250;
    await applyApiConfig();
    $("a-mode").value = "uncached";
    await apiFetch("p1");
    await apiFetch("p2");
    $("a-mode").value = "cached";
    for (const key of "p1 p1 p1 p2 p2 p3 p1 p1 p2".split(" ")) await apiFetch(key);
  }
}

simReset().then(() => {
  const demo = new URLSearchParams(location.search).get("demo");
  if (demo) runDemo(demo);
});
