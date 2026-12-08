/* Simutrans save viewer: the lines list and a line's pages (overview with the route strip, timetable,
   graphic timetable, schedule, map, statistics, convoys). */
"use strict";

SV.lineHeadway = function (l) {
  var en = arr(obj(l.schedule).entries);
  for (var i = 0; i < en.length; i++) {
    var I = num(en[i].departure_interval);
    if (I > 0) {
      var n = SV.offsetsOf(en[i]).length;
      return I / n;
    }
  }
  return 0;
};
SV.lineDelay = function (l) {
  var s = 0, n = 0;
  arr(l.convoy_ids).forEach(function (id) { var c = SV.X.convoy[id]; if (c && has(c.departure_delay)) { s += c.departure_delay; n++; } });
  return n ? s / n : null;
};

/* the game's own lines: one schedule each, both directions; the Lines view's second mode */
SV.gameLinesList = function (host, f) {
  html(host, "<h1>Game lines</h1>");
  var all = arr(SV.D.lines);
  var rows = all.filter(function (l) {
    if (f.owner !== "" && String(num(l.owner_id, -1)) !== f.owner) return false;
    if (f.type !== "" && str(l.type, "other") !== f.type) return false;
    if (f.tt === "yes" && !SV.hasTimetable(l)) return false;
    if (f.tt === "no" && SV.hasTimetable(l)) return false;
    if (f.tt === "empty" && arr(l.convoy_ids).length) return false;
    if (f.tt === "coupled" && !SV.couplingPartnerNames(l)) return false;
    return matches(str(l.name) + " " + SV.X.chip[l.id] + " " + str(l.type), f.q);
  });
  var typeOpts = [{ value: "", label: "All types" }];
  Object.keys(SV.X.lineTypes).sort().forEach(function (t) { typeOpts.push({ value: t, label: titleOf(t) }); });
  SV.toolbar(host, [
    SV.select(f.mode, [{ value: "board", label: "Board lines" }, { value: "game", label: "Game lines" }], function (v) { f.mode = v; SV.rerender(); }),
    SV.textFilter(f.q, "Filter by number or name", function (v) { f.q = v; SV.rerender(); }),
    arr(SV.D.players).length > 1 ? SV.select(f.owner, SV.ownerOptions(), function (v) { f.owner = v; SV.rerender(); }) : null,
    SV.select(f.type, typeOpts, function (v) { f.type = v; SV.rerender(); }),
    SV.select(f.tt, [{ value: "", label: "All lines" }, { value: "yes", label: "With a timetable" }, { value: "no", label: "Without a timetable" },
      { value: "coupled", label: "Running coupled" }, { value: "empty", label: "Without convoys" }], function (v) { f.tt = v; SV.rerender(); }),
    SV.countLabel(rows.length, all.length, "lines")
  ]);
  SV.table(host, [
    { key: "chip", label: "Board line", value: function (l) { return SV.X.chip[l.id]; }, html: function (l) { return SV.lineChip(l.id); } },
    { key: "name", label: "Name", clip: true, value: function (l) { return str(l.name); }, html: function (l) { return '<a href="#line/' + l.id + '">' + esc(str(l.name, "Line " + l.id)) + "</a>"; } },
    { key: "type", label: "Type", value: function (l) { return str(l.type); }, html: function (l) { return typeBadge(l.type); } },
    { key: "cv", label: "Convoys", num: true, value: function (l) { return arr(l.convoy_ids).length; } },
    { key: "st", label: "Stops", num: true, value: SV.lineStopCount },
    { key: "hw", label: "Every", num: true, title: "Timetable: minutes between departures at the first timetabled stop",
      value: function (l) { return SV.lineHeadway(l) || null; }, html: function (l) { var h = SV.lineHeadway(l); return h ? fmtInt(h) + " min" : '<span class="faint">-</span>'; } },
    { key: "dl", label: "Delay", num: true, title: "Average delay of the line's convoys at their last timetabled stop",
      value: function (l) { var d = SV.lineDelay(l); return has(d) ? d : -1; },
      html: function (l) { var d = SV.lineDelay(l); return has(d) ? '<span class="' + (d >= 5 ? "warnc" : "dim") + '">' + d.toFixed(1) + "</span>" : '<span class="faint">-</span>'; } },
    { key: "tr", label: "Carried", num: true, title: "Carried last month", value: function (l) { return SV.statAt(l, "transported", 1); } , html: function (l) { return fmtInt(SV.statAt(l, "transported", 1)); } },
    { key: "pr", label: "Profit", num: true, title: "Profit last month", value: function (l) { return SV.statAt(l, "profit", 1); }, html: function (l) { return signed(SV.statAt(l, "profit", 1), true); } },
    { key: "sp", label: "12 months", html: function (l) { return sparkline(obj(l.stats).profit, { zero: true }); } },
    { key: "cpl", label: "Coupled with", clip: true, value: function (l) { return SV.couplingPartnerNames(l); },
      html: function (l) { var n = SV.couplingPartnerNames(l); return n ? esc(n) : '<span class="faint">-</span>'; } }
  ], rows, { state: f.state, rerender: SV.rerender, href: function (l) { return "#line/" + l.id; }, emptyText: "No lines match this filter." });
};

/* ----------------------------------------------------------- line detail */

SV.DETAILS.line = function (host, id, sub) {
  var l = SV.X.line[id];
  if (!l) { html(host, '<div class="empty">No line with id ' + esc(id) + " in this export.</div>"); return; }
  html(host, '<div class="crumbs"><a href="#lines">Lines</a> / ' + esc(titleOf(str(l.type))) + "</div>");
  html(host, '<div class="detail-head">' + SV.lineChip(l.id) + "<h1>" + esc(str(l.name, "Line " + l.id)) + "</h1>" + typeBadge(l.type) +
    '<span class="badge state" title="One schedule of the game; the board line is what the boards show">game line</span></div>');
  var tt = SV.hasCalendar() && SV.hasTimetable(l);
  var tab = sub || "overview";
  SV.tabs(host, "line/" + l.id, [
    { id: "", label: "Overview" },
    { id: "timetable", label: "Timetable", hidden: !tt },
    { id: "schedule", label: "Schedule", count: arr(obj(l.schedule).entries).length },
    { id: "map", label: "Map" },
    { id: "convoys", label: "Convoys", count: arr(l.convoy_ids).length },
    { id: "stats", label: "Statistics" }
  ], tab === "overview" ? "" : tab);
  ({ overview: lineOverview, timetable: lineTimetable, schedule: lineSchedule, map: lineMap, convoys: lineConvoys, stats: lineStats }[tab] || lineOverview)(host, l);
};

function lineOverview(host, l) {
  var catgs = arr(l.goods_categories).map(function (c) { return esc(SV.catgName(c)); }).join(", ");
  var hw = SV.lineHeadway(l), dl = SV.lineDelay(l);
  SV.statTiles(host, [
    { label: "Convoys", value: fmtInt(arr(l.convoy_ids).length), href: "#line/" + l.id + "/convoys" },
    { label: "Stops", value: fmtInt(SV.lineStopCount(l)), sub: fmtInt(arr(obj(l.schedule).entries).length) + " entries", href: "#line/" + l.id + "/schedule" },
    hw ? { label: "Timetable, every", value: fmtInt(hw) + " min", href: "#line/" + l.id + "/timetable" } : null,
    has(dl) ? { label: "Average delay", value: dl.toFixed(1) + " min" } : null,
    { label: "Carried last month", value: fmtInt(SV.statAt(l, "transported", 1)), sub: catgs },
    { label: "Profit last month", value: signed(SV.statAt(l, "profit", 1), true), href: "#line/" + l.id + "/stats" }
  ]);
  heading(host, "Route", '<span class="sub">trains placed between their last and next stop</span>');
  routeStrip(host, l);
  couplingCards(host, l);
  var cols = el("div", "cols");
  host.appendChild(cols);
  var a = el("div"), b = el("div");
  cols.appendChild(a); cols.appendChild(b);
  monthChart(a, "Carried per month", obj(l.stats).transported);
  monthChart(b, "Profit per month", obj(l.stats).profit, { money: true });
}

/* the schedule folded at the turn: out along the top, back along the bottom; trains between their stops */
function routeStrip(host, l) {
  var en = arr(obj(l.schedule).entries), stops = [];
  en.forEach(function (e, i) { if (SV.isStop(e)) stops.push(i); });
  if (stops.length < 2) { html(host, '<div class="empty">Fewer than two stops.</div>'); return; }
  /* the turn: the first stop whose stops before and after are the same stop */
  var turn = -1;
  for (var k = 1; k < stops.length - 1 && turn < 0; k++) if (en[stops[k - 1]].halt_id === en[stops[k + 1]].halt_id) turn = k;
  var out = turn > 0 ? stops.slice(0, turn + 1) : stops, back = turn > 0 ? stops.slice(turn) : [];
  var col = {}, W = 30 + out.length * 64, H = back.length ? 190 : 140, y1 = 100, y2 = 150;
  out.forEach(function (i, k) { col[i] = 30 + k * 64; });
  /* the way back placed under the same stop when it calls there */
  var lastX = col[out[out.length - 1]];
  back.forEach(function (i, k) {
    if (k === 0) { col[i + "b"] = col[out[out.length - 1]]; return; }
    var m = -1;
    for (var j = out.length - 1; j >= 0; j--) if (en[out[j]].halt_id === en[i].halt_id && col[out[j]] <= lastX) { m = out[j]; break; }
    col[i + "b"] = m >= 0 ? col[m] : Math.max(20, lastX - 32);
    lastX = col[i + "b"];
  });
  var color = SV.lineColor(l.id);
  var s = '<svg width="' + W + '" height="' + H + '" viewBox="0 0 ' + W + " " + H + '">';
  s += '<line x1="' + col[out[0]] + '" x2="' + col[out[out.length - 1]] + '" y1="' + y1 + '" y2="' + y1 + '" stroke="' + color + '" stroke-width="5" stroke-linecap="round"/>';
  if (back.length) {
    var bx = back.map(function (i) { return col[i + "b"]; });
    s += '<polyline points="' + col[out[out.length - 1]] + "," + y1 + " " + bx.map(function (x) { return x + "," + y2; }).join(" ") +
      '" fill="none" stroke="' + color + '" stroke-opacity=".55" stroke-width="5" stroke-linecap="round" stroke-linejoin="round"/>';
  }
  out.forEach(function (i) {
    var x = col[i], e = en[i];
    var term = num(e.stop_type) === 1 || i === out[0] || i === out[out.length - 1];
    s += '<a href="#stop/' + e.halt_id + '"><circle class="stn" cx="' + x + '" cy="' + y1 + '" r="' + (term ? 6 : 4.5) + '" stroke="' + color + '"/>' +
      '<text class="lbl" transform="translate(' + (x + 3) + "," + (y1 - 12) + ') rotate(-38)">' + esc(SV.shortStop(e.halt_id)) + "</text><title>" + esc(str(SV.X.stop[e.halt_id] && SV.X.stop[e.halt_id].name)) + "</title></a>";
  });
  back.forEach(function (i, k) {
    if (k === 0) return;
    var x = col[i + "b"], e = en[i];
    s += '<a href="#stop/' + e.halt_id + '"><circle class="stn" cx="' + x + '" cy="' + y2 + '" r="4" stroke="' + color + '" stroke-opacity=".7"/><title>' +
      esc(SV.shortStop(e.halt_id)) + "</title></a>";
  });
  /* trains: between the stop before their next entry and that entry */
  arr(l.convoy_ids).forEach(function (cid) {
    var c = SV.X.convoy[cid];
    if (!c || !has(c.schedule_entry) || c.coupling === "joined") return;
    var nxt = c.schedule_entry, ni = -1;
    for (var k = 0; k < en.length; k++) { var j = (nxt + k) % en.length; if (SV.isStop(en[j])) { ni = j; break; } }
    if (ni < 0) return;
    var pi = SV.prevStopIdx(en, ni);
    var pos = obj(c.pos), a = obj(en[pi >= 0 ? pi : ni].pos), b = obj(en[ni].pos);
    var da = Math.hypot(pos.x - a.x, pos.y - a.y), db = Math.hypot(pos.x - b.x, pos.y - b.y);
    var fr = da + db > 0 ? da / (da + db) : 0;
    var atStop = str(c.state) === "loading" || db < 2;
    var onBack = back.length && back.indexOf(ni) > 0;
    var xa = onBack ? col[(pi === back[0] ? pi : pi) + "b"] : col[pi], xb = onBack ? col[ni + "b"] : col[ni];
    if (!has(xa)) xa = onBack ? col[pi] : xb;
    if (!has(xa) || !has(xb)) return;
    var x = atStop ? xb : xa + (xb - xa) * fr, y = onBack ? y2 + 16 : y1 + 16;
    var lab = c.coupling === "primary" ? "2×" : "";
    var stuck = SV.convoyStuck(c);
    s += '<a class="trainmark" href="#convoy/' + c.id + '"><rect x="' + (x - 9) + '" y="' + (y - 7) + '" width="18" height="13" rx="3" fill="' +
      (stuck ? "var(--s-critical)" : c.waiting_for ? "var(--s-warning)" : color) + '"/>' + (lab ? '<text x="' + x + '" y="' + (y + 3) + '" text-anchor="middle">' + lab + "</text>" : "") +
      "<title>" + esc(str(c.name) + " · " + titleOf(str(c.state)) + (has(c.departure_delay) ? " · " + c.departure_delay + " min late" : "")) + "</title></a>";
  });
  s += "</svg>";
  html(host, '<div class="card strip">' + s + "</div>");
}

/* coupled running: one card per partner line, the same on both lines */
function couplingCards(host, l) {
  var mine = SV.X.couplings.filter(function (c) { return c.joined === l || c.primary === l; });
  if (!mine.length) return;
  heading(host, "Coupled running");
  var byOther = {}, order = [];
  mine.forEach(function (c) {
    var other = c.primary === l ? c.joined : c.primary, k = other ? String(other.id) : "missing";
    if (!byOther[k]) { byOther[k] = { other: other, list: [] }; order.push(k); }
    byOther[k].list.push(c);
  });
  var ourStops = SV.lineStopCount(l);
  var wrap = el("div", "grid2");
  host.appendChild(wrap);
  order.forEach(function (k) {
    var g = byOther[k], other = g.other, weP = g.list[0].primary === l;
    var otherTxt = other ? SV.lineChip(other.id) + " " + SV.lineLink(other.id) : '<span class="faint">a line missing from this export</span>';
    var ch = '<div class="card pair"><div class="pairhead">With ' + otherTxt + "</div>" + '<dl class="kv"><dt>Formation</dt><dd>' + (weP
      ? "our train in front, it drives the pair; theirs runs behind" : "our train runs behind theirs, which drives the pair") + "</dd>";
    var seats = function (line) {
      var caps = arr(line && line.convoy_ids).map(function (id) { return obj(SV.X.convoy[id]).total_capacity; }).filter(function (v) { return typeof v === "number"; });
      if (!caps.length) return "?";
      var lo = Math.min.apply(null, caps), hi = Math.max.apply(null, caps);
      return lo === hi ? fmtInt(lo) : fmtInt(lo) + "–" + fmtInt(hi);
    };
    if (other) ch += "<dt>Capacity together</dt><dd>" + (weP ? seats(l) + " + " + seats(other) : seats(other) + " + " + seats(l)) + "</dd>";
    var runs = g.list.filter(function (c) { return !SV.isFallback(c, g.list); });
    var key = weP ? "p" : "j";
    runs.forEach(function (c) {
      if (!c.shared.length) {
        ch += '<dt class="sep">Coupling</dt><dd class="bad sep">&#9888; set to couple at ' + (has(c.halt) ? SV.shortStopLink(c.halt) : "a waypoint") +
          ", but the trains never meet there on the way to the same next stop</dd>";
        return;
      }
      var sh = c.shared;
      var chain = sh.map(function (s, i) {
        var turns = i > 0 && i + 1 < sh.length && sh[i - 1].halt === sh[i + 1].halt;
        return SV.shortStopLink(s.halt) + (turns ? ' <span class="dim">(turns)</span>' : "");
      }).join(' <span class="faint">→</span> ');
      var ourE = arr(obj(l.schedule).entries), theirE = arr(obj(other && other.schedule).entries);
      ch += '<dt class="sep">Couples at</dt><dd class="sep">' + SV.shortStopLink(sh[0].halt) + ' <span class="dim">(our entry ' + (sh[0][key] + 1) +
        "; the first train waits up to " + c.maxWait + " min)</span></dd>" +
        "<dt>Timetables there</dt><dd>" + ttCompare(ourE[sh[0][key]], theirE[sh[0][weP ? "j" : "p"]]) + "</dd>" +
        "<dt>Together</dt><dd>" + chain + ' <span class="dim">(' + sh.length + " stops" + (ourStops ? ", " + Math.round(100 * distinct(c, key) / ourStops) + "% of ours" : "") + ")</span></dd>";
      /* coupling points a pair from here passes already coupled: used only when the trains come there apart */
      g.list.forEach(function (f2) {
        if (f2 === c || !f2.shared.length || SV.subsumedBy(f2, [c]) === null) return;
        ch += "<dt>Also couples at</dt><dd>" + SV.shortStopLink(f2.halt) + ' <span class="dim">(our entry ' + (f2.shared[0][key] + 1) +
          ", only when the trains arrive there apart; a pair from " + esc(SV.shortStop(sh[0].halt)) + " passes it coupled)</span><br>" +
          ttCompare(ourE[f2.shared[0][key]], theirE[f2.shared[0][weP ? "j" : "p"]]) + "</dd>";
      });
      if (c.split) {
        var ourNext = weP ? c.split.pNext : c.split.jNext, theirNext = weP ? c.split.jNext : c.split.pNext;
        ch += "<dt>Uncouples at</dt><dd>" + SV.shortStopLink(c.split.halt) + "; we go on to " + (has(ourNext) ? SV.shortStopLink(ourNext) : "the depot") +
          ", they go on to " + (has(theirNext) ? SV.shortStopLink(theirNext) : "the depot") + "</dd>";
      } else if (c.staysCoupled) ch += "<dt>Uncouples at</dt><dd>never, the two schedules stay together all the way round</dd>";
    });
    var pairs = arr(l.convoy_ids).map(function (id) { return SV.X.convoy[id]; })
      .filter(function (c) { return c && c.coupling && SV.X.convoy[c.coupled_with] && other && SV.X.convoy[c.coupled_with].line_id === other.id; });
    ch += '<dt class="sep">Coupled now</dt><dd class="sep">' + (pairs.length ? pairs.map(function (c) {
      return SV.convoyLink(c.id) + (c.coupling === "primary" ? " with " : " behind ") + SV.convoyLink(c.coupled_with);
    }).join("<br>") : '<span class="faint">no pair at the moment</span>') + "</dd></dl></div>";
    html(wrap, ch);
  });
}
function distinct(c, key) { var seen = {}, n = 0; c.shared.forEach(function (s) { if (!seen[s[key]]) { seen[s[key]] = 1; n++; } }); return n; }
/* both lines' departure rules at a coupling stop; different slots mean the trains will not always meet */
function ttCompare(ours, theirs) {
  var a = ttText(ours), b = ttText(theirs), h = "ours " + esc(a) + ' <span class="faint">/</span> theirs ' + esc(b);
  if (num(obj(ours).departure_interval) > 0 && num(obj(theirs).departure_interval) > 0) {
    h += a === b ? ' <span class="pos">(same slots)</span>' : ' <span class="warnc">(different: the trains will not always meet)</span>';
  }
  return h;
}
function ttText(e) {
  e = obj(e);
  if (num(e.departure_interval) > 0) return "every " + e.departure_interval + " min at +" + SV.offsetsOf(e).join(", +");
  return "no timetable";
}

/* ---------------------------------------------------------------- timetable */

function lineTimetable(host, l) {
  var f = SV.filters["tt" + l.id] || (SV.filters["tt" + l.id] = { from: null, hours: null });
  var hw = SV.lineHeadway(l);
  if (f.from === null) {
    var now = SV.nowMinute();
    f.hours = hw >= 60 ? 24 : hw >= 20 ? 8 : 4;
    f.from = f.hours >= 24 ? 0 : Math.max(0, Math.floor(now / 60) * 60 - 60);
  }
  var fromIn = el("input"); fromIn.type = "time"; fromIn.value = pad2(Math.floor(f.from / 60)) + ":" + pad2(f.from % 60);
  fromIn.addEventListener("change", function () { var p = fromIn.value.split(":"); f.from = (+p[0]) * 60 + (+p[1] || 0); SV.rerender(); });
  SV.toolbar(host, [el("span", "lbl", "Trips leaving"), fromIn, el("span", "lbl", "for"),
    SV.select(f.hours, [1, 2, 4, 6, 8, 12, 24].map(function (h) { return { value: h, label: h + (h === 1 ? " hour" : " hours") }; }), function (v) { f.hours = +v; SV.rerender(); }),
    SV.button("Now", function () { f.from = Math.max(0, Math.floor(SV.nowMinute() / 60) * 60 - 60); SV.rerender(); }),
    el("span", "count", "<b>bold</b>: timetable slot · plain: learned running time · <i>~ italic</i>: estimated")]);
  var en = arr(obj(l.schedule).entries);
  var res = SV.lineTrips(l, f.from, f.from + f.hours * 60);
  if (!res.trips.length) { html(host, '<div class="empty">No trip starts in this window.</div>'); return; }
  var t0 = res.t0, n = en.length, order = [];
  for (var k = 0; k < n; k++) order.push((t0 + k) % n);
  var nowM = SV.nowMinute();
  /* columns are trips; rows the stops from the first timetabled one round the schedule */
  var h = '<div class="twrap free"><table class="tt"><thead><tr><th class="stop">Stop</th><th>Track</th>';
  res.trips.forEach(function (t) { h += "<th>" + fmtClock(t.start, false) + "</th>"; });
  h += "</tr></thead><tbody>";
  order.forEach(function (i, k) {
    var e = en[i];
    if (!SV.isStop(e)) return;
    var nx = SV.nextStopIdx(en, i), pv = SV.prevStopIdx(en, i);
    var turn = nx >= 0 && pv >= 0 && en[nx].halt_id === en[pv].halt_id;
    h += '<tr class="' + (turn ? "turn" : "") + '"><th class="stop">' + stopTypeBadge(e.stop_type) + SV.shortStopLink(e.halt_id) + "</th><td>" +
      (has(e.platform) ? '<span class="plat">' + esc(e.platform) + "</span>" : "") + "</td>";
    res.trips.forEach(function (t) {
      var m = t.times[i], kd = t.kind[i];
      if (!has(m)) { h += '<td class="faint">·</td>'; return; }
      var near = Math.abs(((m % SV.DAY) + SV.DAY) % SV.DAY - nowM) < Math.max(3, SV.lineHeadway(l) / 2) && Math.floor(m / SV.DAY) === 0;
      h += '<td class="' + (kd === "slot" ? "slot" : kd === "estimated" ? "est" : "") + (near ? " now" : "") + '">' + (kd === "estimated" ? "~" : "") + fmtClock(m) + "</td>";
    });
    h += "</tr>";
  });
  h += "</tbody></table></div>";
  html(host, h);
  heading(host, "Graphic timetable", '<span class="sub">time across, stops down by distance; hover a trip</span>');
  graphicTimetable(host, l, res, f.from, f.from + f.hours * 60, order);
}

function graphicTimetable(host, l, res, from, to, order) {
  var en = arr(obj(l.schedule).entries), rows = [], dist = 0, last = null;
  order.forEach(function (i) {
    var e = en[i], p = obj(e.pos);
    if (last) dist += Math.max(Math.abs(p.x - last.x), Math.abs(p.y - last.y));
    last = p;
    if (SV.isStop(e)) rows.push({ i: i, d: dist, e: e });
  });
  if (rows.length < 2) return;
  /* a line that runs out and back: fold the way back onto the same axis, so trips go down and come up again */
  var turnAt = -1;
  for (var k = 1; k < rows.length - 1 && turnAt < 0; k++) if (rows[k - 1].e.halt_id === rows[k + 1].e.halt_id) turnAt = k;
  if (turnAt > 0) {
    var td = rows[turnAt].d;
    rows.forEach(function (r, k) { r.back = k > turnAt; if (r.back) r.d = Math.max(0, 2 * td - r.d); });
  }
  /* the trips run past the window: stretch it to the last time shown */
  var end = to;
  res.trips.forEach(function (t) { rows.forEach(function (r) { if (has(t.times[r.i])) end = Math.max(end, t.times[r.i]); }); });
  end = Math.min(end, from + 3 * SV.DAY);
  var L = 170, T = 24, pxMin = Math.max(1.2, Math.min(6, 1400 / Math.max(60, end - from))), W = L + (end - from) * pxMin + 20;
  var H = T + Math.min(760, Math.max(260, rows.filter(function (r) { return !r.back; }).length * 24)) + 10, total = 1;
  var ys = function (d) { return T + d / total * (H - T - 16); };
  var xs = function (m) { return L + (m - from) * pxMin; };
  var s = '<svg width="' + W + '" height="' + H + '">';
  var step = pxMin * 60 >= 90 ? 30 : 60;
  if (pxMin * 60 < 40) step = 120;
  for (var m = Math.ceil(from / step) * step; m <= end; m += step) {
    s += '<line class="hour" x1="' + xs(m) + '" x2="' + xs(m) + '" y1="' + (T - 6) + '" y2="' + H + '"/><text class="hourlbl" x="' + (xs(m) + 3) + '" y="' + (T - 10) + '">' + fmtClock(m, false) + "</text>";
  }
  var lastY = -99;
  var total = 0;
  rows.forEach(function (r) { total = Math.max(total, r.d); });
  total = total || 1;
  rows.forEach(function (r) {
    if (r.back) return;
    var y = ys(r.d);
    s += '<line class="stopline" x1="' + L + '" x2="' + W + '" y1="' + y + '" y2="' + y + '"/>';
    if (y - lastY >= 11) { s += '<text class="stoplbl" x="' + (L - 6) + '" y="' + (y + 3.5) + '" text-anchor="end">' + esc(SV.shortStop(r.e.halt_id).slice(0, 26)) + "</text>"; lastY = y; }
  });
  var nowM = SV.nowMinute();
  if (nowM >= from && nowM <= end) s += '<line class="nowline" x1="' + xs(nowM) + '" x2="' + xs(nowM) + '" y1="' + (T - 6) + '" y2="' + H + '"><title>now</title></line>';
  var color = SV.lineColor(l.id);
  res.trips.forEach(function (t) {
    var pts = [];
    rows.forEach(function (r) { if (has(t.times[r.i])) pts.push(xs(t.times[r.i]).toFixed(1) + "," + ys(r.d).toFixed(1)); });
    if (pts.length > 1) s += '<polyline class="trip" stroke="' + color + '" points="' + pts.join(" ") + '"><title>Trip leaving at ' + fmtClock(t.start, false) + "</title></polyline>";
  });
  s += "</svg>";
  html(host, '<div class="gt">' + s + "</div>");
}

/* ----------------------------------------------------------------- schedule */

SV.scheduleList = function (host, sched, opt) {
  opt = opt || {};
  var en = arr(obj(sched).entries), l = opt.line;
  if (!en.length) { html(host, '<div class="empty">This schedule has no entries.</div>'); return; }
  var h = '<div class="card"><ol class="sched">';
  var here = {};
  arr(opt.convoys).forEach(function (c) { if (has(c.schedule_entry)) (here[c.schedule_entry] || (here[c.schedule_entry] = [])).push(c); });
  en.forEach(function (e, i) {
    e = obj(e);
    var mark = opt.marks ? opt.marks[i] : null;
    var cls = (SV.isStop(e) ? "" : "wp ") + (mark && mark.shared ? "shared" : "");
    h += '<li class="' + cls + '"><span class="n">' + (i + 1) + "</span><div>" + stopTypeBadge(e.stop_type);
    if (e.depot) h += "Depot " + fmtPos(e.pos);
    else if (!SV.isStop(e)) h += "Waypoint " + fmtPos(e.pos);
    else h += SV.shortStopLink(e.halt_id) + (has(e.platform) ? ' <span class="plat" title="Track or stand">' + esc(e.platform) + "</span>" : "");
    var opts = [];
    if (num(e.minimum_loading) > 0) opts.push("load to " + num(e.minimum_loading) + "%");
    if (num(e.waiting_time_minutes) > 0) opts.push("waits up to " + num(e.waiting_time_minutes) + " min");
    else if (num(e.waiting_time) > 0) opts.push("waits 1/" + Math.pow(2, 16 - num(e.waiting_time)) + " month");
    if (num(e.departure_interval) > 0 && has(e.departure_window)) opts.push("leaves up to " + num(e.departure_window) + " min late");
    var b = obj(e.board), parts = [];
    if (b.line_mode === "none") parts.push("no line number");
    else if (b.line_mode === "auto") parts.push("line auto");
    else if (b.line_mode === "text") parts.push("line " + b.line);
    if (b.destination_mode === "auto") parts.push("destination auto");
    else if (b.destination_mode === "text") parts.push("to " + b.destination);
    if (parts.length) opts.push("board: " + parts.join(", "));
    if (opts.length) h += '<div class="opts">' + esc(opts.join(" · ")) + "</div>";
    if (mark && mark.notes.length) h += mark.notes.map(function (n) { return '<div class="cpl ' + n.cls + '">' + n.html + "</div>"; }).join("");
    else if (!opt.marks && has(e.couple_line_id)) h += '<div class="cpl">couples with ' + SV.lineChip(e.couple_line_id) + ", waits up to " + num(e.couple_max_wait) + " min</div>";
    if (here[i]) h += '<div class="opts">' + here[i].map(function (c) { return "&#9654; " + SV.convoyLink(c.id) + " " + stateBadge(c.state); }).join("<br>") + "</div>";
    h += "</div>";
    var pat = l && SV.hasCalendar() ? SV.patternText(l, i) : (num(e.departure_interval) > 0 ? ttText(e) : "");
    h += '<div class="pat">' + (num(e.departure_interval) > 0 ? "<b>" + esc(pat) + "</b>" : esc(pat)) + "</div></li>";
  });
  h += "</ol></div>";
  var flags = [];
  if (obj(sched).no_standing) flags.push("no standing passengers");
  else if (obj(sched).no_overcrowding) flags.push("no overcrowded passengers");
  if (flags.length) h += '<div class="dim" style="margin-top:4px">' + esc(flags.join(", ")) + "</div>";
  html(host, h);
};
function couplingMarks(l, couplings) {
  var entries = arr(obj(l.schedule).entries), marks = {};
  function at(i) { return marks[i] || (marks[i] = { shared: false, notes: [] }); }
  couplings.forEach(function (c) {
    var weP = c.primary && c.primary.id === l.id, key = weP ? "p" : "j", other = weP ? c.joined : c.primary;
    var otherTxt = other ? SV.lineChip(other.id) : "a missing line";
    if (!c.shared.length) {
      if (!weP) at(c.jEntry).notes.push({ cls: "bad", html: "&#9888; set to couple with " + otherTxt + ", but that line never stops here on the way to the same next stop" });
      return;
    }
    for (var s = 0; s < c.shared.length; s++) {
      at(c.shared[s][key]).shared = true;
      if (s + 1 < c.shared.length) for (var i = (c.shared[s][key] + 1) % entries.length; i !== c.shared[s + 1][key]; i = (i + 1) % entries.length) at(i).shared = true;
    }
    if (SV.isFallback(c, couplings)) { at(c.shared[0][key]).notes.push({ cls: "", html: "&#9901; also couples with " + otherTxt + " when the trains arrive separately" }); return; }
    at(c.shared[0][key]).notes.push({ cls: "start", html: "&#9901; " + (weP ? otherTxt + " joins behind us here" : "we join " + otherTxt + " here, behind its train") +
      ", the first train waits up to " + c.maxWait + " min" });
    if (c.split) {
      var ourNext = weP ? c.split.pNext : c.split.jNext, theirNext = weP ? c.split.jNext : c.split.pNext;
      at(c.split[key]).notes.push({ cls: "end", html: "&#9986; uncouples from " + otherTxt + ": we go on to " + (has(ourNext) ? SV.shortStopLink(ourNext) : "the depot") +
        ", it goes on to " + (has(theirNext) ? SV.shortStopLink(theirNext) : "the depot") });
    }
  });
  return marks;
}
function lineSchedule(host, l) {
  var mine = SV.X.couplings.filter(function (c) { return c.joined === l || c.primary === l; });
  html(host, '<div class="lead">' + (SV.hasCalendar() ? "On the right: departures at each stop (bold: the timetable's slots; the others timed from the last timetabled stop, ~ estimated). " : "") +
    (mine.length ? '<span class="legendbar"></span>runs coupled · &#9901; couples · &#9986; uncouples. ' : "") + "&#9654; marks where trains are heading.</div>");
  SV.scheduleList(host, l.schedule, { line: l, marks: mine.length ? couplingMarks(l, mine) : null,
    convoys: arr(l.convoy_ids).map(function (id) { return SV.X.convoy[id]; }).filter(Boolean) });
}

/* ---------------------------------------------------------------- convoys, stats */

function lineConvoys(host, l) {
  SV.convoyTable(host, arr(l.convoy_ids).map(function (id) { return SV.X.convoy[id]; }).filter(Boolean), { line: l });
}
function lineStats(host, l) {
  var g = el("div", "grid2");
  host.appendChild(g);
  var st = obj(l.stats);
  monthChart(g, "Carried", st.transported);
  monthChart(g, "Capacity", st.capacity);
  monthChart(g, "Revenue", st.revenue, { money: true });
  monthChart(g, "Operating cost", st.operations, { money: true });
  monthChart(g, "Profit", st.profit, { money: true });
  monthChart(g, "Distance", st.distance);
  heading(host, "Table");
  SV.monthTable(host, st, [
    { key: "capacity", label: "Capacity" }, { key: "transported", label: "Carried" }, { key: "revenue", label: "Revenue", money: true },
    { key: "operations", label: "Operating cost", money: true }, { key: "profit", label: "Profit", money: true, signed: true },
    { key: "convoys", label: "Convoys" }, { key: "distance", label: "Distance" }, { key: "maxspeed", label: "Max speed" }]);
}

/* ---------------------------------------------------------------------- map */

/* the line along its track: a breadth-first search over the track tiles between consecutive entries */
SV.trackPath = function (a, b, tram, limit) {
  var tr = SV.X.tracks;
  if (!tr) return null;
  /* trams and trains share the track way (track_wt); the other track kinds are ways of their own */
  var kind = tr.ways.map(function (w) { var k = obj(w).waytype; return k === "tram" ? "rail" : k; });
  var want = tram === 2 ? null : "rail";
  var ok = function (t) { return !want || kind[tr.way[t]] === want; };
  var start = arr(tr.at.get(a.x * 65536 + a.y)).filter(ok);
  if (!start.length) return null;
  var goal = b.x * 65536 + b.y, prev = new Map(), q = start.slice(), head = 0;
  start.forEach(function (t) { prev.set(t, -1); });
  var D4 = [[1, 0, -1, 4], [2, 1, 0, 8], [4, 0, 1, 1], [8, -1, 0, 2]];
  limit = limit || 60000;
  while (head < q.length && head < limit) {
    var t = q[head++];
    if (tr.x[t] * 65536 + tr.y[t] === goal) {
      var path = [];
      for (var u = t; u !== -1; u = prev.get(u)) path.push(u);
      return path.reverse();
    }
    var r = tr.ribi[t];
    for (var d = 0; d < 4; d++) {
      if (!(r & D4[d][0])) continue;
      var nb = tr.at.get((tr.x[t] + D4[d][1]) * 65536 + (tr.y[t] + D4[d][2]));
      if (!nb) continue;
      for (var j = 0; j < nb.length; j++) {
        var v = nb[j];
        if (prev.has(v) || !ok(v) || !(tr.ribi[v] & D4[d][3]) || Math.abs(tr.z[v] - tr.z[t]) > 2) continue;
        prev.set(v, t); q.push(v);
      }
    }
  }
  return null;
};
SV.lineTrackTiles = function (l) {
  if (l._tiles !== undefined) return l._tiles;
  var en = arr(obj(l.schedule).entries), tram = l.type === "tram" ? 1 : 0, set = {}, missing = 0;
  if (!SV.X.tracks || (l.type !== "rail" && l.type !== "tram")) return (l._tiles = null);
  for (var i = 0; i < en.length; i++) {
    var p = SV.trackPath(obj(en[i].pos), obj(en[(i + 1) % en.length].pos), tram);
    if (p) p.forEach(function (t) { set[t] = 1; }); else missing++;
  }
  l._tiles = { tiles: Object.keys(set).map(Number), missing: missing };
  return l._tiles;
};
function lineMap(host, l) {
  host.classList.add("fill");
  var box = el("div", "layoutbox tall");
  host.appendChild(box);
  var en = arr(obj(l.schedule).entries);
  var x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
  en.forEach(function (e) { var p = obj(e.pos); if (typeof p.x === "number") { x0 = Math.min(x0, p.x); y0 = Math.min(y0, p.y); x1 = Math.max(x1, p.x); y1 = Math.max(y1, p.y); } });
  if (x0 > x1) { box.remove(); html(host, '<div class="empty">No positions.</div>'); return; }
  var lt = SV.lineTrackTiles(l), hl = {}, color = SV.lineColor(l.id);
  if (lt) lt.tiles.forEach(function (t) { hl[t] = color; });
  var convoys = arr(l.convoy_ids).map(function (id) { return SV.X.convoy[id]; }).filter(Boolean);
  var cv = SV.canvasView(box, {
    maxScale: 60,
    paint: function (ctx, v) {
      var C = SV.trackColors();
      ctx.fillStyle = C.land; ctx.fillRect(0, 0, v.w, v.h);
      var bx0 = Math.floor(v.wx(0)) - 1, by0 = Math.floor(v.wy(0)) - 1, bx1 = Math.ceil(v.wx(v.w)) + 1, by1 = Math.ceil(v.wy(v.h)) + 1;
      if (SV.X.tracks && v.scale >= 0.5) {
        var tiles = SV.tilesInBox(bx0, by0, bx1, by1);
        SV.drawTracks(ctx, v, tiles, { colors: C, highlight: hl, detail: true, alpha: function (t) { return hl[t] ? 1 : 0.35; } });
        SV.drawSignals(ctx, v, bx0, by0, bx1, by1, { colors: C });
      } else if (lt) {
        ctx.fillStyle = color;
        lt.tiles.forEach(function (t) { var tr = SV.X.tracks; ctx.fillRect(v.sx(tr.x[t]), v.sy(tr.y[t]), Math.max(1.5, v.scale), Math.max(1.5, v.scale)); });
      }
      if (!lt || lt.missing) {
        ctx.strokeStyle = color; ctx.lineWidth = 2; ctx.setLineDash(lt ? [5, 4] : []);
        ctx.beginPath();
        en.forEach(function (e, i) { var p = obj(e.pos); if (i) ctx.lineTo(v.sx(p.x + 0.5), v.sy(p.y + 0.5)); else ctx.moveTo(v.sx(p.x + 0.5), v.sy(p.y + 0.5)); });
        ctx.stroke(); ctx.setLineDash([]);
      }
      /* stops */
      ctx.font = "11px system-ui, sans-serif"; ctx.textBaseline = "middle";
      var seen = {};
      en.forEach(function (e) {
        if (!SV.isStop(e) || seen[e.halt_id]) return;
        seen[e.halt_id] = 1;
        var p = obj(e.pos), x = v.sx(p.x + 0.5), y = v.sy(p.y + 0.5);
        ctx.fillStyle = C.panel; ctx.strokeStyle = C.text; ctx.lineWidth = 1.6;
        ctx.beginPath(); ctx.arc(x, y, 4.5, 0, 7); ctx.fill(); ctx.stroke();
        ctx.lineWidth = 3; ctx.strokeStyle = C.panel; ctx.fillStyle = C.text; ctx.textAlign = "left";
        var t = SV.shortStop(e.halt_id);
        ctx.strokeText(t, x + 8, y); ctx.fillText(t, x + 8, y);
      });
      SV.drawConvoys(ctx, v, convoys, { colors: C });
    },
    hit: function (px, py, v) {
      var x = Math.floor(v.wx(px)), y = Math.floor(v.wy(py));
      for (var i = 0; i < convoys.length; i++) {
        var p = obj(convoys[i].pos);
        if (Math.abs(v.sx(p.x + 0.5) - px) < 10 && Math.abs(v.sy(p.y + 0.5) - py) < 9) return { tip: esc(str(convoys[i].name)) + "<br>" + stateBadge(convoys[i].state), href: "#convoy/" + convoys[i].id };
      }
      var sid = arr(SV.X.stopAt[x + "," + y])[0];
      var t = v.scale >= 4 ? SV.tileTip(x, y) : "";
      if (sid) return { tip: "<b>" + esc(SV.shortStop(sid)) + "</b>" + t, href: "#stop/" + sid };
      return t ? { tip: t } : null;
    }
  });
  cv.fit(x0 - 3, y0 - 3, x1 + 4, y1 + 4);
  html(host, '<div class="note" style="margin-top:6px">' + (lt ? "The line follows the shortest track between its schedule entries" +
    (lt.missing ? "; " + lt.missing + " stretches found no track and are drawn straight (dashed)" : "") + "." : "Straight lines between the schedule entries.") +
    " Wheel to zoom, drag to move; signals show from close up.</div>");
}
