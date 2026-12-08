/* Simutrans save viewer: tables, toolbars, tabs, the router, the search box and file loading. */
"use strict";

/* ------------------------------------------------------------- tables */

/* cols: [{ key, label, num, sortable, value(row), html(row), clip, wide, title }] */
SV.table = function (host, cols, rows, opt) {
  opt = opt || {};
  var state = opt.state || (opt.state = { sort: null, dir: 1 });
  var wrap = el("div", "twrap" + (opt.short ? " short" : "") + (opt.free ? " free" : ""));
  var table = el("table", "grid"), thead = el("thead"), tbody = el("tbody");
  table.appendChild(thead); table.appendChild(tbody); wrap.appendChild(table); host.appendChild(wrap);
  var sorted = rows.slice();
  if (state.sort) {
    var col = null;
    cols.forEach(function (c) { if (c.key === state.sort) col = c; });
    if (col && col.value) {
      var dir = state.dir;
      sorted.sort(function (a, b) {
        var va = col.value(a), vb = col.value(b);
        if (typeof va === "number" && typeof vb === "number") return (va - vb) * dir;
        return String(has(va) ? va : "").localeCompare(String(has(vb) ? vb : ""), undefined, { numeric: true, sensitivity: "base" }) * dir;
      });
    }
  }
  var hh = "<tr>";
  cols.forEach(function (c) {
    var sortable = c.sortable !== false && opt.onSort !== false && !!c.value;
    var a = state.sort === c.key ? '<span class="arrow">' + (state.dir > 0 ? "▲" : "▼") + "</span>" : "";
    hh += '<th class="' + (c.num ? "num " : "") + (sortable ? "" : "nosort") + '" data-key="' + esc(c.key) + '" title="' +
      esc(c.title || c.label) + '">' + esc(c.label) + a + "</th>";
  });
  thead.innerHTML = hh + "</tr>";
  thead.addEventListener("click", function (ev) {
    var th = ev.target.closest("th");
    if (!th || th.classList.contains("nosort")) return;
    var k = th.getAttribute("data-key");
    if (state.sort === k) state.dir = -state.dir; else { state.sort = k; state.dir = cols.filter(function (c) { return c.key === k; })[0].num ? -1 : 1; }
    if (opt.rerender) opt.rerender(); else { wrap.remove(); SV.table(host, cols, rows, opt); }
  });
  var pos = 0, CHUNK = 150;
  function more() {
    if (pos >= sorted.length) return;
    var end = Math.min(sorted.length, pos + CHUNK), h = "";
    for (var i = pos; i < end; i++) {
      var row = sorted[i], href = opt.href ? opt.href(row) : null, rc = opt.rowClass ? opt.rowClass(row) : "";
      h += "<tr" + (href || rc ? ' class="' + (href ? "clickable " : "") + rc + '"' : "") + (href ? ' data-href="' + esc(href) + '"' : "") + ">";
      for (var j = 0; j < cols.length; j++) {
        var c = cols[j], cls = c.num ? "num" : (c.wide ? "wide" : (c.clip ? "clip" : ""));
        var title = c.clip && c.value ? c.value(row) : "";
        h += "<td" + (cls ? ' class="' + cls + '"' : "") + (title ? ' title="' + esc(String(title)) + '"' : "") + ">" +
             (c.html ? c.html(row) : esc(c.value ? c.value(row) : "")) + "</td>";
      }
      h += "</tr>";
    }
    tbody.insertAdjacentHTML("beforeend", h);
    pos = end;
  }
  more();
  if (opt.all) while (pos < sorted.length) more();
  wrap.addEventListener("scroll", function () { if (wrap.scrollTop + wrap.clientHeight > wrap.scrollHeight - 300) more(); });
  if (opt.href) tbody.addEventListener("click", function (ev) {
    if (ev.target.closest("a")) return;
    var tr = ev.target.closest("tr");
    if (tr && tr.getAttribute("data-href")) location.hash = tr.getAttribute("data-href");
  });
  if (!sorted.length) {
    wrap.hidden = true;
    host.appendChild(el("div", "empty", esc(opt.emptyText || "Nothing to show.")));
  }
  return wrap;
};
SV.monthTable = function (host, stats, cols) {
  var len = 0;
  cols.forEach(function (c) { len = Math.max(len, arr(stats[c.key]).length); });
  if (!len) { host.appendChild(el("div", "empty", "No monthly statistics in this export.")); return; }
  var rows = [];
  for (var i = 0; i < len; i++) rows.push(i);
  var tcols = [{ key: "month", label: "Month", html: function (i) { return esc(monthLabel(i)); } }];
  cols.forEach(function (c) {
    tcols.push({ key: c.key, label: c.label, num: true, html: function (i) {
      var v = arr(stats[c.key])[i];
      if (!has(v)) return '<span class="faint">-</span>';
      return c.money ? (c.signed ? signed(v, true) : fmtMoney(v)) : (c.signed ? signed(v) : fmtInt(v));
    } });
  });
  SV.table(host, tcols, rows, { short: true, onSort: false });
};

/* ----------------------------------------------------------- toolbars */

SV.toolbar = function (host, parts) {
  var bar = el("div", "toolbar");
  parts.forEach(function (p) { if (p) bar.appendChild(p); });
  host.appendChild(bar);
  return bar;
};
SV.pendingFocus = null;
SV.textFilter = function (value, placeholder, onChange, key) {
  var i = el("input");
  i.type = "search"; i.placeholder = placeholder || "Filter"; i.value = value || "";
  i.setAttribute("data-focus-key", key || "filter");
  var t = null;
  i.addEventListener("input", function () {
    clearTimeout(t);
    t = setTimeout(function () { SV.pendingFocus = { key: i.getAttribute("data-focus-key"), pos: i.selectionStart }; onChange(i.value); }, 140);
  });
  return i;
};
SV.restoreFocus = function () {
  if (!SV.pendingFocus) return;
  var e = document.querySelector('[data-focus-key="' + SV.pendingFocus.key + '"]');
  if (e) { e.focus(); try { e.setSelectionRange(SV.pendingFocus.pos, SV.pendingFocus.pos); } catch (x) {} }
  SV.pendingFocus = null;
};
SV.select = function (value, options, onChange, title) {
  var s = el("select");
  if (title) s.title = title;
  options.forEach(function (o) {
    var op = el("option"); op.value = o.value; op.textContent = o.label;
    if (String(o.value) === String(value)) op.selected = true;
    s.appendChild(op);
  });
  s.addEventListener("change", function () { onChange(s.value); });
  return s;
};
SV.checkbox = function (label, checked, onChange) {
  var l = el("label", "chk");
  var c = el("input"); c.type = "checkbox"; c.checked = !!checked;
  c.addEventListener("change", function () { onChange(c.checked); });
  l.appendChild(c); l.appendChild(document.createTextNode(" " + label));
  return l;
};
SV.countLabel = function (shown, total, noun) {
  return el("span", "count", shown === total ? fmtInt(total) + " " + noun : fmtInt(shown) + " of " + fmtInt(total) + " " + noun);
};
SV.ownerOptions = function () {
  var o = [{ value: "", label: "All owners" }];
  arr(SV.D.players).forEach(function (p) { o.push({ value: String(p.id), label: str(p.name, "Player " + p.id) }); });
  return o;
};
SV.button = function (label, onClick, cls) {
  var b = el("button", "btn" + (cls ? " " + cls : ""), esc(label));
  b.addEventListener("click", onClick);
  return b;
};

/* tabs of a detail page, as #kind/id/tab links */
SV.tabs = function (host, base, tabs, current) {
  var bar = el("div", "tabs");
  tabs.forEach(function (t) {
    if (t.hidden) return;
    var a = el("a", "tab" + (t.id === current ? " active" : ""), esc(t.label) + (has(t.count) ? ' <span class="count">' + fmtInt(t.count) + "</span>" : ""));
    a.href = "#" + base + (t.id ? "/" + t.id : "");
    bar.appendChild(a);
  });
  host.appendChild(bar);
  return bar;
};
SV.kv = function (rows) {
  var h = '<dl class="kv">';
  rows.forEach(function (r) { if (r) h += "<dt>" + r[0] + "</dt><dd>" + r[1] + "</dd>"; });
  return h + "</dl>";
};
SV.statTiles = function (host, tiles) {
  var h = '<div class="tiles">';
  tiles.forEach(function (t) {
    if (!t) return;
    var inner = '<div class="l">' + esc(t.label) + '</div><div class="n">' + t.value + "</div>" + (t.sub ? '<div class="s">' + t.sub + "</div>" : "");
    h += t.href ? '<a class="tile" href="' + t.href + '">' + inner + "</a>" : '<div class="tile">' + inner + "</div>";
  });
  return html(host, h + "</div>");
};

/* ------------------------------------------------------------- router */

SV.VIEWS = {};      // list views: id -> fn(host)
SV.DETAILS = {};    // detail views: kind -> fn(host, id, sub)
SV.NAV_OF = { line: "lines", bline: "lines", stop: "stops", convoy: "convoys", city: "cities", region: "regions" };
SV.cleanup = [];    // called when a view is left (maps stop listening to the window)

SV.parseHash = function () {
  var h = decodeURIComponent(location.hash.replace(/^#/, ""));
  if (!h) return { view: "overview", id: null, sub: null };
  var p = h.split("/");
  if (SV.DETAILS[p[0]] && p.length > 1) return { view: p[0], id: p[1], sub: p.slice(2).join("/") || null };
  if (SV.VIEWS[p[0]]) return { view: p[0], id: null, sub: p.slice(1).join("/") || null };
  return { view: "overview", id: null, sub: null };
};
SV.render = function () {
  SV.cleanup.forEach(function (f) { try { f(); } catch (e) {} });
  SV.cleanup = [];
  SV.liveHooks = [];
  var main = document.getElementById("main");
  main.className = "main";
  main.innerHTML = "";
  var r = SV.route;
  SV.markNav(SV.DETAILS[r.view] && r.id !== null ? SV.NAV_OF[r.view] : r.view);
  try {
    if (SV.DETAILS[r.view] && r.id !== null) SV.DETAILS[r.view](main, r.id, r.sub);
    else (SV.VIEWS[r.view] || SV.VIEWS.overview)(main, r.sub);
  } catch (e) {
    console.error(e);
    main.appendChild(el("div", "empty bad", "This view failed: " + esc(e.message)));
  }
  SV.restoreFocus();
};
SV.rerender = function () { var m = document.getElementById("main"), y = m.scrollTop; SV.render(); m.scrollTop = y; };
SV.onHash = function () {
  if (!SV.D || SV.kioskRoute()) return;
  var prev = SV.route;
  SV.route = SV.parseHash();
  if (!SV.DETAILS[SV.route.view]) { try { localStorage.setItem("simutrans-saveviewer-tab", SV.route.view); } catch (e) {} }
  SV.render();
  if (prev.view !== SV.route.view || prev.id !== SV.route.id) document.getElementById("main").scrollTop = 0;
};
window.addEventListener("hashchange", SV.onHash);

SV.NAV = [
  { group: "Save" },
  { id: "overview", label: "Overview" },
  { id: "diagnostics", label: "Diagnostics", count: function () { var c = SV.diagnostics().counts; return c.critical + c.serious; }, cls: "diag" },
  { group: "Network" },
  { id: "map", label: "Map" },
  { id: "lines", label: "Lines", count: function () { return SV.X.blines.filter(function (g) { return g.dirs.length; }).length; } },
  { id: "stops", label: "Stops", count: function () { return arr(SV.D.stops).length; } },
  { id: "convoys", label: "Convoys", count: function () { return arr(SV.D.convoys).length; } },
  { group: "Places" },
  { id: "cities", label: "Cities", count: function () { return arr(SV.D.cities).length; } },
  { id: "regions", label: "Regions", count: function () { return arr(SV.D.regions).length || null; } },
  { id: "factories", label: "Factories", count: function () { return arr(SV.D.factories).length; } },
  { group: "Data" },
  { id: "goods", label: "Goods", count: function () { return arr(SV.D.goods).length; } },
  { id: "settings", label: "Settings", count: function () { return Object.keys(obj(SV.D.settings)).length; } }
];
SV.renderSidebar = function () {
  var h = "";
  SV.NAV.forEach(function (n) {
    if (n.group) { h += '<div class="group">' + n.group + "</div>"; return; }
    var c = n.count ? n.count() : null;
    if (n.id === "regions" && !c) return;
    h += '<a class="nav ' + (n.cls || "") + '" data-view="' + n.id + '" href="#' + n.id + '"><span>' + n.label + "</span>" +
      (has(c) ? '<span class="count">' + fmtInt(c) + "</span>" : "") + "</a>";
  });
  document.getElementById("sidebar").innerHTML = h;
};
SV.markNav = function (view) {
  var links = document.querySelectorAll("#sidebar a.nav");
  for (var i = 0; i < links.length; i++) links[i].classList.toggle("active", links[i].getAttribute("data-view") === view);
};
SV.renderTop = function () {
  var m = obj(SV.D.meta), d = obj(m.date), mp = obj(m.map), bits = [];
  bits.push("<b>" + esc(str(m.save_file, "unnamed save")) + "</b>");
  if (SV.LIVE) bits.push('<span id="livebar" class="livebar"></span>');
  else if (calendarText(d)) bits.push('<span class="clock" title="Calendar time of the save (game year ' + esc(String(num(d.year))) + ')">' + esc(calendarText(d)) + "</span>");
  else if (d.year) bits.push(SV.MONTHS[Math.max(0, Math.min(11, num(d.month, 1) - 1))] + " " + d.year);
  if (str(m.pakset)) bits.push(esc(m.pakset));
  if (mp.width) bits.push(mp.width + " × " + mp.height);
  document.getElementById("topmeta").innerHTML = bits.join('<span class="sep">·</span>');
  if (SV.LIVE) SV.liveTop();
};

/* --------------------------------------------------------- search box */

/* ranks lines, stops, convoys, cities and regions by name; Enter opens the first, arrows move */
SV.searchIndex = null;
SV.buildSearch = function () {
  var items = [];
  SV.X.blines.forEach(function (g) {
    if (!g.dirs.length) return;
    var t = (g.number ? g.number + ": " : "") + g.dirs.map(function (d) { return d.to; }).join(" / ");
    items.push({ k: "bline", id: encodeURIComponent(g.key), t: t, f: fold(t + " " + titleOf(g.type)), chip: g.number, g: g });
  });
  arr(SV.D.lines).forEach(function (l) { items.push({ k: "line", id: l.id, t: str(l.name), f: fold(str(l.name)), chip: SV.X.chip[l.id], game: true }); });
  arr(SV.D.stops).forEach(function (s) { items.push({ k: "stop", id: s.id, t: str(s.name), f: fold(str(s.name)) }); });
  arr(SV.D.convoys).forEach(function (c) { items.push({ k: "convoy", id: c.id, t: str(c.name), f: fold(str(c.name)) }); });
  arr(SV.D.cities).forEach(function (c) { items.push({ k: "city", id: c._i, t: str(c.name), f: fold(str(c.name)) }); });
  arr(SV.D.regions).forEach(function (r) { items.push({ k: "region", id: r.id, t: str(r.name), f: fold(str(r.name) + " " + str(r.code)) }); });
  SV.searchIndex = items;
};
SV.KIND_ORDER = { bline: 0, stop: 1, city: 2, line: 3, region: 3, convoy: 4 };
SV.search = function (q, limit) {
  q = fold(q).trim();
  if (!q) return [];
  var parts = q.split(/\s+/), out = [];
  for (var i = 0; i < SV.searchIndex.length; i++) {
    var it = SV.searchIndex[i], ok = true, score = 0;
    for (var j = 0; j < parts.length; j++) {
      var p = it.f.indexOf(parts[j]);
      if (p < 0) { ok = false; break; }
      score += p === 0 ? 0 : (it.f.charAt(p - 1) === " " ? 1 : 3);
    }
    if (!ok) continue;
    if (it.chip && fold(it.chip) === q) score -= it.game ? 5 : 10;
    score += it.f.length / 200 + SV.KIND_ORDER[it.k] * 0.5;
    out.push({ it: it, s: score });
  }
  out.sort(function (a, b) { return a.s - b.s; });
  return out.slice(0, limit || 30).map(function (x) { return x.it; });
};
SV.searchHref = function (it) { return "#" + it.k + "/" + it.id; };
SV.initSearch = function () {
  var box = document.getElementById("search"), list = document.getElementById("searchlist"), sel = 0, res = [];
  function show() {
    res = SV.search(box.value, 40);
    sel = 0;
    if (!res.length) { list.hidden = !box.value; list.innerHTML = box.value ? '<div class="empty">Nothing found.</div>' : ""; return; }
    var kinds = { bline: "Line", line: "Game line", stop: "Stop", convoy: "Train", city: "Town", region: "Region" };
    list.innerHTML = res.map(function (it, i) {
      return '<a class="sres' + (i === sel ? " sel" : "") + '" href="' + SV.searchHref(it) + '"><span class="kind">' + kinds[it.k] + "</span>" +
        (it.k === "bline" ? SV.blineChip(it.g, { nolink: true }) + " " : "") + esc(it.t) + "</a>";
    }).join("");
    list.hidden = false;
  }
  function mark() {
    var a = list.querySelectorAll(".sres");
    for (var i = 0; i < a.length; i++) a[i].classList.toggle("sel", i === sel);
    if (a[sel]) a[sel].scrollIntoView({ block: "nearest" });
  }
  var t = null;
  box.addEventListener("input", function () { clearTimeout(t); t = setTimeout(show, 90); });
  box.addEventListener("focus", function () { if (box.value) show(); });
  box.addEventListener("keydown", function (ev) {
    if (ev.key === "ArrowDown") { sel = Math.min(res.length - 1, sel + 1); mark(); ev.preventDefault(); }
    else if (ev.key === "ArrowUp") { sel = Math.max(0, sel - 1); mark(); ev.preventDefault(); }
    else if (ev.key === "Enter" && res[sel]) { location.hash = SV.searchHref(res[sel]); list.hidden = true; box.blur(); }
    else if (ev.key === "Escape") { list.hidden = true; box.blur(); }
  });
  list.addEventListener("click", function () { list.hidden = true; });
  document.addEventListener("mousedown", function (ev) { if (!ev.target.closest(".searchwrap")) list.hidden = true; });
  document.addEventListener("keydown", function (ev) {
    var tag = (document.activeElement && document.activeElement.tagName) || "";
    if ((ev.key === "/" || (ev.key === "k" && (ev.metaKey || ev.ctrlKey))) && tag !== "INPUT" && tag !== "SELECT" && tag !== "TEXTAREA") {
      ev.preventDefault(); box.focus(); box.select();
    }
  });
};

/* -------------------------------------------------------------- loading */

SV.loadJSON = function (text, sourceName) {
  var data;
  SV.setProgress("Reading " + fmtCompact(text.length) + " characters …");
  try { data = JSON.parse(text); } catch (e) { throw new Error("Could not parse this file as JSON."); }
  if (!data || typeof data !== "object" || Array.isArray(data)) throw new Error("This file does not contain a Simutrans export object.");
  if (!data.meta && !data.lines && !data.stops && !data.convoys) throw new Error("This JSON has none of the expected sections (meta, lines, stops, convoys).");
  SV.D = data;
  if (!data.meta) data.meta = {};
  if (sourceName && !str(data.meta.save_file)) data.meta.save_file = sourceName;
  SV.filters = {}; SV.tripsCache = {}; SV.diagCache = null;
  SV.buildIndex();
  SV.buildSearch();
  document.getElementById("loader").hidden = true;
  SV.renderTop();
  SV.renderSidebar();
  if (SV.kioskRoute()) { SV.kiosk(); return; }   // the board page stays; the viewer is there when it is left
  document.getElementById("app").hidden = false;
  if (!location.hash) {
    var last = "overview";
    try { last = localStorage.getItem("simutrans-saveviewer-tab") || "overview"; } catch (e) {}
    location.hash = "#" + last;
  }
  SV.onHash();
};
SV.setProgress = function (t) { var p = document.getElementById("loadprog"); if (p) p.textContent = t || ""; };
SV.showLoadError = function (msg) {
  document.getElementById("loader").hidden = false;
  document.getElementById("app").hidden = true;
  document.getElementById("loaderr").textContent = msg;
  SV.setProgress("");
};
SV.handleFile = function (file) {
  SV.setProgress("Loading " + file.name + " (" + fmtCompact(file.size) + "B) …");
  var r = new FileReader();
  r.onload = function () {
    setTimeout(function () { try { SV.loadJSON(String(r.result), file.name); } catch (e) { console.error(e); SV.showLoadError(e.message); } }, 20);
  };
  r.onerror = function () { SV.showLoadError("Could not read the file."); };
  r.readAsText(file);
};
SV.initLoading = function () {
  var input = document.getElementById("fileinput");
  document.getElementById("btn-pick").addEventListener("click", function () { input.click(); });
  document.getElementById("btn-open").addEventListener("click", function () { input.click(); });
  input.addEventListener("change", function () { if (input.files && input.files[0]) SV.handleFile(input.files[0]); input.value = ""; });
  var mask = null;
  window.addEventListener("dragover", function (ev) {
    ev.preventDefault();
    if (!mask) { mask = el("div", "dropmask", "Drop the export JSON to load it"); document.body.appendChild(mask); }
  });
  window.addEventListener("dragleave", function (ev) { if (ev.clientX === 0 && ev.clientY === 0 && mask) { mask.remove(); mask = null; } });
  window.addEventListener("drop", function (ev) {
    ev.preventDefault();
    if (mask) { mask.remove(); mask = null; }
    var dt = ev.dataTransfer;
    if (dt && dt.files && dt.files[0]) SV.handleFile(dt.files[0]);
  });
  /* ?file=name.json when the folder is served over http */
  var m = /[?&]file=([^&]+)/.exec(location.search);
  if (!m) SV.liveInit();   // served by the running game?
  else if (SV.kioskRoute()) document.getElementById("loader").hidden = false;
  if (m) {
    var name = decodeURIComponent(m[1]);
    SV.setProgress("Fetching " + name + " …");
    fetch(name).then(function (r) { if (!r.ok) throw new Error("http " + r.status); return r.text(); })
      .then(function (t) { setTimeout(function () { try { SV.loadJSON(t, name); } catch (e) { console.error(e); SV.showLoadError(e.message); } }, 20); })
      .catch(function () { SV.setProgress(""); });
  }
  SV.initSearch();
};
