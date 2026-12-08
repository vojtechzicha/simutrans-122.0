/* Simutrans save viewer: small helpers shared by every view (formatting, badges, SVG charts).
   Plain scripts loaded in order by index.html; everything lives on the global SV object. */
"use strict";

var SV = window.SV = {
  D: null,        // the raw export
  X: null,        // indexes built from it (data.js)
  filters: {},    // per view filter state, kept while the file is open
  route: { view: "overview", id: null, sub: null }
};

SV.MONTHS = ["January", "February", "March", "April", "May", "June",
             "July", "August", "September", "October", "November", "December"];
SV.TYPES = ["road", "rail", "tram", "monorail", "maglev", "narrowgauge", "ship", "air", "truck", "bus", "other"];
SV.LINE_TYPES = ["road", "rail", "tram", "monorail", "maglev", "narrowgauge", "ship", "air", "other"];
/* categorical slots in fixed order (identity of lines, convoys holding track); text never wears them */
SV.PALETTE = ["#257de0", "#f47230", "#00b894", "#f2a600", "#ee7fac", "#008a17", "#6a4ce2", "#ec4647"];
SV.PALETTE_DARK = ["#338ced", "#e76624", "#00a888", "#d28e05", "#e24d8b", "#0aac23", "#9887ef", "#eb6263"];

function esc(s) {
  if (s === null || s === undefined) return "";
  return String(s).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;");
}
function num(v, d) { return (typeof v === "number" && isFinite(v)) ? v : (d === undefined ? 0 : d); }
function arr(v) { return Array.isArray(v) ? v : []; }
function obj(v) { return (v && typeof v === "object" && !Array.isArray(v)) ? v : {}; }
function str(v, d) { return (typeof v === "string" && v.length) ? v : (d === undefined ? "" : d); }
function has(v) { return v !== null && v !== undefined; }
function pad2(n) { return (n < 10 ? "0" : "") + n; }

function fmtInt(n) {
  n = num(n);
  var neg = n < 0, s = Math.abs(Math.round(n)).toString(), out = "";
  while (s.length > 3) { out = " " + s.slice(-3) + out; s = s.slice(0, -3); }
  return (neg ? "-" : "") + s + out;
}
function fmtMoney(n) {
  n = num(n);
  var neg = n < 0, a = Math.abs(n).toFixed(2).split("."), s = a[0], out = "";
  while (s.length > 3) { out = " " + s.slice(-3) + out; s = s.slice(0, -3); }
  return (neg ? "-" : "") + s + out + "." + a[1];
}
/* 1 284 / 12.9K / 4.2M for tiles and axes */
function fmtCompact(n) {
  n = num(n);
  var a = Math.abs(n);
  if (a >= 1e9) return (n / 1e9).toFixed(a >= 1e10 ? 0 : 1) + "G";
  if (a >= 1e6) return (n / 1e6).toFixed(a >= 1e7 ? 0 : 1) + "M";
  if (a >= 1e4) return (n / 1e3).toFixed(a >= 1e5 ? 0 : 1) + "K";
  return fmtInt(n);
}
function signed(n, money) {
  var t = money ? fmtMoney(n) : fmtInt(n);
  var c = num(n) > 0 ? "pos" : (num(n) < 0 ? "neg" : "dim");
  return '<span class="' + c + '">' + t + "</span>";
}
function fmtPos(p) {
  if (!p || typeof p.x !== "number") return '<span class="faint">-</span>';
  return '<a class="mono poslink" href="#map/@' + p.x + "," + p.y + '" title="Show on the map">(' + p.x + ", " + p.y +
    (typeof p.z === "number" ? ", " + p.z : "") + ")</a>";
}
function posText(p) {
  if (!p || typeof p.x !== "number") return "-";
  return "(" + p.x + ", " + p.y + (typeof p.z === "number" ? ", " + p.z : "") + ")";
}
function titleOf(s) { return str(s).replace(/_/g, " "); }
function plural(n, one, many) { return fmtInt(n) + " " + (n === 1 ? one : (many || one + "s")); }

/* calendar minutes (minute of day may pass 1440 for the next day) as 07:05, with +1 for following days */
function fmtClock(m, withDay) {
  m = Math.round(num(m));
  var day = Math.floor(m / 1440), r = m - day * 1440;
  var t = pad2(Math.floor(r / 60)) + ":" + pad2(r % 60);
  if (withDay !== false && day > 0) t += '<sup class="dayplus">+' + day + "</sup>";
  if (withDay !== false && day < 0) t += '<sup class="dayplus">' + day + "</sup>";
  return t;
}
function fmtDuration(min) {
  min = Math.round(num(min));
  if (min < 60) return min + " min";
  return Math.floor(min / 60) + " h " + pad2(min % 60) + " min";
}

function typeBadge(t) {
  t = str(t, "other");
  var k = SV.TYPES.indexOf(t) >= 0 ? t : "other";
  return '<span class="badge" style="color:var(--t-' + k + ');background:color-mix(in srgb, var(--t-' + k +
         ') calc(var(--badge-alpha) * 100%), transparent)">' + esc(titleOf(t)) + "</span>";
}
SV.BAD_STATES = { no_route: 1, waiting_for_clearance_two_months: 1, can_start_two_months: 1 };
SV.WARN_STATES = { loss: 1, no_convoys: 1, nothing_moved: 1, missing_scheduled_slots: 1, overcrowded: 1, obsolete: 1,
  self_destruct: 1, uncoupling: 1, waiting_for_clearance_one_month: 1, can_start_one_month: 1 };
/* the states as the convoy window words them; "one month": it was waiting when the month turned */
SV.STATE_TEXT = { waiting_for_clearance_one_month: "waiting since the month turned", can_start_one_month: "can start since the month turned",
  waiting_for_clearance_two_months: "waiting over a month", can_start_two_months: "can start, over a month",
  waiting_for_clearance: "waiting for clearance" };
function stateClass(s) {
  return s === "ok" || s === "driving" || s === "loading" || s === "coupled" ? "ok" : SV.BAD_STATES[s] ? "bad" : SV.WARN_STATES[s] ? "warn" : "";
}
function stateBadge(s) {
  s = str(s, "unknown");
  return '<span class="badge state ' + stateClass(s) + '" title="' + esc(s) + '">' + esc(SV.STATE_TEXT[s] || titleOf(s)) + "</span>";
}
/* status icon + word, never colour alone */
var SEV = { critical: "Critical", serious: "Serious", warning: "Warning", info: "Note" };
function sevBadge(sev) {
  return '<span class="sev sev-' + (SEV[sev] ? sev : "info") + '">' + (SEV[sev] || SEV.info) + "</span>";
}
function loadBar(pct) {
  pct = Math.max(0, Math.round(num(pct)));
  var w = Math.min(100, pct);
  return '<span class="bar' + (pct > 100 ? " over" : "") + '" title="' + pct + '%"><i style="width:' + w + '%"></i></span> ' +
         '<span class="' + (pct > 100 ? "warnc" : "dim") + '">' + pct + "%</span>";
}
SV.STOP_TYPES = [null, { l: "T", t: "Terminal: everything off, then load" }, { l: "A", t: "All off: everything off, no loading" },
  { l: "L", t: "Only load: no unloading" }, { l: "U", t: "Only unload: no loading" },
  { l: "H", t: "Hold: no loading or unloading, only to let trains pass" }];
function stopTypeBadge(t) {
  var s = SV.STOP_TYPES[num(t)];
  return s ? '<span class="badge stype" title="' + esc(s.t) + '">' + s.l + "</span> " : "";
}
function calendarText(d) {
  var c = obj(obj(d).calendar);
  if (!c.year) return "";
  return pad2(num(c.hour)) + ":" + pad2(num(c.minute)) + ", " + num(c.day) + " " +
         SV.MONTHS[Math.max(0, Math.min(11, num(c.month, 1) - 1))] + " " + c.year;
}
function monthLabel(i) {
  var d = obj(SV.D && SV.D.meta && SV.D.meta.date);
  var y = num(d.year, 0), m = num(d.month, 1) - 1 - i;
  while (m < 0) { m += 12; y -= 1; }
  if (!y) return i === 0 ? "This month" : i + " months back";
  return SV.MONTHS[((m % 12) + 12) % 12].slice(0, 3) + " " + y;
}

function isDark() { return window.matchMedia && window.matchMedia("(prefers-color-scheme: dark)").matches; }
function palette(i) { var p = isDark() ? SV.PALETTE_DARK : SV.PALETTE; return p[((i % p.length) + p.length) % p.length]; }
/* text inside a palette fill: white, near black on the yellow */
function chipInk(c) { return c === SV.PALETTE[3] || c === SV.PALETTE_DARK[3] ? "#0b0b0b" : "#fff"; }
function cssVar(name, d) {
  var v = getComputedStyle(document.documentElement).getPropertyValue(name);
  return (v || d || "#888").trim();
}
function hashStr(s) {
  var h = 2166136261;
  for (var i = 0; i < s.length; i++) { h ^= s.charCodeAt(i); h = Math.imul(h, 16777619); }
  return h >>> 0;
}

/* ------------------------------------------------------------ DOM helpers */

function el(tag, cls, htmlText) {
  var e = document.createElement(tag);
  if (cls) e.className = cls;
  if (htmlText !== undefined) e.innerHTML = htmlText;
  return e;
}
function html(host, markup) { var d = el("div", null, markup); host.appendChild(d); return d; }
function heading(host, text, extra) {
  var h = el("h2", null, esc(text) + (extra || ""));
  host.appendChild(h);
  return h;
}
function matches(hay, needle) {
  if (!needle) return true;
  hay = hay.toLowerCase();
  var parts = needle.toLowerCase().split(/\s+/);
  for (var i = 0; i < parts.length; i++) if (parts[i] && hay.indexOf(parts[i]) < 0) return false;
  return true;
}
/* folds Czech diacritics so "Plzen" finds "Plzeň" */
function fold(s) { return str(s).normalize("NFD").replace(/[̀-ͯ]/g, "").toLowerCase(); }

/* ------------------------------------------------------------- SVG charts */

/* sparkline of a series (index 0 = this month, drawn on the right) */
function sparkline(values, opt) {
  opt = opt || {};
  var v = arr(values).slice(0, opt.n || 12).reverse();
  if (v.length < 2) return "";
  var w = opt.w || 72, h = opt.h || 18;
  var lo = Math.min.apply(null, v), hi = Math.max.apply(null, v);
  if (opt.zero) { lo = Math.min(lo, 0); hi = Math.max(hi, 0); }
  var span = hi - lo || 1, pts = [];
  v.forEach(function (x, i) { pts.push((i * (w - 4) / (v.length - 1) + 2).toFixed(1) + "," + (h - 2 - (x - lo) * (h - 4) / span).toFixed(1)); });
  var zero = opt.zero && lo < 0 ? '<line x1="0" x2="' + w + '" y1="' + (h - 2 - (0 - lo) * (h - 4) / span).toFixed(1) +
    '" y2="' + (h - 2 - (0 - lo) * (h - 4) / span).toFixed(1) + '" class="spark-zero"/>' : "";
  var last = pts[pts.length - 1].split(",");
  return '<svg class="spark" width="' + w + '" height="' + h + '" viewBox="0 0 ' + w + " " + h + '">' + zero +
    '<polyline points="' + pts.join(" ") + '"/><circle cx="' + last[0] + '" cy="' + last[1] + '" r="2"/></svg>';
}

/* column chart of monthly values, oldest left; hover shows month and value */
function monthChart(host, title, values, opt) {
  opt = opt || {};
  var v = arr(values).slice(0, 12);
  if (!v.length) return;
  var data = v.map(function (x, i) { return { m: monthLabel(i), v: num(x) }; }).reverse();
  var card = el("div", "card chartcard");
  host.appendChild(card);
  var W = Math.max(260, Math.min(900, (card.clientWidth || 380) - 26)), H = 150, L = 46, B = 22, T = 10;
  var lo = Math.min(0, Math.min.apply(null, data.map(function (d) { return d.v; })));
  var hi = Math.max(0, Math.max.apply(null, data.map(function (d) { return d.v; })));
  if (hi === lo) hi = lo + 1;
  var ticks = niceTicks(lo, hi, 4);
  lo = Math.min(lo, ticks[0]); hi = Math.max(hi, ticks[ticks.length - 1]);
  var y = function (x) { return T + (hi - x) * (H - T - B) / (hi - lo); };
  var bw = Math.min(18, (W - L - 8) / data.length - 4);
  var s = '<svg class="chart" viewBox="0 0 ' + W + " " + H + '" width="' + W + '" height="' + H + '" role="img" aria-label="' + esc(title) + '">';
  ticks.forEach(function (t) {
    s += '<line class="grid" x1="' + L + '" x2="' + W + '" y1="' + y(t) + '" y2="' + y(t) + '"/>' +
      '<text class="tick" x="' + (L - 5) + '" y="' + (y(t) + 3.5) + '" text-anchor="end">' + fmtCompact(t) + "</text>";
  });
  s += '<line class="axis" x1="' + L + '" x2="' + W + '" y1="' + y(0) + '" y2="' + y(0) + '"/>';
  data.forEach(function (d, i) {
    var cx = L + 4 + (i + 0.5) * (W - L - 8) / data.length;
    var y0 = y(0), y1 = y(d.v), top = Math.min(y0, y1), hgt = Math.max(1, Math.abs(y1 - y0));
    var neg = d.v < 0;
    var r = Math.min(4, hgt);
    /* rounded data end, square at the baseline */
    var path = neg
      ? "M" + (cx - bw / 2) + "," + top + "h" + bw + "v" + (hgt - r) + "q0," + r + " -" + r + "," + r + "h-" + (bw - 2 * r) + "q-" + r + ",0 -" + r + ",-" + r + "z"
      : "M" + (cx - bw / 2) + "," + (top + hgt) + "v-" + (hgt - r) + "q0,-" + r + " " + r + ",-" + r + "h" + (bw - 2 * r) + "q" + r + ",0 " + r + "," + r + "v" + (hgt - r) + "z";
    s += '<g class="col' + (neg ? " neg" : "") + (i === data.length - 1 ? " cur" : "") + '"><rect class="hit" x="' + (cx - (W - L - 8) / data.length / 2) +
      '" y="' + T + '" width="' + ((W - L - 8) / data.length) + '" height="' + (H - T - B) + '"/><path d="' + path + '"/>' +
      "<title>" + esc(d.m + ": " + (opt.money ? fmtMoney(d.v) : fmtInt(d.v))) + "</title></g>";
    if (i % 2 === (data.length - 1) % 2) s += '<text class="tick" x="' + cx + '" y="' + (H - 6) + '" text-anchor="middle">' + esc(d.m.slice(0, 3)) + "</text>";
  });
  s += "</svg>";
  /* the month just begun says little: head the card with last month */
  var k = v.length > 1 ? 1 : 0;
  card.innerHTML = '<div class="charttitle">' + esc(title) + '<span class="chartnow">' +
    (opt.money ? fmtMoney(num(v[k])) : fmtInt(num(v[k]))) + ' <span class="faint">' + (k ? "last month" : "this month") + "</span></span></div>" + s;
  return card;
}
function niceTicks(lo, hi, n) {
  var span = hi - lo, step = Math.pow(10, Math.floor(Math.log10(span / n)));
  var err = span / n / step;
  if (err >= 7.5) step *= 10; else if (err >= 3.5) step *= 5; else if (err >= 1.5) step *= 2;
  var t = [], a = Math.floor(lo / step) * step;
  for (var x = a; x <= hi + step * 0.5; x += step) t.push(Math.round(x / step) * step);
  return t;
}
/* one stacked bar of parts [{ label, value, cls }] with a legend under it */
function stackBar(parts, total) {
  total = total || parts.reduce(function (a, p) { return a + p.value; }, 0) || 1;
  var bar = '<div class="stack">', leg = '<div class="stackleg">';
  parts.forEach(function (p) {
    if (!p.value) return;
    bar += '<i class="' + (p.cls || "") + '" style="flex:' + p.value + (p.color ? ";background:" + p.color : "") +
      '" title="' + esc(p.label + ": " + fmtInt(p.value)) + '"></i>';
    leg += '<span><i class="' + (p.cls || "") + '"' + (p.color ? ' style="background:' + p.color + '"' : "") + "></i>" +
      esc(p.label) + " <b>" + fmtInt(p.value) + "</b></span>";
  });
  return bar + "</div>" + leg + "</div>";
}
