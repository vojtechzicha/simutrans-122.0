/* Simutrans save viewer: the board lines list and a board line's pages (directions, timetable per direction, map,
   trains, the game lines behind it, statistics). */
"use strict";

SV.VIEWS.lines = function (host, sub) {
  var f = SV.filters.lines || (SV.filters.lines = { q: "", owner: "", type: "", tt: "", mode: "board", state: { sort: null, dir: 1 }, bstate: { sort: null, dir: 1 } });
  if (sub && sub.indexOf("type=") === 0) { f.type = sub.slice(5); history.replaceState(null, "", "#lines"); }
  if (f.mode === "game") return SV.gameLinesList(host, f);
  html(host, "<h1>Lines</h1>");
  html(host, '<div class="lead">Lines as the departure boards show them, each in its directions. One board line can be several game lines ' +
    '(and a game line usually runs both ways); the game lines are on each line\'s page and under "Game lines".</div>');
  var all = SV.X.blines.filter(function (g) { return g.dirs.length; });
  var rows = all.filter(function (g) {
    if (f.type !== "" && g.type !== f.type) return false;
    if (f.tt === "yes" && !g.lines.some(SV.hasTimetable)) return false;
    if (f.tt === "no" && g.lines.some(SV.hasTimetable)) return false;
    if (f.tt === "empty" && SV.blineConvoys(g).length) return false;
    return matches(g.number + " " + g.dirs.map(function (d) { return d.to; }).join(" ") + " " + g.lines.map(function (l) { return str(l.name); }).join(" "), f.q);
  });
  var typeOpts = [{ value: "", label: "All types" }];
  Object.keys(SV.X.lineTypes).sort().forEach(function (t) { typeOpts.push({ value: t, label: titleOf(t) }); });
  SV.toolbar(host, [
    SV.select(f.mode, [{ value: "board", label: "Board lines" }, { value: "game", label: "Game lines" }], function (v) { f.mode = v; SV.rerender(); }),
    SV.textFilter(f.q, "Filter by number, destination or name", function (v) { f.q = v; SV.rerender(); }),
    SV.select(f.type, typeOpts, function (v) { f.type = v; SV.rerender(); }),
    SV.select(f.tt, [{ value: "", label: "All lines" }, { value: "yes", label: "With a timetable" }, { value: "no", label: "Without a timetable" },
      { value: "empty", label: "Without trains" }], function (v) { f.tt = v; SV.rerender(); }),
    SV.countLabel(rows.length, all.length, "board lines")
  ]);
  SV.table(host, [
    { key: "chip", label: "Line", value: function (g) { return g.number; }, html: function (g) { return SV.blineChip(g); } },
    { key: "dirs", label: "Directions", clip: true, value: function (g) { return g.dirs.map(function (d) { return d.to; }).join(" / "); },
      html: function (g) { return SV.blineLink(g); } },
    { key: "type", label: "Type", value: function (g) { return g.type; }, html: function (g) { return typeBadge(g.type); } },
    { key: "st", label: "Stops", num: true, value: function (g) { var s = {}; g.dirs.forEach(function (d) { d.stops.forEach(function (h) { s[h] = 1; }); }); return Object.keys(s).length; } },
    { key: "hw", label: "Every", num: true, value: function (g) { return SV.blineHeadway(g) || null; },
      html: function (g) { var h = SV.blineHeadway(g); return h ? fmtInt(h) + " min" : '<span class="faint">-</span>'; } },
    { key: "cv", label: "Trains", num: true, value: function (g) { return SV.blineConvoys(g).length; } },
    { key: "dl", label: "Delay", num: true, title: "Average delay at the last timetabled stop", value: function (g) {
      var c = SV.blineConvoys(g).filter(function (x) { return has(x.departure_delay); }); return c.length ? c.reduce(function (a, x) { return a + x.departure_delay; }, 0) / c.length : -1;
    }, html: function (g) {
      var c = SV.blineConvoys(g).filter(function (x) { return has(x.departure_delay); });
      if (!c.length) return '<span class="faint">-</span>';
      var d = c.reduce(function (a, x) { return a + x.departure_delay; }, 0) / c.length;
      return '<span class="' + (d >= 5 ? "warnc" : "dim") + '">' + d.toFixed(1) + "</span>";
    } },
    { key: "tr", label: "Carried", num: true, title: "Carried last month", value: function (g) { return SV.blineStat(g, "transported", 1); }, html: function (g) { return fmtInt(SV.blineStat(g, "transported", 1)); } },
    { key: "pr", label: "Profit", num: true, title: "Profit last month", value: function (g) { return SV.blineStat(g, "profit", 1); }, html: function (g) { return signed(SV.blineStat(g, "profit", 1), true); } },
    { key: "gl", label: "Game lines", num: true, value: function (g) { return g.lines.length; } }
  ], rows, { state: f.bstate, rerender: SV.rerender, href: function (g) { return "#bline/" + encodeURIComponent(g.key); }, emptyText: "No lines match this filter." });
};

/* ------------------------------------------------------------- board line */

SV.DETAILS.bline = function (host, key, sub) {
  var g = SV.X.bline[key];
  if (!g) { html(host, '<div class="empty">No such line in this export.</div>'); return; }
  html(host, '<div class="crumbs"><a href="#lines">Lines</a> / ' + esc(titleOf(g.type)) + "</div>");
  html(host, '<div class="detail-head">' + SV.blineChip(g, { nolink: true }) + "<h1>" + esc(g.dirs.map(function (d) { return d.to; }).join(" ↔ ") || str(g.lines[0].name)) +
    "</h1>" + typeBadge(g.type) + "</div>");
  var tt = SV.hasCalendar() && g.lines.some(SV.hasTimetable);
  var parts = (sub || "").split("/"), tab = parts[0] || "";
  SV.tabs(host, "bline/" + encodeURIComponent(g.key), [
    { id: "", label: "Overview" },
    { id: "timetable", label: "Timetable", hidden: !tt || !g.dirs.length },
    { id: "map", label: "Map" },
    { id: "trains", label: "Trains", count: SV.blineConvoys(g).length },
    { id: "game", label: "Game lines", count: g.lines.length },
    { id: "stats", label: "Statistics" }
  ], tab);
  ({ "": blineOverview, timetable: blineTimetable, map: blineMap, trains: blineTrains, game: blineGame, stats: blineStats }[tab] || blineOverview)(host, g, parts[1]);
};

function blineOverview(host, g) {
  var convoys = SV.blineConvoys(g), hw = SV.blineHeadway(g);
  var dl = convoys.filter(function (c) { return has(c.departure_delay); });
  SV.statTiles(host, [
    { label: "Trains", value: fmtInt(convoys.length), href: "#bline/" + encodeURIComponent(g.key) + "/trains" },
    hw ? { label: "Every", value: fmtInt(hw) + " min", href: "#bline/" + encodeURIComponent(g.key) + "/timetable" } : null,
    dl.length ? { label: "Average delay", value: (dl.reduce(function (a, c) { return a + c.departure_delay; }, 0) / dl.length).toFixed(1) + " min" } : null,
    { label: "Carried last month", value: fmtInt(SV.blineStat(g, "transported", 1)) },
    { label: "Profit last month", value: signed(SV.blineStat(g, "profit", 1), true) },
    { label: "Game lines", value: fmtInt(g.lines.length), href: "#bline/" + encodeURIComponent(g.key) + "/game" }
  ]);
  g.dirs.forEach(function (d, di) {
    heading(host, "→ " + d.to, '<span class="sub">' + plural(d.stops.length, "stop") + (d.legs.length > 1 ? ", " + d.legs.length + " runs" : "") + "</span>");
    dirStrip(host, g, d);
    if (SV.hasCalendar() && g.lines.some(SV.hasTimetable)) {
      var now = SV.nowMinute(), trips = SV.dirTrips(d, now - 30, now + 240).filter(function (t) { return true; });
      var first = d.stops[0];
      var next = [];
      trips.forEach(function (t) {
        t.leg.deps.forEach(function (dep) { if (dep.halt === first && has(t.times[dep.idx]) && t.times[dep.idx] >= now) next.push(t.times[dep.idx]); });
      });
      next.sort(function (a, b) { return a - b; });
      if (next.length) html(host, '<div class="note">Next from ' + esc(SV.shortStop(first)) + ": " + next.slice(0, 8).map(function (m) { return fmtClock(m); }).join(" · ") +
        ' · <a href="#bline/' + encodeURIComponent(g.key) + "/timetable/" + di + '">timetable</a></div>');
    }
  });
  var cols = el("div", "cols");
  host.appendChild(cols);
  var a = el("div"), b = el("div");
  cols.appendChild(a); cols.appendChild(b);
  monthChart(a, "Carried per month", sumSeries(g, "transported"));
  monthChart(b, "Profit per month", sumSeries(g, "profit"), { money: true });
}
function sumSeries(g, key) {
  var out = [];
  g.lines.forEach(function (l) { arr(obj(l.stats)[key]).forEach(function (v, i) { out[i] = num(out[i]) + num(v); }); });
  return out;
}

/* the stops of a direction in a row, trains between the stop they left and the one they head for */
function dirStrip(host, g, d) {
  var stops = d.stops, W = 40 + stops.length * 62, H = 118, y = 82, color = SV.blineColor(g);
  var x = function (i) { return 24 + i * 62; };
  var s = '<svg width="' + W + '" height="' + H + '"><line x1="' + x(0) + '" x2="' + x(stops.length - 1) + '" y1="' + y + '" y2="' + y + '" stroke="' + color + '" stroke-width="5" stroke-linecap="round"/>';
  stops.forEach(function (h, i) {
    var end = i === 0 || i === stops.length - 1;
    s += '<a href="#stop/' + h + '"><circle class="stn" cx="' + x(i) + '" cy="' + y + '" r="' + (end ? 6 : 4.5) + '" stroke="' + color + '"/>' +
      '<text class="lbl' + (i === stops.length - 1 ? "" : "") + '" transform="translate(' + (x(i) + 3) + "," + (y - 12) + ') rotate(-36)">' + esc(SV.shortStop(h)) + "</text><title>" +
      esc(SV.shortStop(h)) + "</title></a>";
  });
  /* trains of this direction: heading for a stop of one of its legs */
  d.legs.forEach(function (leg) {
    var en = arr(obj(leg.line.schedule).entries), idxs = leg.deps.map(function (x) { return x.idx; });
    arr(leg.line.convoy_ids).forEach(function (cid) {
      var c = SV.X.convoy[cid];
      if (!c || !has(c.schedule_entry) || c.coupling === "joined") return;
      var nx = SV.convoyNext(c);
      if (!nx) return;
      /* heading for a stop of this leg (not its first: it is still on the way to the leg), or for the destination */
      var k = idxs.indexOf(nx.idx), toDest = nx.e.halt_id === d.toHalt && SV.prevStopIdx(en, nx.idx) === idxs[idxs.length - 1];
      var atFirst = k === 0 && (str(c.state) === "loading" || Math.abs(obj(c.pos).x - obj(nx.e.pos).x) + Math.abs(obj(c.pos).y - obj(nx.e.pos).y) < 3);
      if (k < 1 && !toDest && !atFirst) return;
      var bi = stops.indexOf(nx.e.halt_id), ai = atFirst ? bi : stops.indexOf(en[SV.prevStopIdx(en, nx.idx)].halt_id);
      if (bi < 0 || ai < 0) return;
      var pa = obj(en[SV.prevStopIdx(en, nx.idx)].pos), pb = obj(nx.e.pos), p = obj(c.pos);
      var da = Math.hypot(p.x - pa.x, p.y - pa.y), db = Math.hypot(p.x - pb.x, p.y - pb.y);
      var fr = atFirst || str(c.state) === "loading" || db < 2 ? 1 : da / Math.max(1, da + db);
      var cx = x(ai) + (x(bi) - x(ai)) * fr;
      var stuck = SV.convoyStuck(c);
      s += '<a class="trainmark" href="#convoy/' + c.id + '"><rect x="' + (cx - 9) + '" y="' + (y + 10) + '" width="18" height="13" rx="3" fill="' +
        (stuck ? "var(--s-critical)" : c.waiting_for ? "var(--s-warning)" : color) + '"/>' + (c.coupling === "primary" ? '<text x="' + cx + '" y="' + (y + 20) + '" text-anchor="middle">2×</text>' : "") +
        "<title>" + esc(str(c.name) + " · " + titleOf(str(c.state)) + (has(c.departure_delay) ? " · " + c.departure_delay + " min late" : "")) + "</title></a>";
    });
  });
  html(host, '<div class="card strip">' + s + "</svg></div>");
}

/* --------------------------------------------------------- timetable of a direction */

function blineTimetable(host, g, dsel) {
  var f = SV.filters["btt" + g.key] || (SV.filters["btt" + g.key] = { from: null, hours: null });
  var di = Math.max(0, Math.min(g.dirs.length - 1, +dsel || 0)), d = g.dirs[di];
  var hw = SV.blineHeadway(g);
  if (f.from === null) {
    f.hours = hw >= 60 ? 24 : hw >= 20 ? 8 : 4;
    f.from = f.hours >= 24 ? 0 : Math.max(0, Math.floor(SV.nowMinute() / 60) * 60 - 60);
  }
  /* direction switch */
  var sw = el("div", "chips");
  g.dirs.forEach(function (x, i) {
    var a = el("a", "btn" + (i === di ? " on" : ""), "→ " + esc(x.to));
    a.href = "#bline/" + encodeURIComponent(g.key) + "/timetable/" + i;
    sw.appendChild(a);
  });
  host.appendChild(sw);
  var fromIn = el("input"); fromIn.type = "time"; fromIn.value = pad2(Math.floor(f.from / 60)) + ":" + pad2(f.from % 60);
  fromIn.addEventListener("change", function () { var p = fromIn.value.split(":"); f.from = (+p[0]) * 60 + (+p[1] || 0); SV.rerender(); });
  var bar = SV.toolbar(host, [el("span", "lbl", "Trips leaving"), fromIn, el("span", "lbl", "for"),
    SV.select(f.hours, [1, 2, 4, 6, 8, 12, 24].map(function (h) { return { value: h, label: h + (h === 1 ? " hour" : " hours") }; }), function (v) { f.hours = +v; SV.rerender(); }),
    SV.button("Now", function () { f.from = Math.max(0, Math.floor(SV.nowMinute() / 60) * 60 - 60); SV.rerender(); }),
    el("span", "count", "<b>bold</b>: timetable slot · plain: learned running time · <i>~ italic</i>: estimated")]);
  bar.style.marginTop = "8px";
  var trips = SV.dirTrips(d, f.from, f.from + f.hours * 60);
  if (!trips.length) { html(host, '<div class="empty">No trip in this window.</div>'); return; }
  var multi = g.lines.length > 1;
  var nowM = SV.nowMinute();
  var h = '<div class="twrap free"><table class="tt"><thead><tr><th class="stop">Stop</th><th>Track</th>';
  trips.forEach(function (t) { h += "<th>" + (multi ? '<span class="faint" title="' + esc(str(t.line.name)) + '">' + esc(str(t.line.name).split(" ")[0]) + "</span><br>" : "") + fmtClock(t.start, false) + "</th>"; });
  h += "</tr></thead><tbody>";
  d.stops.forEach(function (halt, si) {
    var last = si === d.stops.length - 1;
    /* the track: the most common one of the trips' entries at this stop */
    var tracks = {};
    d.legs.forEach(function (leg) { leg.deps.forEach(function (x) { var e = obj(arr(obj(leg.line.schedule).entries)[x.idx]); if (x.halt === halt && has(e.platform)) tracks[e.platform] = 1; }); });
    h += '<tr class="' + (last ? "turn" : "") + '"><th class="stop">' + SV.shortStopLink(halt) + (last ? ' <span class="dim">arr.</span>' : "") + "</th><td>" +
      Object.keys(tracks).map(function (p) { return '<span class="plat">' + esc(p) + "</span>"; }).join(" ") + "</td>";
    trips.forEach(function (t) {
      var m = null, kd = null;
      if (last && t.times.arrHalt === halt) { m = t.times.arr; kd = "arr"; }
      else t.leg.deps.forEach(function (x) { if (x.halt === halt && has(t.times[x.idx]) && m === null) { m = t.times[x.idx]; kd = t.kinds[x.idx]; } });
      if (!has(m)) { h += '<td class="faint">|</td>'; return; }
      var near = Math.abs(((m % SV.DAY) + SV.DAY) % SV.DAY - nowM) < Math.max(3, hw / 2) && Math.floor(m / SV.DAY) === 0;
      h += '<td class="' + (kd === "slot" ? "slot" : kd === "estimated" ? "est" : kd === "arr" ? "dim" : "") + (near ? " now" : "") + '">' + (kd === "estimated" ? "~" : "") + fmtClock(m) + "</td>";
    });
    h += "</tr>";
  });
  html(host, h + "</tbody></table></div>");
  html(host, '<div class="note" style="margin-top:4px">| : the trip does not stop there. The last row is the arrival (a minute before it could leave again).</div>');
}

/* ------------------------------------------------------------------ others */

function blineMap(host, g) {
  /* the game lines' map, all of them */
  var tiles = {}, color = SV.blineColor(g), any = false;
  g.lines.forEach(function (l) { var lt = SV.lineTrackTiles(l); if (lt) { any = true; lt.tiles.forEach(function (t) { tiles[t] = color; }); } });
  var box = el("div", "layoutbox tall");
  host.appendChild(box);
  var x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9, stops = {};
  g.dirs.forEach(function (d) { d.stops.forEach(function (h) { stops[h] = 1; var p = obj(obj(SV.X.stop[h]).pos); if (typeof p.x === "number") { x0 = Math.min(x0, p.x); y0 = Math.min(y0, p.y); x1 = Math.max(x1, p.x); y1 = Math.max(y1, p.y); } }); });
  var convoys = SV.blineConvoys(g);
  var cv = SV.canvasView(box, {
    maxScale: 60,
    paint: function (ctx, v) {
      var C = SV.trackColors();
      ctx.fillStyle = C.land; ctx.fillRect(0, 0, v.w, v.h);
      var bx0 = Math.floor(v.wx(0)) - 1, by0 = Math.floor(v.wy(0)) - 1, bx1 = Math.ceil(v.wx(v.w)) + 1, by1 = Math.ceil(v.wy(v.h)) + 1;
      if (SV.X.tracks && v.scale >= 0.5) {
        SV.drawTracks(ctx, v, SV.tilesInBox(bx0, by0, bx1, by1), { colors: C, highlight: tiles, detail: true, alpha: function (t) { return tiles[t] ? 1 : 0.35; } });
        SV.drawSignals(ctx, v, bx0, by0, bx1, by1, { colors: C });
      } else if (any) {
        ctx.fillStyle = color;
        Object.keys(tiles).forEach(function (t) { var tr = SV.X.tracks; ctx.fillRect(v.sx(tr.x[t]), v.sy(tr.y[t]), Math.max(1.5, v.scale), Math.max(1.5, v.scale)); });
      }
      if (!any) {
        ctx.strokeStyle = color; ctx.lineWidth = 3;
        g.dirs.forEach(function (d) {
          ctx.beginPath();
          d.stops.forEach(function (h, i) { var p = obj(obj(SV.X.stop[h]).pos); if (i) ctx.lineTo(v.sx(p.x + 0.5), v.sy(p.y + 0.5)); else ctx.moveTo(v.sx(p.x + 0.5), v.sy(p.y + 0.5)); });
          ctx.stroke();
        });
      }
      ctx.font = "11px system-ui, sans-serif"; ctx.textBaseline = "middle"; ctx.textAlign = "left";
      Object.keys(stops).forEach(function (h) {
        var p = obj(obj(SV.X.stop[h]).pos), x = v.sx(p.x + 0.5), y = v.sy(p.y + 0.5);
        ctx.fillStyle = C.panel; ctx.strokeStyle = C.text; ctx.lineWidth = 1.6;
        ctx.beginPath(); ctx.arc(x, y, 4.5, 0, 7); ctx.fill(); ctx.stroke();
        var t = SV.shortStop(+h);
        ctx.lineWidth = 3; ctx.strokeStyle = C.panel; ctx.strokeText(t, x + 8, y); ctx.fillStyle = C.text; ctx.fillText(t, x + 8, y);
      });
      SV.drawConvoys(ctx, v, convoys, { colors: C });
    },
    hit: function (px, py, v) {
      for (var i = 0; i < convoys.length; i++) {
        var p = obj(convoys[i].pos);
        if (Math.abs(v.sx(p.x + 0.5) - px) < 10 && Math.abs(v.sy(p.y + 0.5) - py) < 9) return { tip: esc(str(convoys[i].name)) + "<br>" + stateBadge(convoys[i].state), href: "#convoy/" + convoys[i].id };
      }
      var x = Math.floor(v.wx(px)), y = Math.floor(v.wy(py)), sid = arr(SV.X.stopAt[x + "," + y]).filter(function (s) { return stops[s]; })[0];
      var t = v.scale >= 4 ? SV.tileTip(x, y) : "";
      if (sid) return { tip: "<b>" + esc(SV.shortStop(sid)) + "</b>" + t, href: "#stop/" + sid };
      return t ? { tip: t } : null;
    }
  });
  if (x0 <= x1) cv.fit(x0 - 3, y0 - 3, x1 + 4, y1 + 4);
}
function blineTrains(host, g) {
  SV.convoyTable(host, SV.blineConvoys(g), {});
}
function blineGame(host, g) {
  html(host, '<div class="lead">The game lines behind this board line: each is one schedule the trains run round, usually both directions. ' +
    "Diagnostics, couplings and the full schedule are on their pages.</div>");
  SV.table(host, [
    { key: "n", label: "Game line", clip: true, value: function (l) { return str(l.name); }, html: function (l) { return SV.lineLink(l.id); } },
    { key: "d", label: "Runs", wide: true, html: function (l) {
      var seen = [];
      g.dirs.forEach(function (d) { d.legs.forEach(function (leg) { if (leg.line === l) seen.push("→ " + esc(d.to) + ' <span class="dim">from ' + esc(SV.shortStop(leg.deps[0].halt)) + "</span>"); }); });
      return seen.join("<br>");
    } },
    { key: "c", label: "Trains", num: true, value: function (l) { return arr(l.convoy_ids).length; } },
    { key: "s", label: "State", html: function (l) { return stateBadge(l.state); } },
    { key: "p", label: "Profit", num: true, title: "Profit last month", value: function (l) { return SV.statAt(l, "profit", 1); }, html: function (l) { return signed(SV.statAt(l, "profit", 1), true); } }
  ], g.lines, { href: function (l) { return "#line/" + l.id; }, all: true, free: true });
}
function blineStats(host, g) {
  var w = el("div", "grid2");
  host.appendChild(w);
  monthChart(w, "Carried", sumSeries(g, "transported"));
  monthChart(w, "Capacity", sumSeries(g, "capacity"));
  monthChart(w, "Revenue", sumSeries(g, "revenue"), { money: true });
  monthChart(w, "Profit", sumSeries(g, "profit"), { money: true });
}
