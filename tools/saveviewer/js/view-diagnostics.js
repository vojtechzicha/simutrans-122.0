/* Simutrans save viewer: diagnostics, everything in the export that looks wrong, ranked.
   Each check gives issues { sev, cat, subject (html), detail (html), pos, sort, href }. */
"use strict";

SV.DIAG_CATS = [
  { id: "deadlock", label: "Possible deadlocks", d: "Stuck trains that each stand next to track another of them holds, in a circle" },
  { id: "stuck", label: "Stuck convoys", d: "Waiting for clearance or unable to start through a whole month (at two month turns), or without a route" },
  { id: "late", label: "Late trains", d: "Left their last timetabled stop 5 minutes or more after the slot" },
  { id: "coupling", label: "Coupling", d: "Missed couplings, and coupling points the trains never reach" },
  { id: "fleet", label: "Timetable vs. fleet", d: "Lines with fewer trains than their timetable needs for a round trip, or many more" },
  { id: "slots", label: "Timetable slots", d: "Timetabled stops of a line whose slots do not match, so trips wait or share a slot" },
  { id: "platform", label: "Platform clashes", d: "Two lines leaving the same numbered track within two minutes" },
  { id: "noplatform", label: "No platform set", d: "Line stops at a stop with numbered tracks without a track of their own" },
  { id: "crowded", label: "Crowded stops", d: "More passengers waiting than the stop holds, or many unhappy passengers last month" },
  { id: "loss", label: "Losing lines", d: "Lines that lost money last month" },
  { id: "idle", label: "Unused", d: "Lines without convoys and stops no line serves" },
  { id: "obsolete", label: "Obsolete vehicles", d: "Convoys with vehicles past their retirement date" }
];
SV.SEV_RANK = { critical: 0, serious: 1, warning: 2, info: 3 };

SV.diagnostics = function () {
  if (SV.diagCache) return SV.diagCache;
  var D = SV.D, X = SV.X, out = [];
  function add(sev, cat, subject, detail, pos, sort, href) {
    out.push({ sev: sev, cat: cat, subject: subject, detail: detail, pos: pos || null, sort: sort || 0, href: href || null });
  }
  var lineOf = function (c) { return has(c.line_id) ? X.line[c.line_id] : null; };

  /* ---- convoys */
  var stuck = {};
  arr(D.convoys).forEach(function (c) {
    var s = str(c.state), l = lineOf(c);
    var where = l ? " on " + SV.lineChip(l.id, { game: true }) : "";
    var rail = isRail(l);
    if (SV.convoyStuck(c)) {
      if (rail) stuck[c.id] = c;
      add(rail || s === "no_route" ? "critical" : "serious", "stuck", SV.convoyLink(c.id), stateBadge(s) + where + waitNote(c), c.pos, rail ? 0 : 1, "#convoy/" + c.id);
    }
    var dl = c.departure_delay;
    if (has(dl) && dl >= 5) add(dl >= 15 ? "serious" : "warning", "late", SV.convoyLink(c.id), fmtInt(dl) + " min late" + where, c.pos, -dl, "#convoy/" + c.id);
    if (c.running_late) add("warning", "coupling", SV.convoyLink(c.id), "missed its coupling, runs alone" + where, c.pos, 0, "#convoy/" + c.id);
    if (c.has_obsolete_vehicles) add("info", "obsolete", SV.convoyLink(c.id), "has obsolete vehicles" + where, c.pos, 0, "#convoy/" + c.id);
  });

  /* ---- wait-for circles among stuck trains: a stuck train waits for the trains holding track next to it */
  var tr = X.tracks;
  if (tr) {
    var waitsFor = {};
    Object.keys(stuck).forEach(function (id) {
      var c = stuck[id], p = obj(c.pos), set = {};
      if (typeof p.x !== "number") return;
      for (var dx = -2; dx <= 2; dx++) for (var dy = -2; dy <= 2; dy++) {
        arr(tr.at.get((p.x + dx) * 65536 + (p.y + dy))).forEach(function (t) {
          if (tr.res[t] && String(tr.res[t]) !== String(id)) set[tr.res[t]] = 1;
        });
      }
      waitsFor[id] = Object.keys(set);
    });
    var seen = {}, cycles = [];
    Object.keys(waitsFor).forEach(function (start) {
      /* depth first along stuck trains only */
      var path = [], onPath = {};
      (function dfs(u) {
        if (seen[start + ">" + u]) return;
        seen[start + ">" + u] = 1;
        path.push(u); onPath[u] = 1;
        arr(waitsFor[u]).forEach(function (w) {
          if (w === start && path.length > 1) {
            var key = path.slice().sort().join(",");
            if (!seen["cycle " + key]) { seen["cycle " + key] = 1; cycles.push(path.slice()); }
          } else if (stuck[w] && !onPath[w] && path.length < 6) dfs(w);
        });
        path.pop(); delete onPath[u];
      })(start);
    });
    /* one issue per group of trains caught in circles together */
    var comp = {};
    function find(a) { while (comp[a] !== undefined && comp[a] !== a) a = comp[a]; return a; }
    cycles.forEach(function (cy) { cy.forEach(function (id) { if (comp[id] === undefined) comp[id] = id; }); for (var i = 1; i < cy.length; i++) comp[find(cy[i])] = find(cy[0]); });
    var groups = {};
    Object.keys(comp).forEach(function (id) { (groups[find(id)] || (groups[find(id)] = [])).push(id); });
    Object.keys(groups).forEach(function (g) {
      var ids = groups[g], c0 = X.convoy[ids[0]];
      add("critical", "deadlock", ids.map(function (id) { return SV.convoyLink(id); }).join(", "),
        plural(ids.length, "train") + " standing a month or more, each next to track another of them holds", c0 && c0.pos, -ids.length, "#convoy/" + ids[0]);
    });
  }

  /* ---- lines */
  arr(D.lines).forEach(function (l) {
    var chip = SV.lineChip(l.id, { game: true }) + " " + esc(str(l.name));
    var nconv = arr(l.convoy_ids).length;
    if (!nconv) add("info", "idle", chip, "no convoys", null, 0, "#line/" + l.id);
    var p = SV.statAt(l, "profit", 1);
    if (nconv && p < 0) add("warning", "loss", chip, signed(p, true) + " last month, " + fmtInt(SV.statAt(l, "transported", 1)) + " carried", null, p, "#line/" + l.id);
    if (nconv && SV.hasCalendar() && SV.hasTimetable(l)) fleetCheck(l, chip, add);
  });
  X.couplings.forEach(function (c) {
    if (!c.shared.length) {
      add("serious", "coupling", SV.lineChip(c.joined.id, { game: true }) + " + " + (c.primary ? SV.lineChip(c.primary.id, { game: true }) : "?"),
        "set to couple at " + (has(c.halt) ? SV.shortStopLink(c.halt) : "a waypoint") + ", but the other line never stops there on the way to the same next stop",
        null, 0, "#line/" + c.joined.id);
    }
  });

  /* ---- stops and platforms */
  arr(D.stops).forEach(function (s) {
    var w = num(obj(s.waiting_total).passengers), cap = num(obj(s.capacity).passengers);
    if (cap > 0 && w > cap) add(w > cap * 1.5 ? "serious" : "warning", "crowded", SV.stopLink(s.id),
      fmtInt(w) + " passengers waiting, room for " + fmtInt(cap), s.pos, -w / cap, "#stop/" + s.id);
    var un = num(arr(obj(s.stats).unhappy)[1]);
    var dep = num(arr(obj(s.stats).departed)[1]);
    if (un >= 200 && un > dep * 0.2) add("warning", "crowded", SV.stopLink(s.id), fmtInt(un) + " unhappy passengers last month (" + fmtInt(dep) + " left)", s.pos, -un, "#stop/" + s.id);
    if (!arr(s.line_ids).length && !arr(s.convoy_ids).length && !arr(X.linesOfStop[s.id]).length) add("info", "idle", SV.stopLink(s.id), "no line or convoy serves it", s.pos, 0, "#stop/" + s.id);
    var numbered = arr(s.platforms).some(function (p) { return has(p.number) && p.kind === "track"; });
    if (numbered) {
      SV.entriesAt(s.id).forEach(function (x) {
        if (x.line.type === "rail" && !has(x.e.platform) && num(x.e.stop_type) !== 5 && arr(x.line.convoy_ids).length) {
          add("info", "noplatform", SV.lineChip(x.line.id, { game: true }) + " at " + SV.shortStopLink(s.id), "entry " + (x.idx + 1) + " has no track number", s.pos, 0, "#line/" + x.line.id + "/schedule");
        }
      });
    }
  });
  if (SV.hasCalendar()) platformClashes(add);

  out.sort(function (a, b) { return SV.SEV_RANK[a.sev] - SV.SEV_RANK[b.sev] || a.sort - b.sort; });
  var counts = { total: 0, critical: 0, serious: 0, warning: 0, info: 0, cat: {} };
  out.forEach(function (i) {
    counts[i.sev]++;
    if (i.sev !== "info") counts.total++;
    var c = counts.cat[i.cat] || (counts.cat[i.cat] = { n: 0, worst: "info" });
    c.n++;
    if (SV.SEV_RANK[i.sev] < SV.SEV_RANK[c.worst]) c.worst = i.sev;
  });
  return (SV.diagCache = { list: out, counts: counts });
};
/* trains on rails (not trams): what the deadlock, platform and fleet checks are about */
function isRail(l) { var t = l ? str(l.type) : ""; return t === "rail" || t === "narrowgauge" || t === "monorail" || t === "maglev"; }
function waitNote(c) {
  var w = SV.waitText ? SV.waitText(c, true) : "";
  return w ? ' <span class="dim">' + w + "</span>" : "";
}

/* a round trip from the first timetabled stop back to its next reachable slot there, against the trains */
function fleetCheck(l, chip, add) {
  var res = SV.lineTrips(l, 0, SV.DAY);
  if (!res.trips.length) return;
  var en = arr(obj(l.schedule).entries), t0 = res.t0, trip = res.trips[0];
  var last = trip.start, lastIdx = t0;
  for (var k = 1; k < en.length; k++) { var j = (t0 + k) % en.length; if (has(trip.times[j])) { last = trip.times[j]; lastIdx = j; } }
  var back = last + Math.max(1, Math.round(SV.driveMinutes(l, obj(en[lastIdx].pos), obj(en[t0].pos))));
  var next = SV.slotAtOrAfter(en[t0], back);
  if (!has(next)) return;
  var cycle = next - trip.start;
  var perDay = SV.slotsIn(en[t0], 0, SV.DAY).length;
  if (!perDay) return;
  var headway = SV.DAY / perDay;
  var need = Math.ceil(cycle / headway - 0.001);
  var have = arr(l.convoy_ids).length;
  /* coupled lines: the joined train of another line may stand in; only flag clear cases */
  if (have < need) add(!isRail(l) ? "info" : have < need * 0.75 ? "serious" : "warning", "fleet", chip, "round trip " + fmtDuration(cycle) + " at a train every " + fmtDuration(headway) +
    " needs " + need + " trains, has " + have + ": slots go unused", null, have - need, "#line/" + l.id + "/timetable");
  else if (have > need + 1 && have > need * 1.5) add("info", "fleet", chip, "round trip " + fmtDuration(cycle) + " at a train every " + fmtDuration(headway) +
    " needs " + need + " trains, has " + have + ": the rest wait for slots", null, need - have, "#line/" + l.id + "/timetable");
  /* two trips taking the same slot at a later timetabled stop: the slots there do not match */
  var taken = {}, clash = null, clashes = 0;
  res.trips.forEach(function (t) {
    for (var j = 0; j < en.length; j++) {
      if (j === t0 || num(en[j].departure_interval) <= 0 || !has(t.times[j])) continue;
      var key = j + "@" + t.times[j];
      if (taken[key]) {
        clashes++;
        if (!clash) clash = "trips leaving " + SV.shortStopLink(en[t0].halt_id) + " at " + fmtClock(taken[key]) + " and " + fmtClock(t.start) +
          " both reach the " + fmtClock(t.times[j]) + " slot at " + (has(en[j].halt_id) ? SV.shortStopLink(en[j].halt_id) : "entry " + (j + 1));
        return;
      }
      taken[key] = t.start;
    }
  });
  if (clash) add(isRail(l) ? "warning" : "info", "slots", chip, clash + (clashes > 1 ? ' <span class="dim">(' + clashes + " such trips a day)</span>" : ""), null, -clashes, "#line/" + l.id + "/timetable");
}

/* departures of different lines from one numbered track within two minutes (coupled partners excepted) */
function platformClashes(add) {
  var X = SV.X, byStopPlat = {};
  arr(SV.D.lines).forEach(function (l) {
    if (!arr(l.convoy_ids).length || !SV.hasTimetable(l) || !isRail(l)) return;
    arr(obj(l.schedule).entries).forEach(function (e, i) {
      var st = num(e.stop_type);
      if (!has(e.halt_id) || !has(e.platform) || st === 2 || st === 4 || st === 5) return;
      var k = e.halt_id + "|" + e.platform;
      (byStopPlat[k] || (byStopPlat[k] = [])).push({ l: l, i: i });
    });
  });
  var partners = {};
  X.couplings.forEach(function (c) { if (c.primary) { partners[c.primary.id + "/" + c.joined.id] = 1; partners[c.joined.id + "/" + c.primary.id] = 1; } });
  Object.keys(byStopPlat).forEach(function (k) {
    var list = byStopPlat[k];
    var ids = {};
    list.forEach(function (x) { ids[x.l.id] = 1; });
    if (Object.keys(ids).length < 2) return;
    var deps = [];
    list.forEach(function (x) {
      SV.entryTimes(x.l, x.i, 0, SV.DAY).forEach(function (t) { deps.push({ l: x.l, m: t.t }); });
    });
    deps.sort(function (a, b) { return a.m - b.m; });
    var found = 0, first = null;
    for (var i = 1; i < deps.length; i++) {
      var a = deps[i - 1], b = deps[i];
      if (a.l.id !== b.l.id && b.m - a.m <= 2 && !partners[a.l.id + "/" + b.l.id]) { found++; if (!first) first = [a, b]; }
    }
    if (found) {
      var parts = k.split("|"), sid = +parts[0];
      add("warning", "platform", SV.shortStopLink(sid) + " track " + esc(parts[1]),
        SV.lineChip(first[0].l.id, { game: true }) + " " + fmtClock(first[0].m) + " and " + SV.lineChip(first[1].l.id, { game: true }) + " " + fmtClock(first[1].m) +
        (found > 1 ? ' <span class="dim">and ' + (found - 1) + " more a day</span>" : ""), obj(X.stop[sid]).pos, -found, "#stop/" + sid + "/departures");
    }
  });
}

SV.VIEWS.diagnostics = function (host, sub) {
  var f = SV.filters.diag || (SV.filters.diag = { cat: "", sev: "", q: "", state: { sort: null, dir: 1 } });
  var dg = SV.diagnostics();
  html(host, "<h1>Diagnostics</h1>");
  html(host, '<div class="lead">What the export shows going wrong now: trains standing, late or uncoupled, timetables the fleet cannot run, ' +
    "tracks two lines want at once, crowded stops and lines losing money. Possible deadlocks come from the track each standing train holds " +
    "(the export has no routes), so treat them as leads.</div>");
  var g = el("div", "diaggroups");
  SV.DIAG_CATS.forEach(function (c) {
    var k = dg.counts.cat[c.id];
    if (!k) return;
    var a = el("a", "dg" + (f.cat === c.id ? " active" : ""));
    a.href = "javascript:void 0";
    a.innerHTML = '<div class="t"><span>' + esc(c.label) + "</span><b>" + fmtInt(k.n) + "</b></div>" + sevBadge(k.worst) + '<div class="d">' + esc(c.d) + "</div>";
    a.addEventListener("click", function () { f.cat = f.cat === c.id ? "" : c.id; SV.rerender(); });
    g.appendChild(a);
  });
  host.appendChild(g);
  if (!dg.list.length) { html(host, '<div class="empty">Nothing found.</div>'); return; }
  var rows = dg.list.filter(function (i) {
    if (f.cat && i.cat !== f.cat) return false;
    if (f.sev && SV.SEV_RANK[i.sev] > SV.SEV_RANK[f.sev]) return false;
    return matches((i.subject + " " + i.detail).replace(/<[^>]*>/g, " "), f.q);
  });
  var catLabel = {};
  SV.DIAG_CATS.forEach(function (c) { catLabel[c.id] = c.label; });
  SV.toolbar(host, [
    SV.textFilter(f.q, "Filter", function (v) { f.q = v; SV.rerender(); }),
    SV.select(f.cat, [{ value: "", label: "All kinds" }].concat(SV.DIAG_CATS.filter(function (c) { return dg.counts.cat[c.id]; }).map(function (c) { return { value: c.id, label: c.label }; })),
      function (v) { f.cat = v; SV.rerender(); }),
    SV.select(f.sev, [{ value: "", label: "Any severity" }, { value: "critical", label: "Critical" }, { value: "serious", label: "Serious and worse" },
      { value: "warning", label: "Warnings and worse" }], function (v) { f.sev = v; SV.rerender(); }),
    SV.countLabel(rows.length, dg.list.length, "issues")
  ]);
  SV.table(host, [
    { key: "sev", label: "Severity", value: function (i) { return SV.SEV_RANK[i.sev]; }, html: function (i) { return sevBadge(i.sev); } },
    { key: "cat", label: "Kind", value: function (i) { return catLabel[i.cat]; }, html: function (i) { return '<span class="dim">' + esc(catLabel[i.cat]) + "</span>"; } },
    { key: "s", label: "Where", clip: true, value: function (i) { return i.subject.replace(/<[^>]*>/g, ""); }, html: function (i) { return i.subject; } },
    { key: "d", label: "What", wide: true, html: function (i) { return i.detail; } },
    { key: "p", label: "Map", html: function (i) { return i.pos ? fmtPos(i.pos) : ""; } }
  ], rows, { state: f.state, rerender: SV.rerender, emptyText: "No issue matches this filter." });
};
