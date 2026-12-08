/* Simutrans save viewer: indexes over the export, built once when a file opens.
   Every section and field is optional: an older export, or sample.json, opens with less. */
"use strict";

SV.buildIndex = function () {
  var D = SV.D, X = {
    line: {}, stop: {}, convoy: {}, player: {}, goods: {}, region: {}, catg: {},
    lineTypes: {}, stopTypes: {}, stopAt: {}, stopTile: {}, linesOfStop: {}, chip: {}, cityOfRegion: {}
  };
  SV.X = X;
  arr(D.goods).forEach(function (g) {
    X.goods[g.index] = g;
    if (!X.catg[num(g.catg_index, -1)]) X.catg[num(g.catg_index, -1)] = g;
  });
  arr(D.players).forEach(function (p) { X.player[p.id] = p; });
  arr(D.regions).forEach(function (r) { X.region[r.id] = r; });
  arr(D.stops).forEach(function (s) {
    X.stop[s.id] = s;
    arr(s.station_types).forEach(function (t) { X.stopTypes[t] = 1; });
    arr(s.tiles).forEach(function (t) {
      X.stopTile[t.x + "," + t.y + "," + t.z] = s.id;
      var k = t.x + "," + t.y;
      (X.stopAt[k] || (X.stopAt[k] = [])).push(s.id);
    });
  });
  arr(D.convoys).forEach(function (c) { X.convoy[c.id] = c; });
  arr(D.lines).forEach(function (l) {
    X.line[l.id] = l;
    X.lineTypes[str(l.type, "other")] = 1;
    X.chip[l.id] = lineChipText(l);
    arr(obj(l.schedule).entries).forEach(function (e) {
      if (has(e.halt_id)) {
        var a = X.linesOfStop[e.halt_id] || (X.linesOfStop[e.halt_id] = []);
        if (a.indexOf(l.id) < 0) a.push(l.id);
      }
    });
  });
  arr(D.cities).forEach(function (c, i) {
    c._i = i;
    if (num(c.region_id)) (X.cityOfRegion[c.region_id] || (X.cityOfRegion[c.region_id] = [])).push(c);
  });
  X.couplings = SV.computeCouplings();
  SV.buildBoardLines();
  SV.decodeTracks();
};

/* ---------------------------------------------------------------- names */

SV.playerName = function (id) {
  if (!has(id)) return "-";
  var p = SV.X.player[id];
  return p ? str(p.name, "Player " + id) : "Player " + id;
};
/* stop names in this pakset carry line lists: "Zábřeh na Moravě [M1,...] <001,...> / Zábřeh, žel.st." */
SV.shortStop = function (id) {
  var n = str(obj(SV.X.stop[id]).name, "Stop " + id);
  var cut = n.search(/\s[\[(<]/);
  return cut > 0 ? n.slice(0, cut) : n;
};
/* the line number shown on chips: the board's line text, else the first word of the name */
function lineChipText(l) {
  var e = arr(obj(l.schedule).entries);
  for (var i = 0; i < e.length; i++) {
    var b = obj(e[i].board);
    if (str(b.line_shown)) return b.line_shown;
  }
  var n = str(l.name, "Line " + l.id).trim();
  var w = n.split(/\s+/)[0];
  return w.length > 10 ? w.slice(0, 10) + "…" : w;
}
/* a game line's chip: its board line (number and colour as the boards show them, linking to the board line);
   opt.game: the game line's own chip, linking to the game line (diagnostics) */
SV.lineChip = function (id, opt) {
  var l = SV.X.line[id];
  if (!l) return '<span class="faint">?</span>';
  var g = SV.X.blineOf && SV.X.blineOf[id];
  if (g && g.dirs.length && !(opt && opt.game)) return SV.blineChip(g, opt);
  var t = SV.X.chip[id] || "?";
  var c = SV.lineColor(id);
  var inner = '<span class="chip" style="--c:' + c + ";color:" + chipInk(c) + '" title="' + esc(str(l.name)) + '">' + esc(t) + "</span>";
  return opt && opt.nolink ? inner : '<a class="chiplink" href="#line/' + id + '">' + inner + "</a>";
};
/* identity colour of a line: stable per line number, so the same line looks the same everywhere */
SV.lineColor = function (id) {
  var g = SV.X.blineOf && SV.X.blineOf[id];
  return g && g.dirs.length ? SV.blineColor(g) : palette(hashStr(String(SV.X.chip[id] || id)));
};
SV.lineLink = function (id) {
  var l = SV.X.line[id];
  if (!l) return '<span class="faint">-</span>';
  return '<a href="#line/' + id + '">' + esc(str(l.name, "Line " + id)) + "</a>";
};
SV.stopLink = function (id) {
  var s = SV.X.stop[id];
  if (!s) return '<span class="faint">-</span>';
  return '<a href="#stop/' + id + '">' + esc(str(s.name, "Stop " + id)) + "</a>";
};
SV.shortStopLink = function (id) {
  if (!SV.X.stop[id]) return '<span class="faint">?</span>';
  return '<a href="#stop/' + id + '" title="' + esc(str(SV.X.stop[id].name)) + '">' + esc(SV.shortStop(id)) + "</a>";
};
SV.convoyLink = function (id) {
  var c = SV.X.convoy[id];
  if (!c) return '<span class="faint">-</span>';
  return '<a href="#convoy/' + id + '">' + esc(str(c.name, "Convoy " + id)) + "</a>";
};
SV.goodsName = function (index) {
  var g = SV.X.goods[index];
  return g ? str(g.label, str(g.name, "Goods " + index)) : "Goods " + index;
};
SV.catgName = function (index) {
  var g = SV.X.catg[index];
  return g ? str(g.catg_label, str(g.catg_name, str(g.name, "Category " + index))) : "Category " + index;
};
SV.regionPath = function (id) {
  var out = [], r = SV.X.region[id], guard = 0;
  while (r && guard++ < 20) { out.unshift(r); r = SV.X.region[r.parent]; }
  return out;
};

/* --------------------------------------------------------- schedules */

SV.isStop = function (e) { e = obj(e); return has(e.halt_id); };
SV.nextStopIdx = function (entries, i) {
  for (var k = 1; k <= entries.length; k++) {
    var idx = (i + k) % entries.length, e = obj(entries[idx]);
    if (SV.isStop(e)) return idx;
    if (e.depot) return -1;
  }
  return -1;
};
SV.prevStopIdx = function (entries, i) {
  for (var k = 1; k <= entries.length; k++) {
    var idx = (i - k + entries.length * 2) % entries.length, e = obj(entries[idx]);
    if (SV.isStop(e)) return idx;
    if (e.depot) return -1;
  }
  return -1;
};
SV.lineStopCount = function (l) {
  var n = 0;
  arr(obj(l.schedule).entries).forEach(function (e) { if (SV.isStop(e)) n++; });
  return n;
};
SV.statAt = function (o, key, i) { return num(arr(obj(o.stats)[key])[i], 0); };
SV.hasTimetable = function (l) {
  return arr(obj(l.schedule).entries).some(function (e) { return num(e.departure_interval) > 0; });
};
/* where a trip from entry i goes: the board's destination text, else the next turn, terminal or all-off stop */
SV.destinationOf = function (l, i) {
  var en = arr(obj(l.schedule).entries), e = obj(en[i]);
  var b = obj(e.board);
  if (str(b.destination_shown)) return { text: b.destination_shown, id: null };
  var n = en.length, prev = SV.isStop(e) ? e.halt_id : null, last = null;
  for (var k = 1; k < n; k++) {
    var j = (i + k) % n, x = obj(en[j]);
    if (x.depot) break;
    if (!SV.isStop(x)) continue;
    if (x.halt_id === e.halt_id && k > 1) break;
    last = x.halt_id;
    var st = num(x.stop_type);
    if (st === 1 || st === 2) break;
    var nx = SV.nextStopIdx(en, j);
    if (nx >= 0 && prev !== null && en[nx].halt_id === prev) break;   /* it turns here */
    prev = x.halt_id;
  }
  return last !== null ? { text: SV.shortStop(last), id: last } : { text: "", id: null };
};

/* ---- coupled running (fork) ----
   A schedule entry of line J with couple_line_id = P: a train of J joins a train of P there, behind it.
   Played forward like convoi_t::get_uncouple_halt(): they couple at an entry of P at the same stop that
   goes on to the same next stop, stay together while both schedules go on to the same next stop
   (waypoints skipped, a depot ends the run) and part at the first stop where the next stops differ. */
SV.computeCouplings = function () {
  var list = [], X = SV.X;
  arr(SV.D.lines).forEach(function (J) {
    var je = arr(obj(J.schedule).entries);
    je.forEach(function (e, j) {
      if (!e || !has(e.couple_line_id)) return;
      var P = X.line[e.couple_line_id] || null;
      var jn = SV.nextStopIdx(je, j);
      var c = { primary: P, joined: J, jEntry: j, halt: e.halt_id, maxWait: num(e.couple_max_wait),
                pEntry: -1, shared: [], split: null, staysCoupled: false,
                jNextHalt: jn >= 0 ? je[jn].halt_id : null };
      list.push(c);
      if (!P || !SV.isStop(e) || c.jNextHalt === null) return;
      var pe = arr(obj(P.schedule).entries);
      for (var p = 0; p < pe.length && c.pEntry < 0; p++) {
        var pn = SV.nextStopIdx(pe, p);
        if (SV.isStop(pe[p]) && pe[p].halt_id === e.halt_id && pn >= 0 && pe[pn].halt_id === c.jNextHalt) c.pEntry = p;
      }
      if (c.pEntry < 0) return;
      var pi = c.pEntry, ci = j, seen = {};
      for (;;) {
        seen[pi + "/" + ci] = 1;
        c.shared.push({ p: pi, j: ci, halt: pe[pi].halt_id });
        var np = SV.nextStopIdx(pe, pi), nj = SV.nextStopIdx(je, ci);
        if (np < 0 || nj < 0 || pe[np].halt_id !== je[nj].halt_id) {
          c.split = { p: pi, j: ci, halt: pe[pi].halt_id,
                      pNext: np >= 0 ? pe[np].halt_id : null, jNext: nj >= 0 ? je[nj].halt_id : null };
          return;
        }
        if (seen[np + "/" + nj]) { c.staysCoupled = true; return; }
        pi = np; ci = nj;
      }
    });
  });
  return list;
};
SV.couplingPartnerNames = function (l) {
  var names = [];
  SV.X.couplings.forEach(function (c) {
    var other = c.primary === l ? c.joined : (c.joined === l ? c.primary : null);
    if (other && names.indexOf(str(other.name)) < 0) names.push(str(other.name));
  });
  return names.join(", ");
};
SV.subsumedBy = function (c, list) {
  for (var i = 0; i < list.length; i++) {
    var o = list[i];
    if (o === c) continue;
    for (var s = 1; s < o.shared.length; s++) if (o.shared[s].p === c.pEntry && o.shared[s].j === c.jEntry) return o;
  }
  return null;
};
SV.isFallback = function (c, list) {
  var o = c.shared.length ? SV.subsumedBy(c, list) : null;
  return !!o && !SV.subsumedBy(o, [c]);
};

/* -------------------------------------------------------------- tracks */

/* tracks.tiles rows: [x, y, z, ribi, way, flags, max_speed, mask, reserved_by] (see README) into typed arrays,
   with a lookup by x,y and a coarse grid for drawing the visible part of the map */
SV.TF = { ELECTRIC: 1, BRIDGE: 2, TUNNEL: 4, STOP: 8, DEPOT: 16, CROSSING: 32, SLOPE: 64 };
SV.GRID = 64;
SV.decodeTracks = function () {
  var T = obj(SV.D.tracks), rows = arr(T.tiles);
  var n = rows.length;
  var tr = { n: n, x: new Int16Array(n), y: new Int16Array(n), z: new Int8Array(n), ribi: new Uint8Array(n),
    way: new Uint16Array(n), flags: new Uint8Array(n), speed: new Int16Array(n), mask: new Uint8Array(n),
    res: new Uint16Array(n), at: new Map(), grid: new Map(), ways: arr(T.ways), signs: arr(T.signs),
    signals: [], sigAt: new Map(), tram: new Uint8Array(n), resByConvoy: {} };
  var tramWay = tr.ways.map(function (w) { return obj(w).waytype === "tram" ? 1 : 0; });
  for (var i = 0; i < n; i++) {
    var r = rows[i];
    tr.x[i] = r[0]; tr.y[i] = r[1]; tr.z[i] = r[2]; tr.ribi[i] = r[3]; tr.way[i] = r[4];
    tr.flags[i] = r[5]; tr.speed[i] = r[6]; tr.mask[i] = r[7]; tr.res[i] = r[8] || 0;
    tr.tram[i] = tramWay[r[4]] || 0;
    var k = r[0] * 65536 + r[1];
    var a = tr.at.get(k);
    if (a) a.push(i); else tr.at.set(k, [i]);
    var g = Math.floor(r[0] / SV.GRID) * 4096 + Math.floor(r[1] / SV.GRID);
    var b = tr.grid.get(g);
    if (b) b.push(i); else tr.grid.set(g, [i]);
    if (tr.res[i]) (tr.resByConvoy[tr.res[i]] || (tr.resByConvoy[tr.res[i]] = [])).push(i);
  }
  arr(T.signals).forEach(function (s) {
    var o = { x: s[0], y: s[1], z: s[2], sign: obj(tr.signs[s[3]]), dir: s[4], obeys: s[5], state: s[6] };
    tr.signals.push(o);
    var k = s[0] * 65536 + s[1];
    var a = tr.sigAt.get(k);
    if (a) a.push(o); else tr.sigAt.set(k, [o]);
  });
  SV.X.tracks = n ? tr : null;
};
SV.RIBI = { N: 1, E: 2, S: 4, W: 8 };
SV.ribiText = function (r) {
  return (r & 1 ? "N" : "") + (r & 2 ? "E" : "") + (r & 4 ? "S" : "") + (r & 8 ? "W" : "");
};

/* every stop entry of every line at a stop, for departure lists and spider maps */
SV.entriesAt = function (stopId) {
  var out = [];
  arr(SV.X.linesOfStop[stopId]).forEach(function (lid) {
    var l = SV.X.line[lid];
    arr(obj(l.schedule).entries).forEach(function (e, i) { if (e.halt_id === stopId) out.push({ line: l, idx: i, e: e }); });
  });
  return out;
};
