/* Simutrans save viewer: overview dashboard, settings and goods. */
"use strict";

SV.VIEWS.overview = function (host) {
  var D = SV.D, X = SV.X, m = obj(D.meta), d = obj(m.date), mp = obj(m.map);
  html(host, '<div class="detail-head"><h1>' + esc(str(m.save_file, "Save")) + "</h1>" +
    (str(m.pakset) ? '<span class="badge state">' + esc(m.pakset) + "</span>" : "") +
    (str(m.game_version) ? '<span class="badge state">version ' + esc(m.game_version) + "</span>" : "") + "</div>");
  html(host, '<div class="lead">' + (calendarText(d) ? esc(calendarText(d)) + " · " : "") +
    (d.year ? "game year " + esc(String(d.year)) + " · " : "") + (mp.width ? mp.width + " × " + mp.height + " tiles · " : "") +
    "exported " + esc(str(m.exported_at, "?")) + "</div>");

  var lines = arr(D.lines), convoys = arr(D.convoys), stops = arr(D.stops);
  var tr = 0, rev = 0, prof = 0, profLast = 0;
  lines.forEach(function (l) { tr += SV.statAt(l, "transported", 1); rev += SV.statAt(l, "revenue", 1); prof += SV.statAt(l, "profit", 1); profLast += SV.statAt(l, "profit", 2); });
  var waiting = 0;
  stops.forEach(function (s) { waiting += num(obj(s.waiting_total).passengers); });
  var pop = 0;
  arr(D.cities).forEach(function (c) { pop += num(c.population); });
  var dg = SV.diagnostics();
  SV.statTiles(host, [
    { label: "Lines", value: fmtInt(SV.X.blines.filter(function (g) { return g.dirs.length; }).length), href: "#lines", sub: fmtInt(lines.length) + " game lines, " + fmtInt(lines.filter(SV.hasTimetable).length) + " timetabled" },
    { label: "Stops", value: fmtInt(stops.length), href: "#stops", sub: fmtCompact(waiting) + " passengers waiting" },
    { label: "Convoys", value: fmtInt(convoys.length), href: "#convoys", sub: fmtInt(convoys.filter(function (c) { return c.coupling === "primary"; }).length) + " coupled pairs" },
    { label: "Carried last month", value: fmtCompact(tr), sub: "all lines" },
    { label: "Profit last month", value: signed(prof, false).replace(/>([^<]*)</, function (a, b) { return ">" + fmtCompact(prof) + "<"; }),
      sub: (profLast ? (prof >= profLast ? "up " : "down ") + fmtCompact(Math.abs(prof - profLast)) + " on the month before" : "") },
    { label: "Towns", value: fmtInt(arr(D.cities).length), href: "#cities", sub: fmtCompact(pop) + " inhabitants" },
    { label: "Issues", value: fmtInt(dg.counts.total), href: "#diagnostics",
      sub: fmtInt(dg.counts.critical) + " critical, " + fmtInt(dg.counts.serious) + " serious" }
  ]);

  var cols = el("div", "cols");
  host.appendChild(cols);
  var left = el("div"), right = el("div");
  cols.appendChild(left); cols.appendChild(right);

  /* convoys by what they are doing */
  heading(left, "Convoys now");
  var cs = { ok: 0, wait: 0, stuck: 0, idle: 0, depot: 0 };
  convoys.forEach(function (c) {
    var s = str(c.state);
    if (SV.convoyStuck(c)) cs.stuck++;
    else if (c.waiting_for || s.indexOf("waiting") === 0 || s.indexOf("can_start") === 0) cs.wait++;
    else if (s === "driving" || s === "loading" || s === "coupled" || s === "routing" || s === "leaving_depot") cs.ok++;
    else if (s === "in_depot" || s === "initial" || s === "entering_depot") cs.depot++;
    else cs.idle++;
  });
  html(left, '<div class="card">' + stackBar([
    { label: "Running or loading", value: cs.ok, cls: "c-ok" },
    { label: "Waiting (signal, slot, coupling)", value: cs.wait, cls: "c-warn" },
    { label: "Stuck a month or more", value: cs.stuck, cls: "c-bad" },
    { label: "In depot", value: cs.depot, cls: "c-idle" },
    { label: "Other", value: cs.idle, cls: "c-acc" }]) + "</div>");

  heading(left, "Lines by type");
  var per = {};
  lines.forEach(function (l) {
    var t = str(l.type, "other");
    var p = per[t] || (per[t] = { n: 0, c: 0, tr: 0, prof: 0 });
    p.n++; p.c += arr(l.convoy_ids).length; p.tr += SV.statAt(l, "transported", 1); p.prof += SV.statAt(l, "profit", 1);
  });
  SV.table(left, [
    { key: "t", label: "Type", value: function (r) { return r.t; }, html: function (r) { return typeBadge(r.t); } },
    { key: "n", label: "Lines", num: true, value: function (r) { return r.n; }, html: function (r) { return '<a href="#lines/type=' + r.t + '">' + fmtInt(r.n) + "</a>"; } },
    { key: "c", label: "Convoys", num: true, value: function (r) { return r.c; }, html: function (r) { return fmtInt(r.c); } },
    { key: "tr", label: "Carried last month", num: true, value: function (r) { return r.tr; }, html: function (r) { return fmtInt(r.tr); } },
    { key: "p", label: "Profit last month", num: true, value: function (r) { return r.prof; }, html: function (r) { return signed(r.prof, true); } }
  ], Object.keys(per).map(function (t) { var p = per[t]; p.t = t; return p; }).sort(function (a, b) { return b.n - a.n; }), { short: true, onSort: false });

  heading(left, "Players");
  SV.table(left, [
    { key: "name", label: "Name", html: function (p) { return esc(str(p.name, "Player " + p.id)); } },
    { key: "cash", label: "Cash", num: true, html: function (p) { return signed(p.cash, true); } },
    { key: "wealth", label: "Net wealth", num: true, html: function (p) { return signed(p.net_wealth, true); } },
    { key: "prof", label: "Profit this month", num: true, html: function (p) { return signed(obj(p.finance).profit_this_month, true); } },
    { key: "profy", label: "Profit last year", num: true, html: function (p) { return signed(obj(p.finance).profit_last_year, true); } },
    { key: "n", label: "Lines / stops / convoys", num: true, html: function (p) { return fmtInt(p.line_count) + " / " + fmtInt(p.halt_count) + " / " + fmtInt(p.convoy_count); } }
  ], arr(D.players), { short: true, onSort: false, emptyText: "No players in this export." });

  /* best and worst lines, busiest stops */
  heading(right, "Most profitable lines", '<span class="sub">last month</span>');
  var byProf = SV.X.blines.filter(function (g) { return g.dirs.length; }).sort(function (a, b) { return SV.blineStat(b, "profit", 1) - SV.blineStat(a, "profit", 1); });
  lineMini(right, byProf.slice(0, 8));
  heading(right, "Biggest losses", '<span class="sub">last month</span>');
  lineMini(right, byProf.slice(-8).reverse().filter(function (g) { return SV.blineStat(g, "profit", 1) < 0; }));
  heading(right, "Most passengers waiting");
  var busy = stops.slice().sort(function (a, b) { return num(obj(b.waiting_total).passengers) - num(obj(a.waiting_total).passengers); }).slice(0, 8);
  SV.table(right, [
    { key: "n", label: "Stop", clip: true, html: function (s) { return SV.shortStopLink(s.id); }, value: function (s) { return str(s.name); } },
    { key: "w", label: "Waiting", num: true, html: function (s) { return fmtInt(obj(s.waiting_total).passengers); } },
    { key: "c", label: "Capacity", num: true, html: function (s) { return fmtInt(obj(s.capacity).passengers); } },
    { key: "f", label: "Full", num: true, html: function (s) { return loadBar(100 * num(obj(s.waiting_total).passengers) / Math.max(1, num(obj(s.capacity).passengers))); } }
  ], busy, { short: true, onSort: false, href: function (s) { return "#stop/" + s.id; } });
};
function lineMini(host, list) {
  SV.table(host, [
    { key: "c", label: "", html: function (g) { return SV.blineChip(g); } },
    { key: "n", label: "Line", clip: true, value: function (g) { return g.dirs.map(function (d) { return d.to; }).join(" ↔ "); },
      html: function (g) { return esc(g.dirs.map(function (d) { return d.to; }).join(" ↔ ")); } },
    { key: "p", label: "Profit", num: true, html: function (g) { return signed(SV.blineStat(g, "profit", 1), true); } },
    { key: "s", label: "12 months", html: function (g) {
      var sum = [];
      g.lines.forEach(function (l) { arr(obj(l.stats).profit).forEach(function (v, i) { sum[i] = num(sum[i]) + num(v); }); });
      return sparkline(sum, { zero: true });
    } }
  ], list, { short: true, onSort: false, href: function (g) { return "#bline/" + encodeURIComponent(g.key); }, emptyText: "None." });
}

SV.VIEWS.settings = function (host) {
  var f = SV.filters.settings || (SV.filters.settings = { q: "", state: { sort: null, dir: 1 } });
  html(host, "<h1>Settings</h1>");
  var s = obj(SV.D.settings);
  var all = Object.keys(s).sort().map(function (k) { return { k: k, v: s[k] }; });
  var rows = all.filter(function (r) { return matches(r.k + " " + JSON.stringify(r.v), f.q); });
  SV.toolbar(host, [SV.textFilter(f.q, "Filter settings", function (v) { f.q = v; SV.rerender(); }), SV.countLabel(rows.length, all.length, "settings")]);
  SV.table(host, [
    { key: "k", label: "Setting", value: function (r) { return r.k; }, html: function (r) { return '<span class="mono">' + esc(r.k) + "</span>"; } },
    { key: "v", label: "Value", wide: true, value: function (r) { return typeof r.v === "number" ? r.v : JSON.stringify(r.v); },
      html: function (r) {
        if (typeof r.v === "boolean") return r.v ? "true" : '<span class="faint">false</span>';
        if (!has(r.v)) return '<span class="faint">null</span>';
        if (typeof r.v === "object") return '<span class="mono">' + esc(JSON.stringify(r.v)) + "</span>";
        return '<span class="mono">' + esc(String(r.v)) + "</span>";
      } }
  ], rows, { state: f.state, rerender: SV.rerender, emptyText: "No settings match this filter." });
};

SV.VIEWS.goods = function (host) {
  var f = SV.filters.goods || (SV.filters.goods = { q: "", state: { sort: null, dir: 1 } });
  html(host, "<h1>Goods</h1>");
  var all = arr(SV.D.goods);
  var rows = all.filter(function (g) { return matches(str(g.name) + " " + str(g.label) + " " + str(g.catg_name), f.q); });
  SV.toolbar(host, [SV.textFilter(f.q, "Filter by name", function (v) { f.q = v; SV.rerender(); }), SV.countLabel(rows.length, all.length, "goods")]);
  SV.table(host, [
    { key: "index", label: "Index", num: true, value: function (g) { return num(g.index); } },
    { key: "name", label: "Name", value: function (g) { return str(g.label, str(g.name)); } },
    { key: "key", label: "Pak name", value: function (g) { return str(g.name); }, html: function (g) { return '<span class="dim">' + esc(str(g.name)) + "</span>"; } },
    { key: "catg", label: "Category", value: function (g) { return str(g.catg_label, str(g.catg_name)); } },
    { key: "value", label: "Value", num: true, value: function (g) { return num(g.value); } },
    { key: "bonus", label: "Speed bonus", num: true, value: function (g) { return num(g.speed_bonus); } },
    { key: "weight", label: "Weight per unit", num: true, value: function (g) { return num(g.weight_per_unit); } }
  ], rows, { state: f.state, rerender: SV.rerender, emptyText: "No goods match this filter." });
};
