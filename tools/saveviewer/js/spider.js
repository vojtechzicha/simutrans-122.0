/* Simutrans save viewer: spider map of a stop. Every line boarding at the stop is followed along its schedule
   (to its turn, terminus or back here, up to a depth); the ways are merged into a tree rooted at the stop and laid out
   radially, the first branches pointing where they really go. Each edge carries one coloured strand per line. */
"use strict";

SV.spiderMap = function (host, s) {
  var lineIds = arr(SV.X.linesOfStop[s.id]);
  var types = {};
  lineIds.forEach(function (id) { types[str(SV.X.line[id].type, "other")] = 1; });
  var typeList = Object.keys(types).sort();
  var f = SV.filters["sp" + s.id] || (SV.filters["sp" + s.id] = {
    depth: 8, type: typeList.indexOf("rail") >= 0 ? "rail" : typeList[0], off: {}, labels: "all" });
  var bar = [el("span", "lbl", "Type"), SV.select(f.type, [{ value: "", label: "All types" }].concat(typeList.map(function (t) { return { value: t, label: titleOf(t) }; })),
      function (v) { f.type = v; f.off = {}; SV.rerender(); }),
    el("span", "lbl", "Stops out"), SV.select(f.depth, [3, 5, 8, 12, 20, 40].map(function (d) { return { value: d, label: d === 40 ? "to the end" : String(d) }; }),
      function (v) { f.depth = +v; SV.rerender(); }),
    SV.select(f.labels, [{ value: "all", label: "Name every stop" }, { value: "ends", label: "Name ends and junctions" }], function (v) { f.labels = v; SV.rerender(); }),
    el("span", "count", "Wheel to zoom, drag to move, click a stop to open it")];
  SV.toolbar(host, bar);

  /* the lines the boards show: not those without trains (no board lists them) */
  var lines = lineIds.map(function (id) { return SV.X.line[id]; }).filter(function (l) {
    var g = SV.X.blineOf[l.id];
    return (!f.type || str(l.type, "other") === f.type) && (!g || g.dirs.length) && arr(l.convoy_ids).length;
  })
    .sort(function (a, b) { return String(SV.X.chip[a.id]).localeCompare(String(SV.X.chip[b.id]), undefined, { numeric: true }); });
  /* board lines: one switch, colour and strand per board line (its game lines together) */
  var bk = function (l) { var g = SV.X.blineOf[l.id]; return g && g.dirs.length ? g.key : "L" + l.id; };
  var groups = [], gOf = {};
  lines.forEach(function (l) {
    var k = bk(l);
    if (!gOf[k]) { gOf[k] = { key: k, g: SV.X.blineOf[l.id], lines: [], dests: [] }; groups.push(gOf[k]); }
    gOf[k].lines.push(l);
    SV.destinationsText(l, s.id).split(" / ").forEach(function (d) { if (d && gOf[k].dests.indexOf(d) < 0) gOf[k].dests.push(d); });
  });
  groups.sort(function (a, b) { return String(a.g ? a.g.number : "").localeCompare(String(b.g ? b.g.number : ""), undefined, { numeric: true }); });
  /* colours by slot in the order of the legend, so the lines drawn here differ (past eight they repeat: the legend's
     swatch and the hover name tell them apart) */
  var col = {}, label = {};
  groups.forEach(function (x, i) { col[x.key] = palette(i); label[x.key] = x.g ? x.g.number : SV.X.chip[x.lines[0].id]; });
  var leg = el("div", "spiderleg");
  groups.forEach(function (x) {
    var lab = el("label", null, "");
    var c = el("input"); c.type = "checkbox"; c.checked = !f.off[x.key];
    c.addEventListener("change", function () { if (c.checked) delete f.off[x.key]; else f.off[x.key] = 1; SV.rerender(); });
    lab.appendChild(c);
    lab.insertAdjacentHTML("beforeend", '<span class="swatch" style="background:' + col[x.key] + ';width:16px;height:5px;border-radius:2px"></span>' +
      (x.g ? SV.blineChip(x.g, { nolink: true }) : SV.lineChip(x.lines[0].id, { nolink: true })) + ' <span class="dim">' + esc(x.dests.join(" / ")) + "</span>");
    leg.appendChild(lab);
  });
  host.appendChild(leg);
  var used = lines.filter(function (l) { return !f.off[bk(l)]; });
  if (!used.length) { html(host, '<div class="empty">No line to draw.</div>'); return; }

  /* ---- the stops each line reaches from here (to its turn, terminus, back here, or the depth) */
  var nodes = {}, edges = {}, center = { id: s.id, depth: 0, lines: {}, ends: [], deg: 0 };
  nodes[s.id] = center;
  function node(id, d) {
    var n = nodes[id];
    if (!n) n = nodes[id] = { id: id, depth: d, lines: {}, ends: [], deg: 0 };
    n.depth = Math.min(n.depth, d);
    return n;
  }
  used.forEach(function (l) {
    var en = arr(obj(l.schedule).entries), n = en.length;
    en.forEach(function (e, i) {
      if (e.halt_id !== s.id) return;
      var st = num(e.stop_type);
      if (st === 2 || st === 4 || st === 5) return;
      var prev = s.id, before = null, steps = 0, more = false, last = null;
      for (var k = 1; k < n; k++) {
        var j = (i + k) % n, x = en[j];
        if (x.depot) break;
        if (!SV.isStop(x) || x.halt_id === prev) continue;
        if (x.halt_id === s.id) break;
        if (steps >= f.depth) { more = true; break; }
        var nd = node(x.halt_id, steps + 1);
        nd.lines[bk(l)] = 1;
        var key = prev < x.halt_id ? prev + "-" + x.halt_id : x.halt_id + "-" + prev;
        var ed = edges[key] || (edges[key] = { a: prev, b: x.halt_id, lines: {} });
        ed.lines[bk(l)] = 1;
        steps++; last = nd;
        var nx = SV.nextStopIdx(en, j);
        if (nx >= 0 && en[nx].halt_id === prev) break;                 /* the line turns here */
        if (num(x.stop_type) === 1 || num(x.stop_type) === 2) break;
        before = prev; prev = x.halt_id;
      }
      if (last) { last.end = true; if (more) last.ends.push({ line: l, dest: SV.destinationOf(l, i).text }); }
    });
  });
  var ids = Object.keys(nodes);
  if (ids.length < 2) { html(host, '<div class="empty">The selected lines go nowhere from here.</div>'); return; }
  Object.keys(edges).forEach(function (k) { nodes[edges[k].a].deg++; nodes[edges[k].b].deg++; });

  /* ---- positions: true direction from the stop, distance squeezed by a logarithm so the near stops spread out */
  var box = el("div", "spiderbox");
  host.appendChild(box);
  var W = Math.max(600, box.clientWidth || 1000), H = Math.max(560, Math.round(window.innerHeight - 300));
  var P0 = obj(s.pos), dists = [];
  ids.forEach(function (id) { var p = obj(obj(SV.X.stop[id]).pos); nodes[id].dx = num(p.x) - num(P0.x); nodes[id].dy = num(p.y) - num(P0.y); nodes[id].d = Math.hypot(nodes[id].dx, nodes[id].dy); if (id != s.id) dists.push(nodes[id].d); });
  dists.sort(function (a, b) { return a - b; });
  var kD = Math.max(2, dists[Math.floor(dists.length * 0.15)] || 4), dmax = dists[dists.length - 1] || 1;
  var R = Math.min(W, H) / 2 - 70;
  ids.forEach(function (id) {
    var n = nodes[id];
    if (!n.d) { n.x = W / 2; n.y = H / 2; return; }
    var r = R * Math.log(1 + n.d / kD) / Math.log(1 + dmax / kD);
    n.x = W / 2 + n.dx / n.d * r; n.y = H / 2 + n.dy / n.d * r;
  });
  /* fill the box: the drawing's extent scaled up evenly, room left for names at the sides */
  var mnx = 1e9, mny = 1e9, mxx = -1e9, mxy = -1e9;
  ids.forEach(function (id) { var n = nodes[id]; mnx = Math.min(mnx, n.x); mny = Math.min(mny, n.y); mxx = Math.max(mxx, n.x); mxy = Math.max(mxy, n.y); });
  var mX = Math.min(230, W * 0.18), mY = 30;
  var sc = Math.min((W - 2 * mX) / Math.max(1, mxx - mnx), (H - 2 * mY) / Math.max(1, mxy - mny));
  var offX = (W - (mxx - mnx) * sc) / 2, offY = (H - (mxy - mny) * sc) / 2;
  ids.forEach(function (id) { var n = nodes[id]; n.x = offX + (n.x - mnx) * sc; n.y = offY + (n.y - mny) * sc; });
  /* push apart stops that landed on each other */
  for (var it = 0; it < 30; it++) {
    for (var a = 0; a < ids.length; a++) for (var b = a + 1; b < ids.length; b++) {
      var p = nodes[ids[a]], q = nodes[ids[b]], dx = q.x - p.x, dy = q.y - p.y, dd = Math.hypot(dx, dy);
      if (dd < 14) {
        var push = (14 - dd) / 2 + 0.1, ux = dd ? dx / dd : 1, uy = dd ? dy / dd : 0;
        if (p !== center) { p.x -= ux * push; p.y -= uy * push; }
        if (q !== center) { q.x += ux * push; q.y += uy * push; }
      }
    }
  }

  /* ---- drawing: a strand per line on every leg, then stops, then labels that do not overlap */
  var lineOrder = {};
  groups.forEach(function (x, i) { lineOrder[x.key] = i; });
  var svg = "", SW = 3.4;
  Object.keys(edges).forEach(function (k) {
    var e = edges[k], p = nodes[e.a], q = nodes[e.b];
    var lids = Object.keys(e.lines).sort(function (x, y) { return lineOrder[x] - lineOrder[y]; });
    var dx = q.x - p.x, dy = q.y - p.y, len = Math.hypot(dx, dy) || 1, nx = -dy / len, ny = dx / len;
    var w = Math.min(SW, 24 / lids.length);
    lids.forEach(function (id, i) {
      var o = (i - (lids.length - 1) / 2) * w;
      svg += '<line class="edge" x1="' + (p.x + nx * o).toFixed(1) + '" y1="' + (p.y + ny * o).toFixed(1) + '" x2="' + (q.x + nx * o).toFixed(1) +
        '" y2="' + (q.y + ny * o).toFixed(1) + '" stroke="' + col[id] + '" stroke-width="' + (w * 0.92).toFixed(2) + '"><title>' +
        esc(label[id] + ": " + SV.shortStop(e.a) + " – " + SV.shortStop(e.b)) + "</title></line>";
    });
  });
  var taken = [];
  function freeBox(x, y, w, h) {
    if (x < 2 || y < 2 || x + w > W - 2 || y + h > H - 2) return false;
    for (var i = 0; i < taken.length; i++) { var t = taken[i]; if (x < t[0] + t[2] && x + w > t[0] && y < t[1] + t[3] && y + h > t[1]) return false; }
    return true;
  }
  ids.forEach(function (id) { var n = nodes[id]; taken.push([n.x - 5, n.y - 5, 10, 10]); });
  var order = ids.map(function (id) { return nodes[id]; }).filter(function (n) { return n !== center; }).sort(function (a, b) {
    var ia = (a.end ? 0 : a.deg > 2 ? 1 : 2), ib = (b.end ? 0 : b.deg > 2 ? 1 : 2);
    return ia - ib || a.depth - b.depth;
  });
  var labels = "";
  /* the stop itself */
  var cname = SV.shortStop(s.id), cw = cname.length * 8.6 + 8;
  taken.push([center.x - cw / 2, center.y - 34, cw, 20]);
  labels += '<text class="clbl" x="' + center.x.toFixed(1) + '" y="' + (center.y - 19).toFixed(1) + '" text-anchor="middle">' + esc(cname) + "</text>";
  order.forEach(function (n) {
    var junction = n.deg > 2;
    if (f.labels !== "all" && !n.end && !junction) return;
    var name = SV.shortStop(n.id), tail = n.ends.length ? " → " + uniqDest(n.ends) : "";
    var text = name + tail, w = text.length * 6.1 + 4, h = 13;
    /* outwards first: on the side away from the centre */
    var out = n.x >= center.x;
    var tries = out ? [[8, -6, "start"], [-8, -6, "end"], [-w / 2, -18, "mid"], [-w / 2, 6, "mid"]] : [[-8, -6, "end"], [8, -6, "start"], [-w / 2, -18, "mid"], [-w / 2, 6, "mid"]];
    for (var i = 0; i < tries.length; i++) {
      var t = tries[i], bx = t[2] === "end" ? n.x + t[0] - w : n.x + t[0], by = n.y + t[1];
      if (t[2] === "mid") bx = n.x + t[0];
      if (!freeBox(bx, by, w, h)) continue;
      taken.push([bx, by, w, h]);
      labels += '<a href="#stop/' + n.id + '"><text class="slbl' + (n.end ? " term" : "") + '" x="' + (bx + 2).toFixed(1) + '" y="' + (by + 10).toFixed(1) + '">' + esc(name) +
        (tail ? '<tspan class="dim">' + esc(tail) + "</tspan>" : "") + "</text></a>";
      break;
    }
  });
  ids.forEach(function (id) {
    var n = nodes[id];
    if (n === center) return;
    var junction = n.deg > 2;
    svg += '<a href="#stop/' + n.id + '"><circle class="node' + (n.end ? " term" : "") + (junction ? " hub" : "") + '" cx="' + n.x.toFixed(1) + '" cy="' + n.y.toFixed(1) +
      '" r="' + (n.end || junction ? 5 : 3.6) + '"><title>' + esc(SV.shortStop(n.id) + "\n" + Object.keys(n.lines).map(function (x) { return label[x]; }).join(", ")) + "</title></circle></a>";
  });
  svg += '<circle class="node hub" cx="' + center.x.toFixed(1) + '" cy="' + center.y.toFixed(1) + '" r="9"/>' + labels;
  box.innerHTML = '<svg viewBox="0 0 ' + W + " " + H + '" style="height:' + H + 'px">' + svg + "</svg>";
  var sv = box.querySelector("svg"), vb = { x: 0, y: 0, w: W, h: H };
  var setVB = function () { sv.setAttribute("viewBox", vb.x + " " + vb.y + " " + vb.w + " " + vb.h); };
  sv.addEventListener("wheel", function (ev) {
    ev.preventDefault();
    var r = sv.getBoundingClientRect(), k = Math.pow(1.0018, ev.deltaY);
    var mx = vb.x + (ev.clientX - r.left) / r.width * vb.w, my = vb.y + (ev.clientY - r.top) / r.height * vb.h;
    vb.x = mx - (mx - vb.x) * k; vb.y = my - (my - vb.y) * k; vb.w *= k; vb.h *= k;
    setVB();
  }, { passive: false });
  var drag = null;
  sv.addEventListener("pointerdown", function (ev) { if (ev.target.closest("a")) return; drag = { x: ev.clientX, y: ev.clientY }; sv.setPointerCapture(ev.pointerId); });
  sv.addEventListener("pointermove", function (ev) {
    if (!drag) return;
    var r = sv.getBoundingClientRect();
    vb.x -= (ev.clientX - drag.x) / r.width * vb.w; vb.y -= (ev.clientY - drag.y) / r.height * vb.h;
    drag = { x: ev.clientX, y: ev.clientY };
    setVB();
  });
  sv.addEventListener("pointerup", function () { drag = null; });
  html(host, '<div class="note" style="margin-top:6px">' + plural(ids.length - 1, "stop") + " within " + f.depth + " stops of here, in their true direction from " +
    esc(cname) + ", the distance squeezed so near stops spread out. Filled dots: stops where three or more legs meet; thick rings: where a line ends here " +
    "(a turn or a terminus; at the depth limit with where it goes on). Names that would overlap are left out: hover a dot, or zoom in.</div>");
};
function uniqDest(ends) {
  var seen = {}, out = [];
  ends.forEach(function (e) { if (e.dest && !seen[e.dest]) { seen[e.dest] = 1; out.push(e.dest); } });
  return out.slice(0, 2).join(", ") + (out.length > 2 ? "…" : "");
}
/* where a line goes from a stop, for the legend: its destinations from each boarding entry */
SV.destinationsText = function (l, stopId) {
  var out = [];
  arr(obj(l.schedule).entries).forEach(function (e, i) {
    if (e.halt_id !== stopId) return;
    var st = num(e.stop_type);
    if (st === 2 || st === 4 || st === 5) return;
    var d = SV.destinationOf(l, i).text;
    if (d && out.indexOf(d) < 0) out.push(d);
  });
  return out.join(" / ");
};
