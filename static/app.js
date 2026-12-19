// app.js - dashboard UI. It only DRAWS state returned by the C engine (via Flask);
// no cache algorithm is implemented in JavaScript.
const $ = (id) => document.getElementById(id);
const esc = (s) => String(s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

async function post(url, body) {
  const res = await fetch(url, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body || {}) });
  const data = await res.json();
  if (!res.ok) throw new Error(data.error || res.statusText);
  return data;
}

// ---------------- tabs ----------------
document.querySelectorAll(".tab").forEach((tab) => tab.addEventListener("click", () => {
  document.querySelectorAll(".tab, .panel").forEach((el) => el.classList.remove("active"));
  tab.classList.add("active");
  $(tab.dataset.tab).classList.add("active");
}));

function statTiles(target, items) {
  $(target).innerHTML = items.map(([label, value]) =>
    `<div class="stat"><div class="v">${value}</div><div class="l">${label}</div></div>`).join("");
}

// ================= A. SIMULATOR =================
let queue = [], queuePos = 0, playing = false, lastState = null;

function speed() { return 1650 - Number($("sim-speed").value); }

async function simReset() {
  stopPlay();
  const policy = $("sim-policy").value;
  $("adaptive-config").classList.toggle("hidden", policy !== "adaptive");
  const state = await post("/api/sim/reset", {
    policy, capacity: $("sim-capacity").value, window: $("sim-window").value,
    interval: $("sim-interval").value, threshold: $("sim-threshold").value,
  });
  loadQueue();
  render(state, null);
}

async function simSend(key) {
  if (!key) return;
  try {
    const state = await post("/api/sim/request", { key });
    await animateSweep(state);
    render(state, key);
  } catch (err) { alert(err.message); stopPlay(); }
}

function loadQueue() {
  queue = $("sim-seq").value.split(/[\s,]+/).filter(Boolean);
  queuePos = 0;
  drawQueue();
}

function drawQueue() {
  $("sim-queue").innerHTML = queue.map((k, i) =>
    `<span class="${i < queuePos ? "done" : i === queuePos ? "next" : ""}">${esc(k)}</span>`).join("");
}

async function step() {
  if (queuePos >= queue.length) { stopPlay(); return false; }
  const key = queue[queuePos++];
  drawQueue();
  await simSend(key);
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
    await sleep(Math.min(450, speed() / 2));
  }
}

function rotateHand(slot, n) {
  const hand = document.querySelector(".hand");
  if (hand) hand.style.transform = `rotate(${-90 + (360 * slot) / n}deg)`;
}

function render(state, key) {
  lastState = state;
  const s = state.stats, policy = s.policy;
  statTiles("sim-stats", [["Active policy", policy], ["Hits", s.hits], ["Misses", s.misses],
    ["Hit rate", s.hit_rate + "%"], ["Evictions", s.evictions], ["Size", `${s.size}/${s.capacity}`]]);
  const badge = $("sim-result");
  badge.className = "badge" + (key ? (state.hit ? " hit" : " miss") : "");
  badge.textContent = key ? `${key}: ${state.hit ? "HIT" : "MISS"}` : "";
  const cls = (e) => (e.key === key ? (state.hit ? "touched" : "inserted") : "");

  if (policy === "LRU") {
    $("viz-title").textContent = "LRU · doubly linked list (head = most recent)";
    const nodes = state.entries.map((e, i) => `<div class="node ${cls(e)}">
        ${i === 0 ? '<div class="end-label">MRU</div>' : ""}${i === state.entries.length - 1 && i > 0 ? '<div class="end-label">LRU</div>' : ""}
        <div class="k">${esc(e.key)}</div><div class="m">bucket ${e.bucket}</div></div>`);
    $("viz").innerHTML = `<div class="list"><span class="sentinel">head</span><span class="link">⇄</span>${nodes.join('<span class="link">⇄</span>')}${nodes.length ? '<span class="link">⇄</span>' : ""}<span class="sentinel">tail</span></div>`;
  } else if (policy === "LFU") {
    $("viz-title").textContent = "LFU · entry array with frequency and last-use time";
    $("viz").innerHTML = `<div class="slots">${state.entries.map((e) => e.in_use
      ? `<div class="node ${cls(e)}"><div class="m">slot ${e.slot}</div><div class="k">${esc(e.key)}</div>
         <div class="m">freq ${e.frequency} · t=${e.last_used}</div></div>`
      : `<div class="node empty"><div class="m">slot ${e.slot}</div><div class="k">—</div><div class="m">empty</div></div>`).join("")}</div>`;
  } else {
    $("viz-title").textContent = "Second Chance · circular array, reference bits, clock hand";
    const n = state.entries.length, r = 115;
    const nodes = state.entries.map((e, i) => {
      const a = (-90 + (360 * i) / n) * Math.PI / 180;
      const pos = `left:${170 + r * Math.cos(a)}px;top:${150 + r * Math.sin(a)}px`;
      return e.in_use
        ? `<div class="node ${cls(e)}" data-slot="${i}" style="${pos}"><div class="m">slot ${i}</div><div class="k">${esc(e.key)}</div>
           <span class="bit b${e.ref_bit}">ref ${e.ref_bit}</span></div>`
        : `<div class="node empty" data-slot="${i}" style="${pos}"><div class="m">slot ${i}</div><div class="k">—</div></div>`;
    });
    $("viz").innerHTML = `<div class="clock"><div class="hand"></div><div class="hub">hand → ${s.hand}</div>${nodes.join("")}</div>`;
    rotateHand(s.hand, n);
  }

  // hash table: which bucket each key hashed to (collisions highlighted)
  const buckets = {};
  state.entries.filter((e) => e.in_use).forEach((e) => (buckets[e.bucket] = buckets[e.bucket] || []).push(e.key));
  $("hash-view").innerHTML = `<span class="muted">hash table (${s.capacity * 2} buckets):</span>` +
    Object.keys(buckets).sort((a, b) => a - b).map((b) =>
      `<span class="bk ${buckets[b].length > 1 ? "col" : ""}">[${b}] → ${buckets[b].map(esc).join(" → ")}</span>`).join("");

  $("sim-trace").innerHTML = state.trace.length ? state.trace.map((l) => `<li>${esc(l)}</li>`).join("") : '<li class="muted">No operation yet</li>';

  const adaptive = state.mode === "adaptive";
  $("adaptive-card").classList.toggle("hidden", !adaptive);
  if (adaptive) renderAdaptive(state);
}

function rateBars(rates, active) {
  return `<div class="bars">${Object.entries(rates).map(([name, rate]) =>
    `<div class="bar ${name === active ? "active" : ""}"><span>${name}</span><div class="track"><div class="fill" style="width:${rate}%"></div></div><span>${rate.toFixed(1)}%</span></div>`).join("")}</div>`;
}

function timeline(history) {
  return history.length ? `<div class="timeline">${history.map((h) =>
    `<span class="ev">#${h.request}: ${h.from} → ${h.to}</span>`).join("")}</div>` : '<span class="muted">No switches yet.</span>';
}

function renderAdaptive(state) {
  const s = state.stats;
  $("adaptive-reason").textContent = state.reason;
  $("adaptive-rates").innerHTML = `<div class="muted">Replay hit rates from the last evaluation
    (${s.evaluations} evaluations, ${s.switches} switches, ${s.eval_ms} ms total overhead)</div>` + rateBars(s.last_rates, s.policy);
  $("adaptive-history").innerHTML = timeline(state.history);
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
const COLORS = ["#2f5bea", "#1f8a4c", "#b7791f", "#7a4fd6"];

function barChart(id, labels, values) {
  if (!window.Chart) return;
  if (charts[id]) charts[id].destroy();
  charts[id] = new Chart($(id), {
    type: "bar",
    data: { labels, datasets: [{ data: values, backgroundColor: COLORS, borderRadius: 4, maxBarThickness: 48 }] },
    options: { plugins: { legend: { display: false } }, scales: { y: { beginAtZero: true } }, animation: { duration: 400 } },
  });
}

$("b-workload").onchange = () => $("b-custom-wrap").classList.toggle("hidden", $("b-workload").value !== "custom");

$("b-run").onclick = async () => {
  const body = {};
  ["workload", "capacity", "requests", "unique", "seed", "interval", "threshold", "repeats", "custom"]
    .forEach((f) => (body[f] = $("b-" + f).value));
  $("b-run").disabled = true;
  $("b-status").textContent = "Running in C…";
  try {
    const data = await post("/api/benchmark", body);
    lastBench = { ...data, workload: body.workload };
    renderBench(data);
    $("b-status").textContent = `${data.results[0].requests.toLocaleString()} requests, ${data.unique_keys} unique keys, median of ${data.repeats} runs`;
  } catch (err) { $("b-status").textContent = "Error: " + err.message; }
  $("b-run").disabled = false;
};

function renderBench(data) {
  $("b-output").classList.remove("hidden");
  $("b-csv").disabled = false;
  const r = data.results, labels = r.map((x) => x.policy);
  const best = r.filter((x) => x.policy === data.best)[0];
  const ties = r.filter((x) => x.hit_rate === best.hit_rate).map((x) => x.policy);
  $("b-best").textContent = `Highest hit rate on this workload: ${ties.join(" = ")} (${best.hit_rate}%)`;
  barChart("c-hit", labels, r.map((x) => x.hit_rate));
  barChart("c-time", labels, r.map((x) => x.ns_per_request));
  barChart("c-evict", labels, r.map((x) => x.evictions));
  const head = ["Policy", "Hits", "Misses", "Hit rate", "Evictions", "C time (ms)", "ns/request", "Est. memory (KB)", "Adaptive eval (ms)", "Switches", "Final policy"];
  $("b-table").innerHTML = `<tr>${head.map((h) => `<th>${h}</th>`).join("")}</tr>` + r.map((x) =>
    `<tr class="${ties.includes(x.policy) ? "best" : ""}"><td>${x.policy}</td><td>${x.hits}</td><td>${x.misses}</td><td>${x.hit_rate}%</td>
     <td>${x.evictions}</td><td>${x.time_ms}</td><td>${x.ns_per_request}</td><td>${(x.memory_bytes_estimate / 1024).toFixed(1)}</td>
     <td>${x.policy === "Adaptive" ? x.eval_ms : "—"}</td><td>${x.policy === "Adaptive" ? x.switches : "—"}</td><td>${x.final_policy}</td></tr>`).join("");
  $("b-history").innerHTML = timeline(r[3].history) +
    `<p class="note">Adaptive evaluation overhead: ${r[3].eval_ms} ms of ${r[3].time_ms} ms total C time.</p>`;
}

$("b-csv").onclick = () => {
  const cols = ["policy", "requests", "hits", "misses", "hit_rate", "evictions", "time_ms", "ns_per_request", "memory_bytes_estimate", "eval_ms", "switches", "final_policy"];
  const rows = [["workload", ...cols].join(",")].concat(lastBench.results.map((x) => [lastBench.workload, ...cols.map((c) => x[c])].join(",")));
  const link = document.createElement("a");
  link.href = URL.createObjectURL(new Blob([rows.join("\n")], { type: "text/csv" }));
  link.download = `benchmark_${lastBench.workload}.csv`;
  link.click();
};

// ================= D. API DEMO =================
const apiLog = [];
let latencyChart = null;

$("a-apply").onclick = async () => {
  await post("/api/demo/config", { policy: $("a-policy").value, ttl: $("a-ttl").value });
  $("a-response").textContent = `Cache recreated: ${$("a-policy").value}, TTL ${$("a-ttl").value}s`;
};

async function apiFetch(key) {
  try {
    const data = await post("/api/demo/fetch", { key, mode: $("a-mode").value, delay_ms: $("a-delay").value });
    apiLog.push(data);
    $("a-response").textContent = JSON.stringify(data.response, null, 2);
    renderApi();
  } catch (err) { $("a-response").textContent = "Error: " + err.message; }
}

function avg(list) { return list.length ? list.reduce((a, b) => a + b, 0) / list.length : 0; }

function renderApi() {
  const by = (st) => apiLog.filter((x) => x.status === st).map((x) => x.latency_ms);
  const hit = avg(by("HIT")), slow = avg(by("MISS").concat(by("NO CACHE")));
  const last = apiLog[apiLog.length - 1];
  statTiles("a-summary", [["Requests", apiLog.length], ["Avg hit (ms)", hit.toFixed(3)],
    ["Avg miss/uncached (ms)", slow.toFixed(1)], ["Speed-up", hit && slow ? (slow / hit).toFixed(0) + "×" : "—"],
    ["Policy", last.policy], ["TTL", last.ttl ? last.ttl + " s" : "off"]]);
  $("a-log").innerHTML = "<tr><th>#</th><th>Key</th><th>Status</th><th>Latency (ms)</th><th>Hits / misses / expirations</th></tr>" +
    apiLog.slice().reverse().slice(0, 30).map((x, i) => `<tr><td>${apiLog.length - i}</td><td>${esc(x.key)}</td>
      <td><span class="pill ${x.status.split(" ")[0]}">${x.status}</span></td><td>${x.latency_ms}</td>
      <td>${x.stats.hits} / ${x.stats.misses} / ${x.stats.expirations}</td></tr>`).join("");
  if (!window.Chart) return;
  const colors = apiLog.map((x) => (x.status === "HIT" ? "#1f8a4c" : x.status === "MISS" ? "#c2412d" : "#8a93a3"));
  const data = { labels: apiLog.map((_, i) => i + 1), datasets: [{ data: apiLog.map((x) => x.latency_ms), backgroundColor: colors, borderRadius: 3 }] };
  if (latencyChart) { latencyChart.data = data; latencyChart.update(); return; }
  latencyChart = new Chart($("c-latency"), { type: "bar", data,
    options: { plugins: { legend: { display: false } }, scales: { y: { beginAtZero: true, title: { display: true, text: "ms" } } } } });
}

$("a-send").onclick = () => apiFetch($("a-key").value.trim());
$("a-batch").onclick = async () => {
  for (const key of $("a-batch-keys").value.split(/\s+/).filter(Boolean)) await apiFetch(key);
};

simReset();
