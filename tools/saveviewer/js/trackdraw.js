/* Simutrans save viewer: a pan and zoom canvas, and drawing of the track tiles of the export (tracks section)
   with signals, reservations and trains. Used by the map and by the stop layout diagram.
   Tiles: north is y-1, east x+1; ribi bits N 1, E 2, S 4, W 8. */
"use strict";

/* holder: an element with a size; opt.paint(ctx, v) draws, opt.hit(px, py, v) -> { tip, href } or null.
   v: { scale (px per tile), ox, oy (world at the top left), w, h, sx(x), sy(y), wx(px), wy(py) } */
SV.canvasView = function (holder, opt) {
  var canvas = el("canvas"), tip = el("div", "maptip");
  tip.hidden = true;
  holder.appendChild(canvas); holder.appendChild(tip);
  var ctx = canvas.getContext("2d"), dpr = 1;
  var v = opt.view || { scale: 1, ox: 0, oy: 0 };
  v.w = 0; v.h = 0;
  v.sx = function (x) { return (x - v.ox) * v.scale; };
  v.sy = function (y) { return (y - v.oy) * v.scale; };
  v.wx = function (px) { return px / v.scale + v.ox; };
  v.wy = function (py) { return py / v.scale + v.oy; };
  function resize() {
    v.w = holder.clientWidth; v.h = holder.clientHeight;
    dpr = window.devicePixelRatio || 1;
    canvas.width = Math.max(1, Math.round(v.w * dpr)); canvas.height = Math.max(1, Math.round(v.h * dpr));
  }
  var raf = null;
  function draw() { if (!raf) raf = requestAnimationFrame(function () { raf = null; paint(); }); }
  function paint() {
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, v.w, v.h);
    opt.paint(ctx, v);
    if (opt.onView) opt.onView(v);
  }
  function fit(x0, y0, x1, y1, pad) {
    resize();
    pad = pad || 0.06;
    var s = Math.min(v.w / Math.max(1, x1 - x0), v.h / Math.max(1, y1 - y0)) * (1 - pad * 2);
    v.scale = Math.max(opt.minScale || 0.02, Math.min(opt.maxScale || 80, s || 1));
    v.ox = (x0 + x1) / 2 - v.w / (2 * v.scale);
    v.oy = (y0 + y1) / 2 - v.h / (2 * v.scale);
    draw();
  }
  function center(x, y, scale) {
    resize();
    if (scale) v.scale = scale;
    v.ox = x - v.w / (2 * v.scale); v.oy = y - v.h / (2 * v.scale);
    draw();
  }
  function zoomAt(px, py, k) {
    var bx = v.wx(px), by = v.wy(py);
    v.scale = Math.max(opt.minScale || 0.02, Math.min(opt.maxScale || 80, v.scale * k));
    v.ox = bx - px / v.scale; v.oy = by - py / v.scale;
    draw();
  }
  var down = null, moved = false;
  canvas.addEventListener("pointerdown", function (ev) {
    down = { x: ev.clientX, y: ev.clientY }; moved = false;
    canvas.setPointerCapture(ev.pointerId); canvas.classList.add("drag");
  });
  canvas.addEventListener("pointerup", function (ev) {
    canvas.classList.remove("drag");
    var was = down; down = null;
    if (was && !moved && opt.hit) {
      var r = canvas.getBoundingClientRect(), h = opt.hit(ev.clientX - r.left, ev.clientY - r.top, v);
      if (h && h.href) location.hash = h.href;
      else if (h && h.click) h.click();
    }
  });
  canvas.addEventListener("pointermove", function (ev) {
    var r = canvas.getBoundingClientRect(), px = ev.clientX - r.left, py = ev.clientY - r.top;
    if (down) {
      var dx = ev.clientX - down.x, dy = ev.clientY - down.y;
      if (Math.abs(dx) + Math.abs(dy) > 2) moved = true;
      if (moved) {
        v.ox -= dx / v.scale; v.oy -= dy / v.scale;
        down = { x: ev.clientX, y: ev.clientY };
        tip.hidden = true; draw();
      }
      return;
    }
    var h = opt.hit ? opt.hit(px, py, v) : null;
    if (h && h.tip) {
      tip.innerHTML = h.tip; tip.hidden = false;
      var tw = tip.offsetWidth, th = tip.offsetHeight;
      tip.style.left = Math.max(4, Math.min(v.w - tw - 4, px + 14)) + "px";
      tip.style.top = (py + 18 + th > v.h ? py - th - 10 : py + 18) + "px";
      canvas.style.cursor = h.href || h.click ? "pointer" : "";
    } else { tip.hidden = true; canvas.style.cursor = ""; }
  });
  canvas.addEventListener("pointerleave", function () { tip.hidden = true; });
  canvas.addEventListener("wheel", function (ev) {
    ev.preventDefault();
    var r = canvas.getBoundingClientRect();
    zoomAt(ev.clientX - r.left, ev.clientY - r.top, Math.pow(1.0018, -ev.deltaY * (ev.deltaMode === 1 ? 30 : 1)));
  }, { passive: false });
  var onResize = function () { resize(); draw(); };
  window.addEventListener("resize", onResize);
  SV.cleanup.push(function () { window.removeEventListener("resize", onResize); });
  SV.liveHooks.push(draw);   // the live game moves the trains (js/live.js)
  resize();
  return { v: v, draw: draw, fit: fit, center: center, zoomAt: zoomAt, resize: resize, canvas: canvas };
};

/* ---------------------------------------------------------------- tracks */

SV.trackColors = function () {
  return { track: cssVar("--track"), electric: cssVar("--track-e"), tram: cssVar("--tram"), platform: cssVar("--platform"),
    platformLine: cssVar("--platform-line"), panel: cssVar("--panel"), text: cssVar("--text"), dim: cssVar("--text-dim"),
    land: cssVar("--map-land"), red: cssVar("--s-critical"), green: cssVar("--s-good"), yellow: cssVar("--s-warning") };
};
SV.convoyColor = function (id) { return palette(hashStr("c" + id)); };

/* tile indexes of the tracks whose x,y fall in the box */
SV.tilesInBox = function (x0, y0, x1, y1) {
  var tr = SV.X.tracks, out = [];
  if (!tr) return out;
  var G = SV.GRID;
  for (var gx = Math.floor(x0 / G); gx <= Math.floor(x1 / G); gx++) {
    for (var gy = Math.floor(y0 / G); gy <= Math.floor(y1 / G); gy++) {
      var b = tr.grid.get(gx * 4096 + gy);
      if (!b) continue;
      for (var i = 0; i < b.length; i++) {
        var t = b[i], x = tr.x[t], y = tr.y[t];
        if (x >= x0 && x <= x1 && y >= y0 && y <= y1) out.push(t);
      }
    }
  }
  return out;
};
var DIRS = [[1, 0, -1], [2, 1, 0], [4, 0, 1], [8, -1, 0]];   /* bit, dx, dy */

/* opt: { alpha(i) -> 0..1, res: true (reservations), detail: true (bridges, tunnels, depots, stop areas),
   stopTiles: { "x,y": true } (platform background), highlight: {tileIndex: colour} } */
SV.drawTracks = function (ctx, v, list, opt) {
  var tr = SV.X.tracks;
  if (!tr) return;
  opt = opt || {};
  var C = opt.colors || SV.trackColors(), s = v.scale, half = s / 2;
  var lw = Math.max(1, Math.min(4, s * 0.12));
  var i, t, x, y, a;
  /* station platforms underneath */
  if (opt.detail && s >= 4) {
    ctx.fillStyle = C.platform;
    for (i = 0; i < list.length; i++) {
      t = list[i];
      if (!(tr.flags[t] & SV.TF.STOP) || tr.tram[t]) continue;
      a = opt.alpha ? opt.alpha(t) : 1;
      if (!a) continue;
      ctx.globalAlpha = a;
      ctx.fillRect(v.sx(tr.x[t]) + 1, v.sy(tr.y[t]) + 1, s - 2, s - 2);
    }
    ctx.globalAlpha = 1;
  }
  /* reservations: a wide band in the holder's colour */
  if (opt.res && s >= 2) {
    ctx.lineCap = "round";
    ctx.lineWidth = Math.max(3, s * 0.42);
    for (i = 0; i < list.length; i++) {
      t = list[i];
      if (!tr.res[t]) continue;
      a = opt.alpha ? opt.alpha(t) : 1;
      if (a < 0.5) continue;
      ctx.globalAlpha = 0.45 * a;
      ctx.strokeStyle = SV.convoyColor(tr.res[t]);
      strokeTile(ctx, v, t, half);
    }
    ctx.globalAlpha = 1;
  }
  if (opt.highlight) {
    ctx.lineCap = "round";
    ctx.lineWidth = Math.max(3, s * 0.5);
    for (i = 0; i < list.length; i++) {
      t = list[i];
      var hc = opt.highlight[t];
      if (!hc) continue;
      ctx.globalAlpha = 0.5;
      ctx.strokeStyle = hc;
      strokeTile(ctx, v, t, half);
    }
    ctx.globalAlpha = 1;
  }
  /* the track: centre to each connected edge */
  ctx.lineCap = s >= 6 ? "butt" : "round";
  var groups = [[C.track, 0, 0], [C.electric, 1, 0], [C.tram, 0, 1], [C.tram, 1, 1]];
  for (var g = 0; g < groups.length; g++) {
    ctx.strokeStyle = groups[g][0];
    for (var pass = 0; pass < 2; pass++) {
      /* pass 0 solid, pass 1 tunnels dashed */
      ctx.setLineDash(pass && s >= 4 ? [Math.max(2, s * 0.15), Math.max(2, s * 0.15)] : []);
      ctx.lineWidth = groups[g][2] ? lw * 0.8 : lw;
      var lastA = -1;
      ctx.beginPath();
      for (i = 0; i < list.length; i++) {
        t = list[i];
        if (((tr.flags[t] & SV.TF.ELECTRIC) ? 1 : 0) !== groups[g][1] || tr.tram[t] !== groups[g][2]) continue;
        if (((tr.flags[t] & SV.TF.TUNNEL) ? 1 : 0) !== pass) continue;
        a = opt.alpha ? opt.alpha(t) : 1;
        if (!a) continue;
        if (a !== lastA) { ctx.stroke(); ctx.beginPath(); ctx.globalAlpha = a; lastA = a; }
        pathTile(ctx, v, t, half);
      }
      ctx.stroke();
      ctx.globalAlpha = 1;
    }
  }
  ctx.setLineDash([]);
  if (opt.detail && s >= 10) {
    for (i = 0; i < list.length; i++) {
      t = list[i];
      a = opt.alpha ? opt.alpha(t) : 1;
      if (!a) continue;
      ctx.globalAlpha = a;
      x = v.sx(tr.x[t]); y = v.sy(tr.y[t]);
      if (tr.flags[t] & SV.TF.BRIDGE) {
        ctx.strokeStyle = C.dim; ctx.lineWidth = 1;
        ctx.strokeRect(x + s * 0.18, y + s * 0.18, s * 0.64, s * 0.64);
      }
      if (tr.flags[t] & SV.TF.DEPOT) {
        ctx.fillStyle = C.dim;
        ctx.fillRect(x + s * 0.3, y + s * 0.3, s * 0.4, s * 0.4);
      }
      if (tr.flags[t] & SV.TF.CROSSING) {
        ctx.strokeStyle = C.red; ctx.lineWidth = 1.2;
        ctx.beginPath(); ctx.moveTo(x + s * 0.25, y + s * 0.25); ctx.lineTo(x + s * 0.75, y + s * 0.75);
        ctx.moveTo(x + s * 0.75, y + s * 0.25); ctx.lineTo(x + s * 0.25, y + s * 0.75); ctx.stroke();
      }
    }
    ctx.globalAlpha = 1;
  }
};
function pathTile(ctx, v, t, half) {
  var tr = SV.X.tracks, cx = v.sx(tr.x[t]) + half, cy = v.sy(tr.y[t]) + half, r = tr.ribi[t];
  if (!r) { ctx.moveTo(cx - 1, cy); ctx.lineTo(cx + 1, cy); return; }
  for (var d = 0; d < 4; d++) {
    if (!(r & DIRS[d][0])) continue;
    ctx.moveTo(cx, cy);
    ctx.lineTo(cx + DIRS[d][1] * half, cy + DIRS[d][2] * half);
  }
}
function strokeTile(ctx, v, t, half) { ctx.beginPath(); pathTile(ctx, v, t, half); ctx.stroke(); }

/* signals at the tiles of list: a small arrow per exit whose trains obey it, on the right of the track, with the
   kind's letter at close zoom; red, green or yellow for the aspect */
SV.SIGN_LETTER = { station_boundary: "LT", platform: "P", block_post: "B", choose: "C", end_of_choose: "E", pre_signal: "V",
  priority: "!", longblock: "L", platform_display: "", track_sign: "", signal: "", signal_other: "", one_way: "", sign: "" };
SV.drawSignals = function (ctx, v, x0, y0, x1, y1, opt) {
  var tr = SV.X.tracks;
  if (!tr || v.scale < 6) return;
  opt = opt || {};
  var C = opt.colors || SV.trackColors(), s = v.scale, half = s / 2;
  var sz = Math.max(3, Math.min(8, s * 0.16));
  ctx.font = "600 " + Math.max(8, Math.min(11, s * 0.22)) + "px system-ui, sans-serif";
  ctx.textAlign = "center"; ctx.textBaseline = "middle";
  tr.signals.forEach(function (g) {
    if (g.x < x0 || g.x > x1 || g.y < y0 || g.y > y1) return;
    var a = opt.alphaZ ? opt.alphaZ(g.z) : 1;
    if (!a) return;
    ctx.globalAlpha = a;
    var cx = v.sx(g.x) + half, cy = v.sy(g.y) + half;
    var kind = g.sign.kind || "signal";
    var col = kind === "one_way" || kind === "sign" || kind === "track_sign" || kind === "platform_display" ? C.dim
      : g.state === 1 ? C.green : g.state === 2 ? C.yellow : C.text;   /* red is a signal's resting aspect: drawn dark */
    for (var d = 0; d < 4; d++) {
      if (!(g.obeys & DIRS[d][0])) continue;
      var dx = DIRS[d][1], dy = DIRS[d][2];
      /* on the right of a train leaving towards d: right of (dx,dy) is (-dy,dx) */
      var px = cx + dx * half * 0.55 - dy * s * 0.24, py = cy + dy * half * 0.55 + dx * s * 0.24;
      ctx.fillStyle = col;
      ctx.strokeStyle = C.panel; ctx.lineWidth = 1.5;
      ctx.beginPath();
      ctx.moveTo(px + dx * sz, py + dy * sz);
      ctx.lineTo(px - dx * sz * 0.7 - dy * sz * 0.8, py - dy * sz * 0.7 + dx * sz * 0.8);
      ctx.lineTo(px - dx * sz * 0.7 + dy * sz * 0.8, py - dy * sz * 0.7 - dx * sz * 0.8);
      ctx.closePath(); ctx.stroke(); ctx.fill();
      var letter = SV.SIGN_LETTER[kind];
      if (letter && s >= 22) {
        var lx = px - dy * s * 0.17, ly = py + dx * s * 0.17;
        ctx.fillStyle = C.panel; ctx.globalAlpha = a * 0.85;
        var w = ctx.measureText(letter).width + 4;
        ctx.fillRect(lx - w / 2, ly - 6, w, 12);
        ctx.globalAlpha = a; ctx.fillStyle = C.text;
        ctx.fillText(letter, lx, ly + 0.5);
      }
    }
  });
  ctx.globalAlpha = 1;
  ctx.textBaseline = "alphabetic";
};

/* trains as labelled pills at their front tile: the line number, or the convoy id; outlined red when stuck */
/* stuck: waiting at two month turns in a row (convoi_t::new_month; "one month" only means it was waiting when the
   month turned, maybe for a moment), or without a route */
SV.convoyStuck = function (c) {
  var s = str(c.state);
  return s.indexOf("two_months") >= 0 || s === "no_route";
};
SV.drawConvoys = function (ctx, v, list, opt) {
  opt = opt || {};
  var C = opt.colors || SV.trackColors(), s = v.scale;
  if (s < 0.6) return;
  var big = s >= 9;
  ctx.font = "650 " + (big ? 10.5 : 9) + "px system-ui, sans-serif";
  ctx.textAlign = "center"; ctx.textBaseline = "middle";
  list.forEach(function (c) {
    var p = obj(c.pos);
    if (typeof p.x !== "number") return;
    var a = opt.alphaZ ? opt.alphaZ(p.z) : 1;
    if (!a) return;
    var cx = v.sx(p.x + 0.5), cy = v.sy(p.y + 0.5);
    if (cx < -40 || cy < -20 || cx > v.w + 40 || cy > v.h + 20) return;
    ctx.globalAlpha = a;
    var col = has(c.line_id) && SV.X.line[c.line_id] ? SV.lineColor(c.line_id) : C.dim;
    var stuck = SV.convoyStuck(c), wait = !!c.waiting_for;
    if (!big) {
      ctx.fillStyle = col; ctx.strokeStyle = stuck ? C.red : C.panel; ctx.lineWidth = stuck ? 2.5 : 1.5;
      ctx.beginPath(); ctx.arc(cx, cy, Math.max(2.5, Math.min(5, s * 0.6)), 0, Math.PI * 2); ctx.fill(); ctx.stroke();
      return;
    }
    var bg = has(c.line_id) && SV.X.blineOf ? SV.X.blineOf[c.line_id] : null;
    var t = bg && bg.dirs.length && bg.number ? bg.number : has(c.line_id) && SV.X.chip[c.line_id] ? SV.X.chip[c.line_id] : "#" + c.id;
    var w = ctx.measureText(t).width + 10, h = 15;
    ctx.fillStyle = col;
    ctx.strokeStyle = stuck ? C.red : wait ? C.yellow : C.panel;
    ctx.lineWidth = stuck || wait ? 2.5 : 1.5;
    roundRect(ctx, cx - w / 2, cy - h / 2, w, h, 4);
    ctx.fill(); ctx.stroke();
    ctx.fillStyle = chipInk(col);
    ctx.fillText(t, cx, cy + 0.5);
  });
  ctx.globalAlpha = 1;
  ctx.textBaseline = "alphabetic";
};
function roundRect(ctx, x, y, w, h, r) {
  ctx.beginPath();
  ctx.moveTo(x + r, y); ctx.lineTo(x + w - r, y); ctx.quadraticCurveTo(x + w, y, x + w, y + r);
  ctx.lineTo(x + w, y + h - r); ctx.quadraticCurveTo(x + w, y + h, x + w - r, y + h);
  ctx.lineTo(x + r, y + h); ctx.quadraticCurveTo(x, y + h, x, y + h - r);
  ctx.lineTo(x, y + r); ctx.quadraticCurveTo(x, y, x + r, y); ctx.closePath();
}
SV.roundRect = roundRect;

/* tooltip of a tile: its tracks, signal, reservation, stop and trains */
SV.tileTip = function (x, y, zFilter) {
  var tr = SV.X.tracks, out = [];
  var at = tr ? tr.at.get(x * 65536 + y) : null;
  arr(at).forEach(function (t) {
    if (zFilter && !zFilter(tr.z[t])) return;
    var w = obj(tr.ways[tr.way[t]]);
    var f = tr.flags[t], extra = [];
    if (f & SV.TF.ELECTRIC) extra.push("electrified");
    if (f & SV.TF.BRIDGE) extra.push("bridge");
    if (f & SV.TF.TUNNEL) extra.push("tunnel");
    if (f & SV.TF.DEPOT) extra.push("depot");
    if (f & SV.TF.CROSSING) extra.push("level crossing");
    if (tr.mask[t]) extra.push("one way, closed " + SV.ribiText(tr.mask[t]));
    out.push("<div><b>" + esc(titleOf(str(w.waytype, "track"))) + "</b> " + esc(SV.ribiText(tr.ribi[t])) + ', <span class="k">' + tr.speed[t] + " km/h</span>" +
      (extra.length ? ", " + esc(extra.join(", ")) : "") + ' <span class="k">' + esc(str(w.name)) + "</span></div>");
    if (tr.res[t]) {
      var c = SV.X.convoy[tr.res[t]];
      out.push('<div><span class="swatch" style="background:' + SV.convoyColor(tr.res[t]) + '"></span>held by ' + esc(c ? str(c.name) : "#" + tr.res[t]) + "</div>");
    }
  });
  var sg = tr ? tr.sigAt.get(x * 65536 + y) : null;
  arr(sg).forEach(function (g) {
    if (zFilter && !zFilter(g.z)) return;
    var st = ["red", "green", "next red"][g.state] || "";
    out.push("<div><b>" + esc(titleOf(str(g.sign.kind, "signal"))) + "</b>" + (g.sign.autoblock ? " (autoblock)" : "") +
      " for trains leaving " + esc(SV.ribiText(g.obeys) || "-") + (st && g.sign.kind !== "one_way" ? ", " + st : "") +
      ' <span class="k">' + esc(str(g.sign.name)) + "</span></div>");
  });
  arr(SV.X.stopAt[x + "," + y]).forEach(function (id) { out.push('<div class="k">Stop: ' + esc(SV.shortStop(id)) + "</div>"); });
  return out.length ? '<div class="k mono">' + x + ", " + y + "</div>" + out.join("") : "";
};
