/* Simutrans save viewer: board lines, the lines as the departure boards show them. A board line is the line number a
   board shows (board.number of the schedule entries: the [XX] of the name, a licence number's last digits, a category
   number, or the schedule's board text) for one kind of vehicle; game lines with the same number that share a stop
   are one board line. It runs in directions, one per destination the boards show (board.to). A direction's stops are
   the stops its trains leave from towards that destination, then the destination itself.
   The game lines stay in Diagnostics and behind each board line. */
"use strict";

SV.TRAIN_TYPES = { rail: 1, narrowgauge: 1, monorail: 1, maglev: 1 };

/* the board texts of a departure from entry i of line l: from the export, or worked out as the board does */
SV.boardOf = function (l, i) {
  var e = obj(arr(obj(l.schedule).entries)[i]), b = obj(e.board);
  if (has(b.departs)) return b.departs ? { number: str(b.number), to: str(b.to), toHalt: num(b.to_halt_id) || null, via: str(b.via), category: str(b.category) } : null;
  /* an older export: boarding stops, the viewer's destination */
  var st = num(e.stop_type);
  if (!SV.isStop(e) || st === 2 || st === 4 || st === 5) return null;
  var d = SV.destinationOf(l, i);
  if (!d.text) return null;
  return { number: str(b.line_shown, SV.X.chip[l.id]), to: d.text, toHalt: d.id, via: "", category: "" };
};

SV.buildBoardLines = function () {
  var X = SV.X, groups = {}, parent = {};
  function find(a) { while (parent[a] !== a) a = parent[a] = parent[parent[a]]; return a; }
  /* per game line: its departures and its main number (the one most of them show; Ex1/R62 counts as Ex1) */
  arr(SV.D.lines).forEach(function (l) {
    var en = arr(obj(l.schedule).entries), deps = [], count = {};
    en.forEach(function (e, i) {
      var b = SV.boardOf(l, i);
      if (!b) return;
      deps.push({ idx: i, halt: e.halt_id, b: b });
      var n = b.number.split("/")[0] && /^[A-Za-z]/.test(b.number) ? b.number.split("/")[0] : b.number;
      count[n] = (count[n] || 0) + 1;
    });
    var main = Object.keys(count).sort(function (a, b) { return count[b] - count[a]; })[0];
    if (!has(main) || main === "") main = "";
    l._deps = deps;
    l._number = main;
    var kind = str(l.board_kind, SV.TRAIN_TYPES[l.type] ? "trains" : "others");
    l._bkey = kind + "|" + str(l.type, "other") + "|" + (main || "#" + l.id);
    parent[l.id] = l.id;
  });
  /* the same number and kind: one board line where the game lines share a stop */
  var byStop = {};
  arr(SV.D.lines).forEach(function (l) {
    l._deps.forEach(function (d) {
      var k = l._bkey + "@" + d.halt;
      if (byStop[k] === undefined) byStop[k] = l.id;
      else parent[find(l.id)] = find(byStop[k]);
    });
  });
  arr(SV.D.lines).forEach(function (l) {
    var root = find(l.id), k = l._bkey + "~" + root;
    var g = groups[k] || (groups[k] = { lines: [], number: l._number, type: str(l.type, "other"), kind: l._bkey.split("|")[0] });
    g.lines.push(l);
  });
  /* keys for the address: the number, made unique */
  var list = [], used = {};
  Object.keys(groups).forEach(function (k) {
    var g = groups[k];
    g.lines.sort(function (a, b) { return b._deps.length - a._deps.length || a.id - b.id; });
    var base = ((g.number || "line" + g.lines[0].id) + "-" + g.type).replace(/[^A-Za-z0-9_.-]+/g, "_"), key = base, n = 2;
    while (used[key]) key = base + "-" + n++;
    used[key] = 1;
    g.key = key;
    g.id = g.lines[0].id;
    g.dirs = buildDirections(g);
    list.push(g);
  });
  var TYPE_ORDER = ["rail", "narrowgauge", "monorail", "maglev", "tram", "road", "ship", "air", "other"];
  list.sort(function (a, b) {
    return TYPE_ORDER.indexOf(a.type) - TYPE_ORDER.indexOf(b.type) ||
      String(a.number).localeCompare(String(b.number), undefined, { numeric: true }) || a.id - b.id;
  });
  X.blines = list;
  X.bline = {};
  X.blineOf = {};
  list.forEach(function (g) { X.bline[g.key] = g; g.lines.forEach(function (l) { X.blineOf[l.id] = g; }); });
};

/* legs: the runs of consecutive departures of a game line towards one destination, in schedule order; a direction
   collects the legs to its destination and orders their stops into one list */
function buildDirections(g) {
  var dirs = {}, order = [];
  g.lines.forEach(function (l) {
    var deps = l._deps;
    if (!deps.length) return;
    /* start where the destination changes, so no leg is cut by the end of the schedule */
    var start = 0;
    var dkey = function (d) { return d.b.toHalt ? "h" + d.b.toHalt : "t" + d.b.to; };
    /* a circular line: its boards name the stop before it comes round again, a different one at every stop; one
       direction round the circle instead */
    var distinct = {};
    deps.forEach(function (d) { distinct[dkey(d)] = 1; });
    if (Object.keys(distinct).length >= 6 && Object.keys(distinct).length * 2 > deps.length) {
      var ck = "c" + l.id, cname = "circular from " + SV.shortStop(deps[0].halt);
      deps.forEach(function (d) { d.b = { number: d.b.number, to: cname, toHalt: null, via: d.b.via, category: d.b.category, circ: ck }; });
      dkey = function (d) { return d.b.circ || (d.b.toHalt ? "h" + d.b.toHalt : "t" + d.b.to); };
    }
    for (var k = 0; k < deps.length; k++) {
      var prev = deps[(k - 1 + deps.length) % deps.length];
      if (dkey(prev) !== dkey(deps[k])) { start = k; break; }
    }
    var leg = null;
    for (var m = 0; m < deps.length; m++) {
      var d = deps[(start + m) % deps.length];
      /* one destination: the same stop (the boards leave its town out at stops in that town, so the text varies) */
      var dk = dkey(d);
      if (!leg || leg.key !== dk) {
        leg = { line: l, key: dk, to: d.b.to, toHalt: d.b.toHalt, deps: [] };
        var dir = dirs[dk] || (dirs[dk] = { to: d.b.to, toHalt: d.b.toHalt, legs: [], key: dk });
        if (d.b.to.length > dir.to.length) dir.to = d.b.to;   /* the fullest name, with its town */
        if (order.indexOf(dk) < 0) order.push(dk);
        dir.legs.push(leg);
      }
      if (d.b.to.length > dirs[dk].to.length) dirs[dk].to = d.b.to;
      leg.deps.push(d);
    }
  });
  return order.map(function (k) {
    var dir = dirs[k];
    /* stops: the longest leg, the others' stops slotted in after the last stop they share with it */
    var legs = dir.legs.slice().sort(function (a, b) { return b.deps.length - a.deps.length; });
    var stops = legs[0].deps.map(function (d) { return d.halt; });
    legs.slice(1).forEach(function (lg) {
      var at = -1;
      lg.deps.forEach(function (d) {
        var p = stops.indexOf(d.halt);
        if (p >= 0) at = p;
        else { stops.splice(at + 1, 0, d.halt); at++; }
      });
    });
    if (dir.toHalt && stops[stops.length - 1] !== dir.toHalt) stops.push(dir.toHalt);
    dir.stops = stops;
    return dir;
  });
}

/* ---------------------------------------------------------------- names */

SV.blineChip = function (g, opt) {
  if (!g) return '<span class="faint">?</span>';
  var t = g.number || SV.X.chip[g.id] || "?";
  var c = palette(hashStr(g.type + ":" + t));
  var inner = '<span class="chip" style="--c:' + c + ";color:" + chipInk(c) + '" title="' + esc(SV.blineTitle(g)) + '">' + esc(t) + "</span>";
  return opt && opt.nolink ? inner : '<a class="chiplink" href="#bline/' + encodeURIComponent(g.key) + '">' + inner + "</a>";
};
SV.blineColor = function (g) { return palette(hashStr(g.type + ":" + (g.number || SV.X.chip[g.id] || "?"))); };
SV.blineTitle = function (g) {
  return (g.number || str(g.lines[0].name)) + ": " + g.dirs.map(function (d) { return d.to; }).join(" / ");
};
SV.blineLink = function (g) {
  return '<a href="#bline/' + encodeURIComponent(g.key) + '">' + esc(g.dirs.map(function (d) { return d.to; }).join(" ↔ ") || str(g.lines[0].name)) + "</a>";
};
SV.blineConvoys = function (g) {
  var out = [];
  g.lines.forEach(function (l) { arr(l.convoy_ids).forEach(function (id) { if (SV.X.convoy[id]) out.push(SV.X.convoy[id]); }); });
  return out;
};
SV.blineStat = function (g, key, i) { return g.lines.reduce(function (a, l) { return a + SV.statAt(l, key, i); }, 0); };
SV.blineHeadway = function (g) {
  var best = 0;
  g.lines.forEach(function (l) { var h = SV.lineHeadway(l); if (h && (!best || h < best)) best = h; });
  return best;
};

/* ----------------------------------------------------- times of a direction */

/* the departures of a leg's trips leaving its first stop in [from, to): for each, the time at every departure of the
   leg, timed like the boards (slots, or the anchor's slots plus the running time; a timetabled stop on the way takes
   the first slot the trip reaches) */
SV.legTrips = function (leg, from, to) {
  var l = leg.line, en = arr(obj(l.schedule).entries), first = leg.deps[0].idx;
  return SV.entryTimes(l, first, from, to).map(function (t0) {
    var times = {}, kinds = {}, prevT = t0.t, prevPos = obj(en[first].pos), seen = {};
    times[first] = t0.t; kinds[first] = t0.kind; seen[first] = t0.t;
    var e0 = obj(en[first]), base = e0.run_time ? { anchor: e0.run_time.anchor, at: t0.t - num(e0.run_time.minutes) } : { anchor: first, at: t0.t };
    /* every entry from the first departure to the last of the leg, waypoints included for the anchors */
    var lastIdx = leg.deps[leg.deps.length - 1].idx, n = en.length;
    for (var k = 1; k < n; k++) {
      var j = (first + k) % n, e = obj(en[j]), t = null, kind = null;
      if (num(e.departure_interval) > 0) {
        t = SV.slotAtOrAfter(e, prevT + Math.max(1, Math.round(SV.driveMinutes(l, prevPos, obj(e.pos)))));
        kind = "slot";
        base = { anchor: j, at: t };
      } else if (e.run_time) {
        if (e.run_time.anchor === base.anchor) { t = base.at + num(e.run_time.minutes); kind = e.run_time.learned ? "learned" : "estimated"; }
        else if (has(seen[e.run_time.anchor])) { t = seen[e.run_time.anchor] + num(e.run_time.minutes); kind = e.run_time.learned ? "learned" : "estimated"; }
      }
      if (has(t)) { times[j] = t; kinds[j] = kind; seen[j] = t; prevT = t; prevPos = obj(e.pos); }
      if (j === lastIdx) {
        /* and the arrival at the destination: the next stop after the leg */
        var nx = SV.nextStopIdx(en, j);
        if (nx >= 0) {
          var ex = obj(en[nx]), ta = null;
          if (ex.run_time && ex.run_time.anchor === base.anchor) ta = base.at + num(ex.run_time.minutes) - 1;
          else if (ex.run_time && has(seen[ex.run_time.anchor])) ta = seen[ex.run_time.anchor] + num(ex.run_time.minutes) - 1;
          else ta = prevT + Math.max(1, Math.round(SV.driveMinutes(l, prevPos, obj(ex.pos))));
          times.arr = ta; times.arrHalt = ex.halt_id;
        }
        break;
      }
    }
    return { line: l, leg: leg, start: t0.t, times: times, kinds: kinds };
  });
};
SV.dirTrips = function (dir, from, to) {
  var out = [];
  dir.legs.forEach(function (leg) { SV.legTrips(leg, from, to).forEach(function (t) { out.push(t); }); });
  /* in the order they pass the first stop every run of the direction calls at (runs from different ends join there) */
  var ref = null;
  for (var i = 0; i < dir.stops.length && ref === null; i++) {
    var h = dir.stops[i];
    if (dir.legs.every(function (leg) { return leg.deps.some(function (d) { return d.halt === h; }); })) ref = h;
  }
  var at = function (t) {
    if (ref === null) return t.start;
    for (var k = 0; k < t.leg.deps.length; k++) if (t.leg.deps[k].halt === ref && has(t.times[t.leg.deps[k].idx])) return t.times[t.leg.deps[k].idx];
    return t.start;
  };
  out.forEach(function (t) { t.order = at(t); });
  return out.sort(function (a, b) { return a.order - b.order || a.start - b.start; });
};
