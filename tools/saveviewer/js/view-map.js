/* Simutrans save viewer: the map. The real track (tracks section) as a picture when far out and tile by tile close
   up, with signals and reservations from close up; lines as straight lines between their schedule entries (or along
   the track for a chosen line); stops, towns and trains. Routes: #map, #map/line/ID, #map/stop/ID, #map/convoy/ID,
   #map/@X,Y. */
"use strict";

SV.trackImage = null;   /* the whole track net at half a pixel per tile, built once per file */
function trackImage() {
  var tr = SV.X.tracks;
  if (!tr) return null;
  if (SV.trackImage && SV.trackImage.tr === tr && SV.trackImage.dark === isDark()) return SV.trackImage;
  var mp = obj(SV.D.meta.map), W = Math.ceil(num(mp.width, 4096) / 2), H = Math.ceil(num(mp.height, 4096) / 2);
  var c = document.createElement("canvas");
  c.width = W; c.height = H;
  var ctx = c.getContext("2d"), img = ctx.createImageData(W, H), d = img.data;
  var rail = hexRGB(cssVar("--track-e")), tram = hexRGB(cssVar("--tram"));
  for (var i = 0; i < tr.n; i++) {
    var x = tr.x[i] >> 1, y = tr.y[i] >> 1;
    if (x >= W || y >= H || x < 0 || y < 0) continue;
    var o = (y * W + x) * 4, col = tr.tram[i] ? tram : rail;
    if (d[o + 3] && tr.tram[i]) continue;
    d[o] = col[0]; d[o + 1] = col[1]; d[o + 2] = col[2]; d[o + 3] = 255;
  }
  ctx.putImageData(img, 0, 0);
  SV.trackImage = { tr: tr, canvas: c, dark: isDark() };
  return SV.trackImage;
}
function hexRGB(h) {
  h = h.replace("#", "");
  if (h.length === 3) h = h.replace(/(.)/g, "$1$1");
  return [parseInt(h.slice(0, 2), 16) || 0, parseInt(h.slice(2, 4), 16) || 0, parseInt(h.slice(4, 6), 16) || 0];
}

SV.VIEWS.map = function (host, sub) {
  host.className = "main nopad";
  var X = SV.X, D = SV.D;
  var f = SV.filters.map || (SV.filters.map = { types: null, track: true, routes: true, stops: true, towns: true, trains: true, signals: true, res: true, view: null, focus: null });
  var used = {};
  arr(D.lines).forEach(function (l) { used[str(l.type, "other")] = 1; });
  var typeList = SV.LINE_TYPES.filter(function (t) { return used[t]; });
  if (!f.types) { f.types = {}; typeList.forEach(function (t) { f.types[t] = t !== "road"; }); }

  /* what the route asks for */
  var focusLine = null, focusStop = null, focusConvoy = null, at = null, focusSet = {}, focusB = null;
  if (sub) {
    var p = sub.split("/");
    if (p[0] === "line") focusLine = X.line[p[1]] || null;
    else if (p[0] === "bline" && X.bline[p[1]]) { focusB = X.bline[p[1]]; focusLine = focusB.lines[0]; }
    else if (p[0] === "stop") focusStop = X.stop[p[1]] || null;
    else if (p[0] === "convoy") focusConvoy = X.convoy[p[1]] || null;
    else if (p[0].charAt(0) === "@") { var q = p[0].slice(1).split(","); at = { x: +q[0], y: +q[1] }; }
  }

  var root = el("div", "maproot");
  var bar = el("div", "mapbar");
  var hasTracks = !!X.tracks;
  var bh = '<span class="grp"><span class="dim">Lines</span>';
  typeList.forEach(function (t) {
    bh += '<label><input type="checkbox" data-type="' + t + '"' + (f.types[t] ? " checked" : "") + '><span class="swatch" style="background:var(--t-' + t + ')"></span>' + esc(titleOf(t)) + "</label>";
  });
  bh += "</span><span class=\"grp\">";
  if (hasTracks) bh += '<label><input type="checkbox" data-flag="track"' + (f.track ? " checked" : "") + ">Track</label>";
  bh += '<label><input type="checkbox" data-flag="routes"' + (f.routes ? " checked" : "") + ">Line routes</label>";
  bh += '<label><input type="checkbox" data-flag="stops"' + (f.stops ? " checked" : "") + ">Stops</label>";
  bh += '<label><input type="checkbox" data-flag="towns"' + (f.towns ? " checked" : "") + ">Towns</label>";
  bh += '<label><input type="checkbox" data-flag="trains"' + (f.trains ? " checked" : "") + ">Trains</label>";
  if (hasTracks) bh += '<label><input type="checkbox" data-flag="signals"' + (f.signals ? " checked" : "") + ">Signals</label>" +
    '<label><input type="checkbox" data-flag="res"' + (f.res ? " checked" : "") + ">Reserved</label>";
  bh += '</span><button class="btn" data-act="fit">Whole network</button>' + (focusLine || focusStop || focusConvoy ? '<a class="btn" href="#map">Clear focus</a>' : "") +
    '<span class="hint">Drag, wheel to zoom; close up the track shows signals and which train holds it</span>';
  bar.innerHTML = bh;
  root.appendChild(bar);
  var holder = el("div", "mapholder");
  root.appendChild(holder);
  host.appendChild(root);

  var mp = obj(D.meta.map), mapW = num(mp.width, 0), mapH = num(mp.height, 0);
  /* the built part of the map: where the stops are */
  var bb = { x0: 1e9, y0: 1e9, x1: -1e9, y1: -1e9 };
  arr(D.stops).forEach(function (s) { var p = obj(s.pos); if (typeof p.x === "number") { bb.x0 = Math.min(bb.x0, p.x); bb.y0 = Math.min(bb.y0, p.y); bb.x1 = Math.max(bb.x1, p.x); bb.y1 = Math.max(bb.y1, p.y); } });
  if (!mapW || !mapH) {
    arr(D.stops).forEach(function (s) { mapW = Math.max(mapW, num(obj(s.pos).x) + 8); mapH = Math.max(mapH, num(obj(s.pos).y) + 8); });
  }
  /* straight routes per line, and buckets for hovering stops */
  var polys = [];
  arr(D.lines).forEach(function (l) {
    var pts = [];
    arr(obj(l.schedule).entries).forEach(function (e) { var p = obj(e).pos; if (p && typeof p.x === "number") pts.push([p.x + 0.5, p.y + 0.5]); });
    if (pts.length > 1) polys.push({ line: l, type: str(l.type, "other"), pts: pts, color: SV.lineColor(l.id) });
  });
  var stopB = new Map();
  arr(D.stops).forEach(function (s) {
    var p = obj(s.pos);
    if (typeof p.x !== "number") return;
    var k = Math.floor(p.x / 32) * 4096 + Math.floor(p.y / 32);
    var b = stopB.get(k); if (b) b.push(s); else stopB.set(k, [s]);
  });
  var towns = arr(D.cities).filter(function (c) { return typeof obj(c.pos).x === "number"; }).sort(function (a, b) { return num(b.population) - num(a.population); });
  var convoys = arr(D.convoys).filter(function (c) { return typeof obj(c.pos).x === "number" && str(c.state) !== "in_depot"; });
  var focusTiles = null;
  (focusB ? focusB.lines : focusLine ? [focusLine] : []).forEach(function (l) {
    focusSet[l.id] = 1;
    var lt = SV.lineTrackTiles(l);
    if (lt) { focusTiles = focusTiles || {}; lt.tiles.forEach(function (t) { focusTiles[t] = SV.lineColor(l.id); }); }
  });

  var view = f.view || (f.view = { scale: 0, ox: 0, oy: 0 });
  var cv = SV.canvasView(holder, {
    view: view, minScale: 0.04, maxScale: 70,
    paint: function (ctx, v) {
      var C = SV.trackColors();
      ctx.fillStyle = cssVar("--map-bg"); ctx.fillRect(0, 0, v.w, v.h);
      ctx.fillStyle = C.land; ctx.fillRect(v.sx(0), v.sy(0), mapW * v.scale, mapH * v.scale);
      var bx0 = Math.floor(v.wx(0)) - 1, by0 = Math.floor(v.wy(0)) - 1, bx1 = Math.ceil(v.wx(v.w)) + 1, by1 = Math.ceil(v.wy(v.h)) + 1;
      var dimOthers = !!focusLine;
      /* track */
      if (f.track && hasTracks) {
        if (v.scale < 2.5) {
          var im = trackImage();
          if (im) {
            ctx.globalAlpha = dimOthers ? 0.35 : 0.9;
            ctx.imageSmoothingEnabled = v.scale < 2;
            ctx.drawImage(im.canvas, v.sx(0), v.sy(0), im.canvas.width * 2 * v.scale, im.canvas.height * 2 * v.scale);
            ctx.globalAlpha = 1;
          }
          if (focusTiles) {
            ctx.fillStyle = SV.lineColor(focusLine.id);
            Object.keys(focusTiles).forEach(function (t) { var tr = X.tracks; ctx.fillRect(v.sx(tr.x[t]) - 1, v.sy(tr.y[t]) - 1, Math.max(2.5, v.scale), Math.max(2.5, v.scale)); });
          }
        } else {
          var tiles = SV.tilesInBox(bx0, by0, bx1, by1);
          SV.drawTracks(ctx, v, tiles, { colors: C, res: f.res, detail: true, highlight: focusTiles, alpha: dimOthers ? function (t) { return focusTiles && focusTiles[t] ? 1 : 0.4; } : null });
          if (f.signals) SV.drawSignals(ctx, v, bx0, by0, bx1, by1, { colors: C });
        }
      }
      /* line routes */
      if (f.routes) {
        ctx.lineJoin = "round"; ctx.lineCap = "round";
        polys.forEach(function (p) {
          var foc = focusLine && focusSet[p.line.id];
          if (!foc && (!f.types[p.type] || (focusLine && !foc))) return;
          if (!foc && f.track && hasTracks && v.scale >= 2.5) return;   /* the real track says it better close up */
          if (foc && focusTiles && v.scale >= 0.3) return;     /* drawn along its track already */
          ctx.strokeStyle = foc ? p.color : cssVar("--t-" + (SV.TYPES.indexOf(p.type) >= 0 ? p.type : "other"));
          ctx.globalAlpha = foc ? 1 : (f.track && hasTracks ? 0.35 : 0.6);
          ctx.lineWidth = foc ? 4 : Math.max(0.8, Math.min(2, v.scale * 0.8));
          ctx.beginPath();
          ctx.moveTo(v.sx(p.pts[0][0]), v.sy(p.pts[0][1]));
          for (var i = 1; i < p.pts.length; i++) ctx.lineTo(v.sx(p.pts[i][0]), v.sy(p.pts[i][1]));
          ctx.stroke();
        });
        ctx.globalAlpha = 1;
      }
      /* towns, biggest first, no overlaps */
      var boxes = [];
      function free(x, y, w, h) {
        for (var i = 0; i < boxes.length; i++) { var b = boxes[i]; if (x < b[0] + b[2] && x + w > b[0] && y < b[1] + b[3] && y + h > b[1]) return false; }
        boxes.push([x, y, w, h]); return true;
      }
      if (f.towns) {
        ctx.textAlign = "center"; ctx.textBaseline = "middle";
        var minPop = v.scale < 0.12 ? 80000 : v.scale < 0.25 ? 20000 : v.scale < 0.6 ? 4000 : 0;
        towns.forEach(function (c) {
          if (num(c.population) < minPop) return;
          var x = v.sx(obj(c.pos).x), y = v.sy(obj(c.pos).y);
          if (x < -80 || y < -20 || x > v.w + 80 || y > v.h + 20) return;
          var big = num(c.population) >= 50000;
          ctx.font = (big ? "650 13px" : "500 11.5px") + " system-ui, sans-serif";
          var t = str(c.name), w = ctx.measureText(t).width + 6;
          if (!free(x - w / 2, y - 9, w, 18)) return;
          ctx.lineWidth = 3.5; ctx.strokeStyle = C.land; ctx.strokeText(t, x, y);
          ctx.fillStyle = C.text; ctx.fillText(t, x, y);
        });
      }
      /* stops */
      if (f.stops && v.scale >= 0.9) {
        var side = Math.max(3, Math.min(9, v.scale * 0.8));
        ctx.font = "11px system-ui, sans-serif"; ctx.textAlign = "left"; ctx.textBaseline = "middle";
        for (var gx = Math.floor(bx0 / 32); gx <= Math.floor(bx1 / 32); gx++) for (var gy = Math.floor(by0 / 32); gy <= Math.floor(by1 / 32); gy++) {
          arr(stopB.get(gx * 4096 + gy)).forEach(function (s) {
            var rail = arr(s.station_types).indexOf("rail") >= 0;
            if (v.scale < 3 && !rail) return;
            var p = obj(s.pos), x = v.sx(p.x + 0.5), y = v.sy(p.y + 0.5);
            ctx.fillStyle = C.panel; ctx.strokeStyle = C.text; ctx.lineWidth = rail ? 1.6 : 1;
            ctx.fillRect(x - side / 2, y - side / 2, side, side); ctx.strokeRect(x - side / 2, y - side / 2, side, side);
            if ((rail && v.scale >= 3) || v.scale >= 9) {
              var t = SV.shortStop(s.id), w = ctx.measureText(t).width;
              if (free(x + side, y - 7, w + 4, 14)) { ctx.lineWidth = 3; ctx.strokeStyle = C.land; ctx.strokeText(t, x + side + 2, y); ctx.fillStyle = C.text; ctx.fillText(t, x + side + 2, y); }
            }
          });
        }
      }
      if (f.trains) {
        var list = convoys.filter(function (c) {
          var l = has(c.line_id) ? X.line[c.line_id] : null;
          if (focusLine) return !!l && !!focusSet[l.id];
          if (focusConvoy && c === focusConvoy) return true;
          return (!l || f.types[str(l.type, "other")]) && (v.scale >= 1.5 || SV.convoyStuck(c));
        });
        SV.drawConvoys(ctx, v, list, { colors: C });
        if (focusConvoy) {
          var fp = obj(focusConvoy.pos);
          ctx.strokeStyle = C.red; ctx.lineWidth = 2;
          ctx.beginPath(); ctx.arc(v.sx(fp.x + 0.5), v.sy(fp.y + 0.5), 16, 0, 7); ctx.stroke();
        }
      }
      if (focusStop) {
        var sp = obj(focusStop.pos);
        ctx.strokeStyle = C.red; ctx.lineWidth = 2;
        ctx.beginPath(); ctx.arc(v.sx(sp.x + 0.5), v.sy(sp.y + 0.5), 14, 0, 7); ctx.stroke();
      }
    },
    hit: function (px, py, v) {
      var wx = v.wx(px), wy = v.wy(py);
      if (f.trains) {
        for (var i = 0; i < convoys.length; i++) {
          var c = convoys[i], p = obj(c.pos);
          if (Math.abs(v.sx(p.x + 0.5) - px) < 9 && Math.abs(v.sy(p.y + 0.5) - py) < 8 && (v.scale >= 1.5 || SV.convoyStuck(c))) {
            return { tip: "<b>" + esc(str(c.name)) + "</b><br>" + stateBadge(c.state) + " " + SV.convoyNotes(c), href: "#convoy/" + c.id };
          }
        }
      }
      if (f.stops && v.scale >= 0.9) {
        var best = null, bd = 9;
        for (var gx = Math.floor(wx / 32) - 1; gx <= Math.floor(wx / 32) + 1; gx++) for (var gy = Math.floor(wy / 32) - 1; gy <= Math.floor(wy / 32) + 1; gy++) {
          arr(stopB.get(gx * 4096 + gy)).forEach(function (s) {
            var p = obj(s.pos), d = Math.max(Math.abs(v.sx(p.x + 0.5) - px), Math.abs(v.sy(p.y + 0.5) - py));
            if (d < bd) { bd = d; best = s; }
          });
        }
        if (best) return { tip: "<b>" + esc(SV.shortStop(best.id)) + "</b><br>" + arr(X.linesOfStop[best.id]).slice(0, 12).map(function (id) { return SV.lineChip(id, { nolink: true }); }).join(" "), href: "#stop/" + best.id };
      }
      if (hasTracks && v.scale >= 6) {
        var t = SV.tileTip(Math.floor(wx), Math.floor(wy));
        if (t) return { tip: t };
      }
      if (f.routes && v.scale < 6) {
        var bl = null, bdist = 5;
        polys.forEach(function (p) {
          if (!f.types[p.type] && !focusSet[p.line.id]) return;
          if (focusLine && !focusSet[p.line.id]) return;
          for (var j = 1; j < p.pts.length; j++) {
            var dd = segDist(px, py, v.sx(p.pts[j - 1][0]), v.sy(p.pts[j - 1][1]), v.sx(p.pts[j][0]), v.sy(p.pts[j][1]));
            if (dd < bdist) { bdist = dd; bl = p.line; }
          }
        });
        if (bl) { var bg = X.blineOf[bl.id]; return { tip: SV.lineChip(bl.id, { nolink: true }) + " " + (bg && bg.dirs.length ? esc(SV.blineTitle(bg)) : esc(str(bl.name))),
          href: bg && bg.dirs.length ? "#map/bline/" + encodeURIComponent(bg.key) : "#map/line/" + bl.id }; }
      }
      return null;
    }
  });
  bar.addEventListener("change", function (ev) {
    var t = ev.target.getAttribute("data-type");
    if (t) { f.types[t] = ev.target.checked; cv.draw(); return; }
    var fl = ev.target.getAttribute("data-flag");
    if (fl) { f[fl] = ev.target.checked; cv.draw(); }
  });
  function fitAll() { if (bb.x0 <= bb.x1) cv.fit(bb.x0 - 20, bb.y0 - 20, bb.x1 + 20, bb.y1 + 20, 0.02); else cv.fit(0, 0, mapW, mapH, 0.02); }
  bar.querySelector('[data-act="fit"]').addEventListener("click", fitAll);

  if (focusLine) {
    var x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
    (focusB ? focusB.lines : [focusLine]).forEach(function (fl) {
      arr(obj(fl.schedule).entries).forEach(function (e) { var p = obj(e.pos); if (typeof p.x === "number") { x0 = Math.min(x0, p.x); y0 = Math.min(y0, p.y); x1 = Math.max(x1, p.x); y1 = Math.max(y1, p.y); } });
    });
    cv.fit(x0 - 4, y0 - 4, x1 + 5, y1 + 5);
    var side = focusB ? el("div", "mapside", "<h3>" + SV.blineChip(focusB) + " " + SV.blineLink(focusB) + "</h3>" +
      '<div class="dim">' + plural(SV.blineConvoys(focusB).length, "train") + ", " + plural(focusB.lines.length, "game line") + "</div>")
      : el("div", "mapside", "<h3>" + SV.lineChip(focusLine.id) + " " + esc(str(focusLine.name)) + "</h3>" +
      '<div class="dim">' + plural(arr(focusLine.convoy_ids).length, "convoy") + ", " + plural(SV.lineStopCount(focusLine), "stop") + '</div><div style="margin-top:6px"><a href="#line/' + focusLine.id + '">Open the game line</a></div>');
    holder.appendChild(side);
  } else if (focusStop) cv.center(obj(focusStop.pos).x + 0.5, obj(focusStop.pos).y + 0.5, 14);
  else if (focusConvoy) cv.center(obj(focusConvoy.pos).x + 0.5, obj(focusConvoy.pos).y + 0.5, 20);
  else if (at) cv.center(at.x + 0.5, at.y + 0.5, 12);
  else if (!(view.scale > 0)) fitAll();
  else cv.draw();
  html(holder, "").remove();
  var leg = el("div", "maplegend", '<span><i style="background:var(--s-critical)"></i>ring: train stuck a month or more</span><span><i style="background:var(--s-warning)"></i>ring: train waiting</span>' +
    "<span>trains are coloured by line; far out only stuck trains show</span>");
  holder.appendChild(leg);
};
function segDist(px, py, ax, ay, bx, by) {
  var dx = bx - ax, dy = by - ay, len = dx * dx + dy * dy;
  var t = len ? Math.max(0, Math.min(1, ((px - ax) * dx + (py - ay) * dy) / len)) : 0;
  return Math.hypot(px - ax - t * dx, py - ay - t * dy);
}
