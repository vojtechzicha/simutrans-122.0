/* Simutrans save viewer: towns, regions and factories. */
"use strict";

function cityShare(c) {
  var lm = obj(c.last_month), g = num(lm.pax_generated);
  return g ? num(lm.pax_transported) / g : null;
}
SV.cityLink = function (c) { return '<a href="#city/' + c._i + '">' + esc(str(c.name, "Town")) + "</a>"; };
SV.regionText = function (id) {
  return SV.regionPath(id).map(function (r) { return '<a href="#region/' + r.id + '">' + esc(str(r.name)) + "</a>"; }).join(" › ");
};

SV.VIEWS.cities = function (host) {
  var f = SV.filters.cities || (SV.filters.cities = { q: "", region: "", state: { sort: "pop", dir: -1 } });
  html(host, "<h1>Towns</h1>");
  var all = arr(SV.D.cities);
  var rows = all.filter(function (c) {
    if (f.region && !SV.regionPath(c.region_id).some(function (r) { return String(r.id) === f.region; })) return false;
    return matches(str(c.name) + " " + arr(c.villages).map(function (v) { return str(v.name); }).join(" "), f.q);
  });
  var regs = arr(SV.D.regions).filter(function (r) { return num(r.depth) <= 2; }).sort(function (a, b) { return str(a.name).localeCompare(str(b.name)); });
  SV.toolbar(host, [
    SV.textFilter(f.q, "Filter by town or village", function (v) { f.q = v; SV.rerender(); }),
    regs.length ? SV.select(f.region, [{ value: "", label: "All regions" }].concat(regs.map(function (r) { return { value: String(r.id), label: str(r.name) }; })), function (v) { f.region = v; SV.rerender(); }) : null,
    SV.countLabel(rows.length, all.length, "towns")
  ]);
  SV.table(host, [
    { key: "name", label: "Name", value: function (c) { return str(c.name); }, html: SV.cityLink },
    { key: "reg", label: "Region", value: function (c) { var p = SV.regionPath(c.region_id); return p.length ? str(p[p.length - 1].name) : ""; },
      html: function (c) { var p = SV.regionPath(c.region_id); return p.length ? '<a href="#region/' + p[p.length - 1].id + '">' + esc(str(p[p.length - 1].name)) + "</a>" : '<span class="faint">-</span>'; } },
    { key: "pop", label: "Inhabitants", num: true, value: function (c) { return num(c.population); } , html: function (c) { return fmtInt(c.population); } },
    { key: "bld", label: "Buildings", num: true, value: function (c) { return num(c.buildings); } },
    { key: "vil", label: "Villages", num: true, value: function (c) { return arr(c.villages).length; } },
    { key: "gen", label: "Passengers", num: true, title: "Passengers the town generated last month", value: function (c) { return num(obj(c.last_month).pax_generated); }, html: function (c) { return fmtInt(obj(c.last_month).pax_generated); } },
    { key: "share", label: "Carried", num: true, title: "Share of last month's passengers that travelled", value: function (c) { var s = cityShare(c); return has(s) ? s : -1; },
      html: function (c) { var s = cityShare(c); return has(s) ? loadBar(s * 100) : '<span class="faint">-</span>'; } },
    { key: "growth", label: "Growth", num: true, value: function (c) { return num(c.growth); }, html: function (c) { return signed(c.growth); } },
    { key: "pos", label: "Position", value: function (c) { return posText(c.pos); }, html: function (c) { return fmtPos(c.pos); } }
  ], rows, { state: f.state, rerender: SV.rerender, href: function (c) { return "#city/" + c._i; }, emptyText: "No towns match this filter." });
};

SV.DETAILS.city = function (host, id) {
  var c = arr(SV.D.cities)[+id];
  if (!c) { html(host, '<div class="empty">No such town.</div>'); return; }
  html(host, '<div class="crumbs"><a href="#cities">Towns</a>' + (num(c.region_id) ? " / " + SV.regionText(c.region_id) : "") + "</div>");
  html(host, '<div class="detail-head"><h1>' + esc(str(c.name)) + "</h1></div>");
  var lm = obj(c.last_month);
  SV.statTiles(host, [
    { label: "Inhabitants", value: fmtInt(c.population), sub: fmtInt(c.buildings) + " buildings" },
    { label: "Passengers last month", value: fmtInt(lm.pax_generated), sub: fmtInt(lm.pax_transported) + " travelled, " + fmtInt(lm.pax_walked) + " walked" },
    { label: "Mail last month", value: fmtInt(lm.mail_generated), sub: fmtInt(lm.mail_transported) + " carried" },
    { label: "Villages", value: fmtInt(arr(c.villages).length) }
  ]);
  /* stops inside the town limits */
  var a = obj(c.limits_nw), b = obj(c.limits_se);
  var stops = typeof a.x === "number" ? arr(SV.D.stops).filter(function (s) { var p = obj(s.pos); return p.x >= a.x && p.x <= b.x && p.y >= a.y && p.y <= b.y; }) : [];
  html(host, '<div class="card" style="margin-top:12px">' + SV.kv([
    ["Town hall", fmtPos(c.pos) + ' <a href="#map/@' + num(obj(c.pos).x) + "," + num(obj(c.pos).y) + '">on the map</a>'],
    ["Limits", typeof a.x === "number" ? posText(a) + " – " + posText(b) : "-"],
    num(c.region_id) ? ["Region", SV.regionText(c.region_id) + (c.region_by_hand ? ' <span class="dim">(set by hand)</span>' : "")] : null,
    ["Growth", signed(c.growth)]
  ]) + "</div>");
  if (arr(c.villages).length) {
    heading(host, "Villages");
    SV.table(host, [
      { key: "n", label: "Name", value: function (v) { return str(v.name); } },
      { key: "b", label: "Buildings", num: true, value: function (v) { return num(v.buildings); } },
      { key: "h", label: "Hall", html: function (v) { return fmtPos(v.hall); } }
    ], arr(c.villages), { short: true });
  }
  heading(host, "Stops in the town", '<span class="sub">' + fmtInt(stops.length) + "</span>");
  SV.table(host, [
    { key: "n", label: "Stop", clip: true, value: function (s) { return str(s.name); }, html: function (s) { return SV.shortStopLink(s.id); } },
    { key: "l", label: "Lines", html: function (s) { return arr(SV.X.linesOfStop[s.id]).slice(0, 10).map(function (id) { return SV.lineChip(id); }).join(" "); } },
    { key: "w", label: "Waiting", num: true, value: function (s) { return num(obj(s.waiting_total).passengers); }, html: function (s) { return fmtInt(obj(s.waiting_total).passengers); } },
    { key: "d", label: "Left last month", num: true, value: function (s) { return num(arr(obj(s.stats).departed)[1]); }, html: function (s) { return fmtInt(arr(obj(s.stats).departed)[1]); } }
  ], stops, { short: true, href: function (s) { return "#stop/" + s.id; }, emptyText: "No stops inside the town limits." });
};

SV.VIEWS.regions = function (host) {
  html(host, "<h1>Regions</h1>");
  var regs = arr(SV.D.regions);
  if (!regs.length) { html(host, '<div class="empty">This export has no regions.</div>'); return; }
  var kids = {}, popOf = {}, townsOf = {};
  regs.forEach(function (r) { (kids[num(r.parent)] || (kids[num(r.parent)] = [])).push(r); });
  function sum(r) {
    var p = 0, t = 0;
    arr(SV.X.cityOfRegion[r.id]).forEach(function (c) { p += num(c.population); t++; });
    arr(kids[r.id]).forEach(function (k) { sum(k); p += popOf[k.id]; t += townsOf[k.id]; });
    popOf[r.id] = p; townsOf[r.id] = t;
  }
  arr(kids[0]).forEach(sum);
  var rows = [];
  (function walk(list, d) {
    list.sort(function (a, b) { return popOf[b.id] - popOf[a.id]; }).forEach(function (r) { rows.push({ r: r, d: d }); walk(arr(kids[r.id]), d + 1); });
  })(arr(kids[0]), 0);
  SV.table(host, [
    { key: "n", label: "Region", html: function (x) { return '<span style="padding-left:' + (x.d * 18) + 'px"></span><a href="#region/' + x.r.id + '">' + esc(str(x.r.name)) + "</a>" +
      (str(x.r.code) ? ' <span class="dim">' + esc(x.r.code) + "</span>" : ""); } },
    { key: "l", label: "Level", html: function (x) { return esc(str(x.r.level)); } },
    { key: "t", label: "Towns", num: true, html: function (x) { return fmtInt(townsOf[x.r.id]); } },
    { key: "p", label: "Inhabitants", num: true, html: function (x) { return fmtInt(popOf[x.r.id]); } }
  ], rows, { free: true, all: true, onSort: false });
};
SV.DETAILS.region = function (host, id) {
  var r = SV.X.region[id];
  if (!r) { html(host, '<div class="empty">No such region.</div>'); return; }
  html(host, '<div class="crumbs"><a href="#regions">Regions</a> / ' + SV.regionText(r.id) + "</div>");
  html(host, '<div class="detail-head"><h1>' + esc(str(r.name)) + '</h1><span class="badge state">' + esc(str(r.level)) + "</span></div>");
  var towns = arr(SV.D.cities).filter(function (c) { return SV.regionPath(c.region_id).some(function (x) { return x.id === r.id; }); });
  var subs = arr(SV.D.regions).filter(function (x) { return x.parent === r.id; });
  if (subs.length) html(host, '<div class="card">Contains ' + subs.map(function (x) { return '<a href="#region/' + x.id + '">' + esc(str(x.name)) + "</a>"; }).join(", ") + "</div>");
  heading(host, "Towns", '<span class="sub">' + fmtInt(towns.length) + ", " + fmtInt(towns.reduce(function (a, c) { return a + num(c.population); }, 0)) + " inhabitants</span>");
  SV.table(host, [
    { key: "n", label: "Town", value: function (c) { return str(c.name); }, html: SV.cityLink },
    { key: "p", label: "Inhabitants", num: true, value: function (c) { return num(c.population); }, html: function (c) { return fmtInt(c.population); } },
    { key: "s", label: "Carried", num: true, value: function (c) { var s = cityShare(c); return has(s) ? s : -1; }, html: function (c) { var s = cityShare(c); return has(s) ? loadBar(s * 100) : ""; } }
  ], towns, { state: { sort: "p", dir: -1 }, href: function (c) { return "#city/" + c._i; } });
};

SV.VIEWS.factories = function (host) {
  var f = SV.filters.factories || (SV.filters.factories = { q: "", state: { sort: null, dir: 1 } });
  html(host, "<h1>Factories</h1>");
  var all = arr(SV.D.factories);
  var rows = all.filter(function (x) { return matches(str(x.name), f.q); });
  SV.toolbar(host, [SV.textFilter(f.q, "Filter by name", function (v) { f.q = v; SV.rerender(); }), SV.countLabel(rows.length, all.length, "factories")]);
  SV.table(host, [
    { key: "name", label: "Name", value: function (x) { return str(x.name); } },
    { key: "owner", label: "Owner", value: function (x) { return has(x.owner_id) ? SV.playerName(x.owner_id) : ""; } },
    { key: "prod", label: "Production", num: true, value: function (x) { return num(x.production); } },
    { key: "base", label: "Base production", num: true, value: function (x) { return num(x.base_production); } },
    { key: "pos", label: "Position", value: function (x) { return posText(x.pos); }, html: function (x) { return fmtPos(x.pos); } }
  ], rows, { state: f.state, rerender: SV.rerender, emptyText: "No factories match this filter." });
};
