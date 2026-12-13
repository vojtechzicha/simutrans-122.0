/* Simutrans save viewer: the stops list and a stop's pages (overview, departures, track layout, spider map,
   platforms, statistics). */
"use strict";

/* the board lines calling at a stop */
function stopBlines(s) {
  var seen = {}, out = [];
  arr(SV.X.linesOfStop[s.id]).forEach(function (id) { var g = SV.X.blineOf[id]; if (g && g.dirs.length && !seen[g.key]) { seen[g.key] = 1; out.push(g); } });
  return out.sort(function (a, b) { return String(a.number).localeCompare(String(b.number), undefined, { numeric: true }); });
}
function capText(o) { var c = obj(o); return fmtInt(c.passengers) + " / " + fmtInt(c.mail) + " / " + fmtInt(c.goods); }
function capSum(o) { var c = obj(o); return num(c.passengers) + num(c.mail) + num(c.goods); }

SV.VIEWS.stops = function (host) {
  var f = SV.filters.stops || (SV.filters.stops = { q: "", owner: "", type: "", state: { sort: null, dir: 1 } });
  html(host, "<h1>Stops</h1>");
  var all = arr(SV.D.stops);
  var rows = all.filter(function (s) {
    if (f.owner !== "" && String(num(s.owner_id, -1)) !== f.owner) return false;
    if (f.type !== "" && arr(s.station_types).indexOf(f.type) < 0) return false;
    return matches(str(s.name), f.q);
  });
  var typeOpts = [{ value: "", label: "All types" }];
  Object.keys(SV.X.stopTypes).sort().forEach(function (t) { typeOpts.push({ value: t, label: titleOf(t) }); });
  SV.toolbar(host, [
    SV.textFilter(f.q, "Filter by name", function (v) { f.q = v; SV.rerender(); }),
    arr(SV.D.players).length > 1 ? SV.select(f.owner, SV.ownerOptions(), function (v) { f.owner = v; SV.rerender(); }) : null,
    SV.select(f.type, typeOpts, function (v) { f.type = v; SV.rerender(); }),
    SV.countLabel(rows.length, all.length, "stops")
  ]);
  SV.table(host, [
    { key: "name", label: "Name", clip: true, value: function (s) { return str(s.name); }, html: function (s) { return '<a href="#stop/' + s.id + '">' + esc(str(s.name, "Stop " + s.id)) + "</a>"; } },
    { key: "types", label: "Types", html: function (s) { return arr(s.station_types).map(typeBadge).join(""); } },
    { key: "lines", label: "Lines", value: function (s) { return stopBlines(s).length; }, html: function (s) {
      var gs = stopBlines(s);
      return gs.slice(0, 8).map(function (g) { return SV.blineChip(g); }).join(" ") + (gs.length > 8 ? ' <span class="dim">+' + (gs.length - 8) + "</span>" : "");
    } },
    { key: "wait", label: "Waiting", num: true, title: "Passengers waiting", value: function (s) { return num(obj(s.waiting_total).passengers); }, html: function (s) { return fmtInt(obj(s.waiting_total).passengers); } },
    { key: "full", label: "Full", num: true, title: "Waiting passengers against the stop's room for them",
      value: function (s) { return num(obj(s.waiting_total).passengers) / Math.max(1, num(obj(s.capacity).passengers)); },
      html: function (s) { return num(obj(s.capacity).passengers) ? loadBar(100 * num(obj(s.waiting_total).passengers) / num(obj(s.capacity).passengers)) : ""; } },
    { key: "dep", label: "Left last month", num: true, value: function (s) { return num(arr(obj(s.stats).departed)[1]); }, html: function (s) { return fmtInt(arr(obj(s.stats).departed)[1]); } },
    { key: "unhappy", label: "Unhappy", num: true, title: "Unhappy passengers last month", value: function (s) { return num(arr(obj(s.stats).unhappy)[1]); }, html: function (s) { return fmtInt(arr(obj(s.stats).unhappy)[1]); } },
    { key: "tiles", label: "Tiles", num: true, value: function (s) { return arr(s.tiles).length; } },
    { key: "pos", label: "Position", value: function (s) { return posText(s.pos); }, html: function (s) { return fmtPos(s.pos); } }
  ], rows, { state: f.state, rerender: SV.rerender, href: function (s) { return "#stop/" + s.id; }, emptyText: "No stops match this filter." });
};

SV.DETAILS.stop = function (host, id, sub) {
  var s = SV.X.stop[id];
  if (!s) { html(host, '<div class="empty">No stop with id ' + esc(id) + " in this export.</div>"); return; }
  id = s.id;
  html(host, '<div class="crumbs"><a href="#stops">Stops</a></div>');
  html(host, '<div class="detail-head"><h1>' + esc(SV.shortStop(id)) + "</h1>" + arr(s.station_types).map(typeBadge).join("") +
    (SV.LIVE || s.boards ? '<span class="spacer"></span><a class="btn" href="#board/' + s.id + '" title="The departure boards alone, large, for a second screen' +
      (SV.LIVE ? ", live" : "") + '">Full-screen board</a>' : "") + "</div>");
  if (SV.shortStop(id) !== str(s.name)) html(host, '<div class="lead">' + esc(str(s.name)) + "</div>");
  var lines = arr(SV.X.linesOfStop[id]);
  var hasTrack = SV.X.tracks && arr(s.tiles).some(function (t) { return arr(SV.X.tracks.at.get(t.x * 65536 + t.y)).length; });
  var tab = sub || "";
  SV.tabs(host, "stop/" + id, [
    { id: "", label: "Overview" },
    { id: "departures", label: "Departures", hidden: !lines.length },
    { id: "layout", label: "Track layout", hidden: !hasTrack },
    { id: "spider", label: "Spider map", hidden: !lines.length },
    { id: "platforms", label: "Platforms", count: arr(s.platforms).length, hidden: !arr(s.platforms).length },
    { id: "convoys", label: "Convoys", count: arr(s.convoy_ids).length },
    { id: "stats", label: "Statistics" }
  ], tab);
  ({ "": stopOverview, departures: stopDepartures, layout: stopLayout, spider: function (h, st) { SV.spiderMap(h, st); },
     platforms: stopPlatforms, convoys: stopConvoys, stats: stopStats }[tab] || stopOverview)(host, s);
};

function stopOverview(host, s) {
  var en = obj(s.enabled), handles = [];
  if (en.passengers) handles.push("passengers");
  if (en.mail) handles.push("mail");
  if (en.goods) handles.push("goods");
  var lines = arr(SV.X.linesOfStop[s.id]).map(function (id) { return SV.X.line[id]; }).filter(Boolean);
  SV.statTiles(host, [
    { label: "Passengers waiting", value: fmtInt(obj(s.waiting_total).passengers), sub: "room for " + fmtInt(obj(s.capacity).passengers) },
    { label: "Left last month", value: fmtInt(arr(obj(s.stats).departed)[1]), sub: fmtInt(arr(obj(s.stats).arrived)[1]) + " arrived" },
    { label: "Unhappy last month", value: fmtInt(arr(obj(s.stats).unhappy)[1]), sub: fmtInt(arr(obj(s.stats).no_route)[1]) + " without a route" },
    { label: "Lines", value: fmtInt(lines.length), sub: fmtInt(arr(s.convoy_ids).length) + " convoys heading here" }
  ]);
  var cols = el("div", "cols");
  host.appendChild(cols);
  var left = el("div"), right = el("div");
  cols.appendChild(left); cols.appendChild(right);
  heading(left, "Lines");
  var byType = {}, seenB = {};
  lines.forEach(function (l) {
    var g = SV.X.blineOf[l.id];
    if (!g || !g.dirs.length || seenB[g.key]) return;
    seenB[g.key] = 1;
    (byType[g.type] || (byType[g.type] = [])).push(g);
  });
  var lh = '<div class="card">';
  Object.keys(byType).sort().forEach(function (t) {
    lh += '<div style="margin:3px 0">' + typeBadge(t) + ' <span class="chips" style="display:inline-flex">' +
      byType[t].sort(function (a, b) { return String(a.number).localeCompare(String(b.number), undefined, { numeric: true }); })
        .map(function (g) { return SV.blineChip(g); }).join("") + "</span></div>";
  });
  html(left, lh + (lines.length ? "" : '<span class="faint">No line stops here.</span>') + "</div>");
  heading(left, "Stop");
  html(left, '<div class="card">' + SV.kv([
    ["Id", esc(String(s.id))], ["Owner", esc(SV.playerName(s.owner_id))], ["Position", fmtPos(s.pos) + ' <a href="#map/stop/' + s.id + '">on the map</a>'],
    ["Tiles", fmtInt(arr(s.tiles).length)], ["Handles", handles.length ? esc(handles.join(", ")) : '<span class="faint">nothing</span>'],
    ["Room", '<span class="mono">' + capText(s.capacity) + '</span> <span class="faint">passengers / mail / goods</span>'],
    ["Waiting", '<span class="mono">' + capText(s.waiting_total) + "</span>" + (num(obj(s.waiting_total).missed) ? ', <span class="warnc">' + fmtInt(obj(s.waiting_total).missed) + " missed a full vehicle</span>" : "")],
    arr(s.buildings).length ? ["Buildings", esc(uniq(arr(s.buildings).map(function (b) { return str(b.name); })).slice(0, 6).join(", "))] : null
  ]) + "</div>");
  heading(left, "Waiting goods");
  SV.table(left, [
    { key: "g", label: "Goods", html: function (w) { return esc(str(w.goods_name, SV.goodsName(w.goods_index))); } },
    { key: "a", label: "Amount", num: true, html: function (w) { return fmtInt(w.amount); } },
    { key: "m", label: "Missed a full vehicle", num: true, html: function (w) { return num(w.missed) ? fmtInt(w.missed) : '<span class="faint">-</span>'; } }
  ], arr(s.waiting), { short: true, onSort: false, emptyText: "Nothing is waiting here." });

  heading(right, "Departure boards", '<span class="sub">' + (SV.LIVE ? "live, the game now" : "as in the save") + '</span>');
  if (lines.length) {
    savedBoards(right, s, 8);
    html(right, '<a href="#stop/' + s.id + '/departures">Whole boards, or the timetable at any time</a>');
  }
  heading(right, "Direct connections");
  var byHalt = {};
  arr(s.connections).forEach(function (c) {
    var k = String(c.halt_id);
    if (!byHalt[k]) byHalt[k] = { halt_id: c.halt_id, catgs: [] };
    if (byHalt[k].catgs.indexOf(c.catg_index) < 0) byHalt[k].catgs.push(c.catg_index);
  });
  SV.table(right, [
    { key: "halt", label: "Stop", clip: true, value: function (c) { return SV.shortStop(c.halt_id); }, html: function (c) { return SV.shortStopLink(c.halt_id); } },
    { key: "catg", label: "Carries", html: function (c) { return esc(c.catgs.map(SV.catgName).join(", ")); } }
  ], Object.keys(byHalt).map(function (k) { return byHalt[k]; }), { short: true, emptyText: "No direct connections." });
}
function uniq(a) { var o = [], s = {}; a.forEach(function (x) { if (!s[x]) { s[x] = 1; o.push(x); } }); return o; }

/* ------------------------------------------------------------- departures */

/* ----------------------------------------------------------- departure boards
   Like the stop window's boards: the blue train board (time, train, line, destination with vias, track, delay) and
   the amber board of the other vehicles (line, destination with vias, when, delay). "In the save": the rows the boards
   showed when the game was saved (stop.boards in the export: the trains that take the slots, their delays, track
   changes). "Timetable": any time of the day, worked out from the schedules (slots, running times), without trains. */

SV.BOARD_KINDS = [{ id: "trains", label: "Trains" }, { id: "others", label: "Buses, trams and boats" }];
function boardKindOf(l) { return str(l.board_kind, SV.TRAIN_TYPES[l.type] ? "trains" : "others"); }

/* rows of a boards object (stop.boards of the export, or the running game's api/stop), times as minutes of that
   day; cal: the calendar of the moment the boards are from */
SV.boardRows = function (boards, kind, cal) {
  var base = num(cal.minutes) - (num(cal.hour) * 60 + num(cal.minute));
  var rows = [], byRow = {};
  arr(obj(boards)[kind]).forEach(function (r) {
    var l = SV.X ? SV.X.line[r.line_id] : null;
    var row = { time: has(r.slot) ? r.slot - base : r.expected - base, expected: r.expected - base, delay: r.delay, train: str(r.train), convoy: r.convoy_id,
      line: l, number: str(r.number), to: str(r.to), via: str(r.via), platform: str(r.platform), planned: str(r.planned_platform),
      pstate: str(r.platform_state), timed: has(r.slot) };
    if (r.coupled && byRow[r.row]) { byRow[r.row].pair = row; return; }
    byRow[r.row] = row;
    rows.push(row);
  });
  return rows;
};
/* rows of the board as saved */
function savedBoardRows(s, kind) { return SV.boardRows(s.boards, kind, obj(obj(obj(SV.D.meta).date).calendar)); }
/* rows worked out from the timetables between from and to */
function plannedBoardRows(s, kind, from, to) {
  var r = SV.departuresAt(s.id, from, to), rows = [];
  r.rows.forEach(function (x) {
    if (x.hold || boardKindOf(x.line) !== kind) return;
    var b = SV.boardOf(x.line, x.idx);
    if (!b) return;
    rows.push({ time: x.time, expected: x.time, delay: -1, train: b.category, convoy: 0, line: x.line, number: b.number, to: b.to, via: b.via,
      platform: str(x.e.platform), planned: str(x.e.platform), pstate: "planned", timed: true, est: x.kind === "estimated",
      couple: has(x.e.couple_line_id) ? x.e.couple_line_id : null });
  });
  var untimed = r.untimed.filter(function (x) { return boardKindOf(x.line) === kind && SV.boardOf(x.line, x.idx); });
  return { rows: rows, untimed: untimed };
}
/* a line number as the boards show it: "Ex1/R62" (every part beginning with a letter, at most 4) shows its parts
   in turn every 3 s (SV.switchNumbers), as wide as the widest part (board_names_t::split_line_number) */
SV.numberParts = function (n) {
  n = str(n);
  var p = n.split("/");
  if (p.length < 2 || p.length > 4 || !p.every(function (x) { return /^\p{L}/u.test(x); })) return [n];
  return p;
};
SV.numberHtml = function (n) {
  var p = SV.numberParts(n);
  if (p.length < 2) return esc(n);
  return '<span class="swn" title="' + esc(n) + '">' + p.map(function (x, i) { return '<span class="' + (i === SV.switchPhase % p.length ? "on" : "") + '">' + esc(x) + "</span>"; }).join("") + "</span>";
};
SV.switchPhase = 0;
SV.switchNumbers = function () {
  SV.switchPhase++;
  var all = document.querySelectorAll(".swn");
  for (var i = 0; i < all.length; i++) {
    var k = all[i].children;
    for (var j = 0; j < k.length; j++) k[j].classList.toggle("on", j === SV.switchPhase % k.length);
  }
};
setInterval(SV.switchNumbers, 3000);
/* the colour of a board row's number: its board line's, or (no snapshot, the board page) one by the number */
SV.boardColor = function (row) {
  var g = row.line && SV.X ? SV.X.blineOf[row.line.id] : null;
  if (g) return SV.blineColor(g);
  return row.number ? palette(hashStr(SV.numberParts(row.number)[0])) : cssVar("--text-dim");
};
function badgeHtml(row) {
  var g = row.line && SV.X ? SV.X.blineOf[row.line.id] : null;
  var c = SV.boardColor(row);
  var inner = '<span class="chip" style="--c:' + c + ";color:" + chipInk(c) + '">' + (row.number ? SV.numberHtml(row.number) : "–") + "</span>";
  return g ? '<a class="chiplink" href="#bline/' + encodeURIComponent(g.key) + '">' + inner + "</a>" : inner;
}
function renderBoard(host, rows, kind, opt) {
  opt = opt || {};
  var train = kind === "trains", nowM = has(opt.now) ? opt.now : SV.nowMinute();
  /* a metro (rail on the city board): its platforms are tracks too */
  var RAIL = { rail: 1, monorail: 1, maglev: 1, narrowgauge: 1 };
  var numbered = rows.filter(function (r) { return r.platform; });
  var tracks = train || (numbered.length > 0 && numbered.every(function (r) { return r.line && RAIL[r.line.type]; }));
  var h = '<div class="gboard ' + (train ? "gb-train" : "gb-other") + '"><div class="gb-head"><span>' + esc(opt.title || (train ? "Departures" : "Departures")) +
    '</span><span class="gb-clock">' + esc(opt.clock || "") + "</span></div>";
  if (!rows.length) return html(host, h + '<div class="gb-empty">' + esc(opt.empty || "No departures.") + "</div></div>");
  h += '<table><thead><tr><th>' + (train ? "Time" : "") + "</th>" + (train ? "<th>Train</th>" : "") + "<th>Line</th><th>To</th>" + (opt.tracks ? "<th>" + (tracks ? "Track" : "Stand") + "</th>" : "") + "<th>" + (train ? "Delay" : "") + "</th></tr></thead><tbody>";
  rows.forEach(function (r) {
    var t = fmtClock(r.time);
    if (!train && opt.relative) { var dm = Math.round(r.expected - nowM); t = dm <= 0 ? "now" : dm < 60 ? dm + " min" : fmtClock(r.time); }
    var delay = r.delay > 0 ? '<span class="gb-late">+' + r.delay + " min</span>" : r.delay === 0 ? "" : "";
    var trainCell = r.convoy ? '<a href="#convoy/' + r.convoy + '">' + esc(r.train || ("#" + r.convoy)) + "</a>" : esc(r.train || "");
    if (r.pair && r.pair.convoy) trainCell += '<div class="gb-via">+ <a href="#convoy/' + r.pair.convoy + '">' + esc(r.pair.train || ("#" + r.pair.convoy)) + "</a></div>";
    else if (r.pair) trainCell += '<div class="gb-via" title="two trains coupled">2 trains</div>';
    var to = esc(r.to) + (r.pair && r.pair.to && r.pair.to !== r.to ? " / " + esc(r.pair.to) : "");
    var plat = r.platform ? '<span class="gb-track' + (r.pstate === "changed" ? " changed" : "") + '" title="' +
      (r.pstate === "changed" ? "changed from " + esc(r.planned) : r.pstate === "confirmed" ? "confirmed" : "planned") + '">' + esc(r.platform) + "</span>" : "";
    h += '<tr class="' + (r.time + Math.max(0, r.delay) < nowM - 1 && opt.saved ? "gb-past" : "") + '"><td class="gb-time">' + (r.est ? "~" : "") + t + "</td>" +
      (train ? '<td class="gb-train-no">' + trainCell + "</td>" : "") + "<td>" + badgeHtml(r) + (r.pair && r.pair.number !== r.number ? " " + badgeHtml(r.pair) : "") + "</td>" +
      '<td class="gb-dest">' + to + (r.via ? '<div class="gb-via">' + esc(r.via) + "</div>" : "") +
      (r.couple ? '<div class="gb-via">couples with ' + esc(SV.X.chip[r.couple] || "") + "</div>" : "") + "</td>" +
      (opt.tracks ? "<td>" + plat + "</td>" : "") + "<td>" + (train ? delay : (r.delay > 0 ? delay : "")) + "</td></tr>";
  });
  return html(host, h + "</tbody></table></div>");
}
function stopKinds(s) {
  var k = {};
  arr(SV.X.linesOfStop[s.id]).forEach(function (id) { k[boardKindOf(SV.X.line[id])] = 1; });
  Object.keys(obj(s.boards)).forEach(function (x) { k[x] = 1; });
  return SV.BOARD_KINDS.filter(function (x) { return k[x.id]; });
}
/* the boards as saved, small, for the overview */
function savedBoards(host, s, limit) {
  if (SV.LIVE) { SV.liveBoards(host, s.id, limit); return; }
  var kinds = stopKinds(s);
  if (!s.boards) { html(host, '<div class="empty">This export has no departure boards: export the save again with the current game.</div>'); return; }
  var wrap = el("div", "boardcols");
  host.appendChild(wrap);
  kinds.forEach(function (k) {
    var rows = savedBoardRows(s, k.id);
    var tracks = rows.some(function (r) { return r.platform; });
    renderBoard(wrap, limit ? rows.slice(0, limit) : rows, k.id, { title: k.label, clock: calendarText(SV.D.meta.date).split(",")[0], tracks: tracks, relative: true, saved: true,
      empty: "Nothing on this board." });
  });
}
function stopDepartures(host, s) {
  var kinds = stopKinds(s);
  var f = SV.filters["dep" + s.id] || (SV.filters["dep" + s.id] = { mode: SV.LIVE || s.boards ? "saved" : "planned", from: Math.floor(SV.nowMinute() / 5) * 5, hours: 2 });
  var bar = [SV.select(f.mode, [{ value: "saved", label: SV.LIVE ? "Live boards (the game now)" : "Boards as in the save" }, { value: "planned", label: "Timetable at any time" }], function (v) { f.mode = v; SV.rerender(); })];
  if (f.mode === "planned") {
    var fromIn = el("input"); fromIn.type = "time"; fromIn.value = pad2(Math.floor(f.from / 60)) + ":" + pad2(f.from % 60);
    fromIn.addEventListener("change", function () { var p = fromIn.value.split(":"); f.from = (+p[0]) * 60 + (+p[1] || 0); SV.rerender(); });
    bar.push(el("span", "lbl", "From"), fromIn, el("span", "lbl", "for"),
      SV.select(f.hours, [1, 2, 3, 6, 12, 24].map(function (h) { return { value: h, label: h + (h === 1 ? " hour" : " hours") }; }), function (v) { f.hours = +v; SV.rerender(); }),
      SV.button("Now", function () { f.from = Math.floor(SV.nowMinute() / 5) * 5; SV.rerender(); }),
      el("span", "count", "The timetable's slots and the running times from the last timetabled stop (~ estimated); the trains are known only in the save's boards"));
  } else {
    bar.push(el("span", "count", SV.LIVE ? "As the stop's boards show them in the running game, every 2 seconds: the trains taking the slots, delays, track changes (yellow)" :
      "As the stop's boards showed them at " + esc(calendarText(SV.D.meta.date)) + ": the trains taking the slots, delays, track changes (yellow)"));
  }
  SV.toolbar(host, bar);
  if (f.mode === "saved") { savedBoards(host, s, 0); return; }
  var wrap = el("div", "boardcols");
  host.appendChild(wrap);
  kinds.forEach(function (k) {
    var r = plannedBoardRows(s, k.id, f.from, f.from + f.hours * 60);
    renderBoard(wrap, r.rows, k.id, { title: k.label, clock: fmtClock(f.from, false) + "–" + fmtClock(f.from + f.hours * 60, false),
      tracks: r.rows.some(function (x) { return x.platform; }), empty: "No timetabled departures in this window." });
    if (r.untimed.length) {
      var seen = {}, items = [];
      r.untimed.forEach(function (x) {
        var b = SV.boardOf(x.line, x.idx), key = b.number + "→" + b.to;
        if (seen[key]) return;
        seen[key] = 1;
        items.push(badgeHtml({ line: x.line, number: b.number }) + " " + esc(b.to));
      });
      html(wrap.lastChild, '<div class="gb-foot">Without a timetable: ' + items.join(" · ") + "</div>");
    }
  });
}

/* ------------------------------------------------------------ track layout */

function stopLayout(host, s) {
  var tr = SV.X.tracks;
  if (!tr) { html(host, '<div class="empty">This export has no track data (the tracks section): export the save again with the current game.</div>'); return; }
  var x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9, zc = {};
  arr(s.tiles).forEach(function (t) {
    var on = arr(tr.at.get(t.x * 65536 + t.y)).filter(function (i) { return tr.z[i] === t.z; });
    if (!on.length) return;
    x0 = Math.min(x0, t.x); y0 = Math.min(y0, t.y); x1 = Math.max(x1, t.x); y1 = Math.max(y1, t.y);
    zc[t.z] = (zc[t.z] || 0) + on.length;
  });
  var levels = Object.keys(zc).map(Number).sort(function (a, b) { return zc[b] - zc[a]; });
  var f = SV.filters["lay" + s.id] || (SV.filters["lay" + s.id] = { z: levels.length > 1 ? String(levels[0]) : "all", res: true, trains: true, view: null });
  var zOK = function (z) { return f.z === "all" || String(z) === f.z; };
  var alpha = function (t) { return zOK(tr.z[t]) ? 1 : 0.07; };
  /* the frame: the stop's tiles on the chosen level and the throats around them */
  function frame() {
    var a = 1e9, b = 1e9, c = -1e9, d = -1e9;
    arr(s.tiles).forEach(function (t) {
      if (!zOK(t.z) || !arr(tr.at.get(t.x * 65536 + t.y)).some(function (i) { return tr.z[i] === t.z; })) return;
      a = Math.min(a, t.x); b = Math.min(b, t.y); c = Math.max(c, t.x); d = Math.max(d, t.y);
    });
    if (a > c) { a = x0; b = y0; c = x1; d = y1; }
    cv.fit(a - 7, b - 7, c + 8, d + 8, 0.02);
  }
  var bar = [];
  if (levels.length > 1) {
    bar.push(el("span", "lbl", "Level"));
    bar.push(SV.select(f.z, [{ value: "all", label: "All levels" }].concat(levels.sort(function (a, b) { return b - a; }).map(function (z) {
      return { value: String(z), label: "height " + z + " (" + zc[z] + " tiles)" };
    })), function (v) { f.z = v; frame(); }));
  }
  bar.push(SV.checkbox("Reserved track", f.res, function (v) { f.res = v; cv.draw(); }));
  bar.push(SV.checkbox("Trains", f.trains, function (v) { f.trains = v; cv.draw(); }));
  bar.push(SV.button("Fit", function () { frame(); }));
  bar.push(el("span", "count", "Hover a tile for its track and signals · drag, wheel"));
  SV.toolbar(host, bar);
  var box = el("div", "layoutbox tall");
  host.appendChild(box);
  /* platform numbers at the middle of their tiles */
  var plats = arr(s.platforms).filter(function (p) { return p.kind === "track" && has(p.number) && arr(p.tiles).length; }).map(function (p) {
    var sx = 0, sy = 0, z = arr(p.tiles)[0].z;
    p.tiles.forEach(function (t) { sx += t.x; sy += t.y; });
    return { n: p.number, x: sx / p.tiles.length + 0.5, y: sy / p.tiles.length + 0.5, z: z, p: p };
  });
  var view = f.view || (f.view = { scale: 30, ox: 0, oy: 0 });
  var cv = SV.canvasView(box, {
    view: view, maxScale: 90, minScale: 1,
    paint: function (ctx, v) {
      var C = SV.trackColors();
      ctx.fillStyle = C.land; ctx.fillRect(0, 0, v.w, v.h);
      var bx0 = Math.floor(v.wx(0)) - 1, by0 = Math.floor(v.wy(0)) - 1, bx1 = Math.ceil(v.wx(v.w)) + 1, by1 = Math.ceil(v.wy(v.h)) + 1;
      /* faint tile grid close up */
      if (v.scale >= 14) {
        ctx.strokeStyle = cssVar("--grid"); ctx.lineWidth = 1; ctx.beginPath();
        for (var gx = bx0; gx <= bx1; gx++) { ctx.moveTo(v.sx(gx) + 0.5, 0); ctx.lineTo(v.sx(gx) + 0.5, v.h); }
        for (var gy = by0; gy <= by1; gy++) { ctx.moveTo(0, v.sy(gy) + 0.5); ctx.lineTo(v.w, v.sy(gy) + 0.5); }
        ctx.stroke();
      }
      SV.drawTracks(ctx, v, SV.tilesInBox(bx0, by0, bx1, by1), { colors: C, res: f.res, detail: true, alpha: alpha });
      SV.drawSignals(ctx, v, bx0, by0, bx1, by1, { colors: C, alphaZ: function (z) { return zOK(z) ? 1 : 0; } });
      ctx.font = "700 " + Math.max(10, Math.min(15, v.scale * 0.42)) + "px system-ui, sans-serif"; ctx.textAlign = "center"; ctx.textBaseline = "middle";
      plats.forEach(function (p) {
        if (!zOK(p.z)) return;
        var x = v.sx(p.x), y = v.sy(p.y), w = ctx.measureText(p.n).width + 10;
        ctx.fillStyle = C.text; SV.roundRect(ctx, x - w / 2, y - 9, w, 18, 4); ctx.fill();
        ctx.fillStyle = C.panel; ctx.fillText(p.n, x, y + 0.5);
      });
      if (f.trains) SV.drawConvoys(ctx, v, nearConvoys(bx0, by0, bx1, by1), { colors: C, alphaZ: function (z) { return zOK(z) ? 1 : 0.15; } });
      ctx.textBaseline = "alphabetic";
    },
    hit: function (px, py, v) {
      var list = f.trains ? nearConvoys(v.wx(0), v.wy(0), v.wx(v.w), v.wy(v.h)) : [];
      for (var i = 0; i < list.length; i++) {
        var q = obj(list[i].pos);
        if (zOK(q.z) && Math.abs(v.sx(q.x + 0.5) - px) < 14 && Math.abs(v.sy(q.y + 0.5) - py) < 9) {
          var c = list[i];
          return { tip: "<b>" + esc(str(c.name)) + "</b><br>" + stateBadge(c.state) + " " + SV.convoyNotes(c), href: "#convoy/" + c.id };
        }
      }
      var x = Math.floor(v.wx(px)), y = Math.floor(v.wy(py));
      for (var j = 0; j < plats.length; j++) {
        var p = plats[j];
        if (zOK(p.z) && Math.abs(v.sx(p.x) - px) < 12 && Math.abs(v.sy(p.y) - py) < 10) return { tip: platformTip(p.p) };
      }
      var t = SV.tileTip(x, y, function (z) { return zOK(z); });
      return t ? { tip: t } : null;
    }
  });
  if (!f.viewSet) { frame(); f.viewSet = true; } else cv.draw();
  /* who holds track here */
  var holders = {};
  SV.tilesInBox(x0 - 12, y0 - 12, x1 + 12, y1 + 12).forEach(function (t) { if (tr.res[t]) holders[tr.res[t]] = (holders[tr.res[t]] || 0) + 1; });
  var hk = Object.keys(holders);
  html(host, '<div class="maplegend" style="position:static;margin-top:8px;max-width:none">' +
    '<span><i style="background:var(--text)"></i>signal at danger (its resting aspect)</span><span><i style="background:var(--s-good)"></i>cleared for a train</span><span><i style="background:var(--s-warning)"></i>next at danger</span>' +
    "<span>arrows: the direction of the trains that obey a signal, on their right</span><span>letters: LT station boundary, P platform, B block post, C choose, E end of choose, V pre-signal, L long block</span>" +
    "<span>dashed: tunnel · box: bridge · square: depot</span></div>");
  if (hk.length) {
    heading(host, "Trains holding track here");
    html(host, '<div class="chips">' + hk.map(function (id) {
      var c = SV.X.convoy[id];
      return '<span><span class="swatch" style="background:' + SV.convoyColor(id) + '"></span>' + (c ? SV.convoyLink(id) : "#" + id) + ' <span class="dim">' + holders[id] + " tiles</span></span>";
    }).join(" &nbsp; ") + "</div>");
  }
  function nearConvoys(ax, ay, bx, by) {
    return arr(SV.D.convoys).filter(function (c) { var q = obj(c.pos); return q.x >= ax - 1 && q.x <= bx + 1 && q.y >= ay - 1 && q.y <= by + 1; });
  }
}
function platformTip(p) {
  var h = "<b>Track " + esc(p.number) + "</b>" + (p.dead_end ? " (bay)" : "") + ", " + plural(arr(p.tiles).length, "tile");
  arr(p.groups).forEach(function (g) {
    h += "<div>" + arr(g.lines).map(function (x) { return SV.lineChip(x.line_id, { nolink: true }); }).join(" ") + " → " + esc(str(g.heading_name, g.next_name)) + "</div>";
  });
  if (arr(p.arrivals).length) h += '<div class="k">arrivals: ' + arr(p.arrivals).map(function (x) { return esc(SV.X.chip[x.line_id] || x.line_id); }).join(", ") + "</div>";
  return h;
}

/* --------------------------------------------------------------- platforms */

function stopPlatforms(host, s) {
  html(host, '<div class="lead">Each station track or stand with the lines boarding there, grouped by where they go next (as the platform cards show them).</div>');
  var list = arr(s.platforms).slice().sort(function (a, b) { return String(a.number).localeCompare(String(b.number), undefined, { numeric: true }); });
  SV.table(host, [
    { key: "n", label: "No.", value: function (p) { return str(p.number); }, html: function (p) { return has(p.number) ? '<span class="plat">' + esc(p.number) + "</span>" : '<span class="faint">-</span>'; } },
    { key: "k", label: "Kind", value: function (p) { return str(p.kind); }, html: function (p) { return esc(p.kind) + (p.dead_end ? ' <span class="dim">bay</span>' : "") + (has(p.direction) ? ' <span class="dim">' + esc(p.direction) + "</span>" : ""); } },
    { key: "t", label: "Tiles", num: true, value: function (p) { return arr(p.tiles).length; } },
    { key: "g", label: "Boarding", wide: true, html: function (p) {
      return arr(p.groups).map(function (g) {
        return "<div>" + arr(g.lines).map(function (x) { return SV.lineChip(x.line_id); }).join(" ") + " → " + (has(g.heading_halt_id) ? SV.shortStopLink(g.heading_halt_id) : esc(str(g.heading_name))) +
          (has(g.next_halt_id) && g.next_halt_id !== g.heading_halt_id ? ' <span class="dim">next ' + esc(SV.shortStop(g.next_halt_id)) + "</span>" : "") + "</div>";
      }).join("") || '<span class="faint">-</span>';
    } },
    { key: "a", label: "Arrivals only", html: function (p) { return arr(p.arrivals).map(function (x) { return SV.lineChip(x.line_id); }).join(" "); } }
  ], list, { free: true, all: true });
}

function stopConvoys(host, s) {
  SV.convoyTable(host, arr(s.convoy_ids).map(function (id) { return SV.X.convoy[id]; }).filter(Boolean), {});
}
function stopStats(host, s) {
  var st = obj(s.stats), g = el("div", "grid2");
  host.appendChild(g);
  monthChart(g, "Passengers leaving", st.departed);
  monthChart(g, "Passengers arriving", st.arrived);
  monthChart(g, "Waiting at month end", st.waiting);
  monthChart(g, "Unhappy", st.unhappy);
  monthChart(g, "Without a route", st.no_route);
  monthChart(g, "Convoys arrived", st.convoys_arrived);
  heading(host, "Table");
  SV.monthTable(host, st, [{ key: "arrived", label: "Arrived" }, { key: "departed", label: "Left" }, { key: "waiting", label: "Waiting" },
    { key: "happy", label: "Happy" }, { key: "unhappy", label: "Unhappy" }, { key: "no_route", label: "No route" }, { key: "walked", label: "Walked" },
    { key: "convoys_arrived", label: "Convoys arrived" }]);
}
