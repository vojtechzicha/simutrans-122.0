/* Simutrans save viewer: the live game. When the running game serves this page (network/live_server.h, the address
   http://localhost:13390/), the viewer
   - loads a snapshot: the whole export, which the game builds in slices while it runs on (api/snapshot/start,
     api/info for the progress, api/snapshot.json),
   - keeps the clock, the trains' positions, states and delays current (api/live, every 2 s), redrawing the maps,
   - shows the stops' departure boards live (api/stop?id=N, every 2 s),
   - has a full-screen board page, #board/ID (and #board to choose a stop), for a second screen or a tablet; it needs
     no snapshot, so it opens at once. From a file, the same page shows the boards as saved. */
"use strict";

SV.LIVE = null;        // { info, now (the date object), paused, generation of the snapshot, lost, stale }
SV.liveHooks = [];     // redraws after each update: the maps register theirs (SV.canvasView), cleared on every render

SV.liveGet = function (path) {
  return fetch(path, { cache: "no-store" }).then(function (r) {
    if (!r.ok) throw new Error("the game answered " + r.status);
    return r.json();
  });
};
SV.liveCal = function () { return obj(obj(SV.LIVE && SV.LIVE.now).calendar); };
SV.liveMinuteOfDay = function (date) { var c = obj(obj(date).calendar); return num(c.hour) * 60 + num(c.minute); };

/* is this page served by a running game? Then load from it */
SV.liveInit = function () {
  if (!/^https?:$/.test(location.protocol)) return;
  SV.liveGet("api/info").then(function (info) {
    if (!info || !info.live) return;
    SV.LIVE = { info: info, now: obj(info.now).date, paused: obj(info.now).paused, generation: 0, ticks: 0 };
    document.body.classList.add("live");
    var drop = document.getElementById("drop");
    drop.querySelector("h1").textContent = "Simutrans live viewer";
    drop.querySelector("p").textContent = "Connected to the running game" + (str(info.save) ? " (" + str(info.save).replace(/^.*[\\/]/, "") + ")" : "") + ".";
    document.getElementById("btn-pick").hidden = true;
    var make = drop.querySelector("p.faint");
    if (make) make.hidden = true;
    if (SV.kioskRoute()) SV.kiosk();
    else SV.liveLoad(false);
    setInterval(SV.liveTick, 2000);
  }).catch(function () {});
};

/* the snapshot: the game's last one if it is of this game, else a new one (force: always a new one) */
SV.liveLoad = function (force) {
  var started = false, shown = !!SV.D;
  function status(t, pct) {
    if (shown) { SV.liveStatus(t); return; }
    var p = document.getElementById("loadprog");
    p.innerHTML = esc(t) + (has(pct) ? '<div class="livebar-prog"><div style="width:' + Math.max(2, pct) + '%"></div></div>' : "") +
      '<div class="faint" style="margin-top:10px">The departure boards need no snapshot: <a href="#board">open a live board</a></div>';
  }
  function step() {
    var s = SV.LIVE.info.snapshot || {};
    if (!started && (force || s.state === "none" || s.state === "failed" || (s.state === "ready" && SV.LIVE.info.generation !== SV.LIVE.generation && SV.D))) {
      started = true;
      return SV.liveGet("api/snapshot/start").then(after);
    }
    if (s.state === "ready") return fetchSnapshot();
    if (s.state === "failed") { status("The game could not build the snapshot (out of memory?)."); return; }
    status("The game builds a snapshot while it runs on: " + num(s.progress) + " %", num(s.progress));
    setTimeout(function () { SV.liveGet("api/info").then(after).catch(lost); }, 600);
  }
  function after(info) { SV.LIVE.info = info; SV.LIVE.now = obj(info.now).date; step(); }
  function lost(e) { status("The game does not answer (" + e.message + "). Is it still running?"); }
  function fetchSnapshot() {
    var info = SV.LIVE.info;
    status("Fetching the snapshot (" + fmtCompact(num(info.snapshot.size)) + "B compressed) …", 100);
    fetch("api/snapshot.json", { cache: "no-store" }).then(function (r) {
      if (!r.ok) throw new Error("the game answered " + r.status);
      return r.text();
    }).then(function (t) {
      setTimeout(function () {
        try {
          SV.LIVE.generation = info.generation;
          SV.LIVE.snapMinutes = num(info.snapshot.minutes);
          SV.LIVE.stale = false;
          SV.liveStatus("");
          SV.loadJSON(t, str(info.save));
        } catch (e) { console.error(e); SV.showLoadError(e.message); }
      }, 20);
    }).catch(lost);
  }
  if (shown) SV.liveStatus("Asking the game for a new snapshot …");
  SV.liveGet("api/info").then(after).catch(lost);
};

/* every 2 s: the clock, the trains (when a map or a train is shown), the boards on screen */
SV.liveTick = function () {
  if (!SV.LIVE || document.hidden) return;
  SV.LIVE.ticks++;
  if (SV.kioskOn) return;   // the board page asks for its own stop
  if (!SV.D) return;
  var r = SV.route || {};
  var convoys = SV.liveHooks.length > 0 || r.view === "convoy" || r.view === "convoys";
  if (SV.LIVE.busy) return;   // the game has not answered the last one yet (an autosave, a slow frame)
  SV.LIVE.busy = true;
  SV.liveGet("api/live" + (convoys ? "?convoys=1" : "")).then(function (d) {
    SV.LIVE.busy = false;
    SV.LIVE.now = d.date; SV.LIVE.paused = d.paused; SV.LIVE.lost = false;
    if (d.convoys) SV.liveApplyConvoys(d.convoys);
    SV.liveTop();
    SV.liveHooks.slice().forEach(function (f) { try { f(); } catch (e) { console.error(e); } });
  }).catch(function () { SV.LIVE.busy = false; SV.LIVE.lost = true; SV.liveTop(); });
  if (SV.LIVE.ticks % 5 === 0) {
    SV.liveGet("api/info").then(function (info) {
      SV.LIVE.info = info;
      SV.LIVE.stale = info.generation !== SV.LIVE.generation;
      SV.liveTop();
    }).catch(function () {});
  }
};

/* api/live convoys: [id, x, y, z, state, schedule entry, running late, departure delay (-1 none), loaded, load %] */
SV.liveApplyConvoys = function (list) {
  list.forEach(function (a) {
    var c = SV.X.convoy[a[0]];
    if (!c) return;
    if (c.state !== a[4]) delete c.waiting_for;   // what it waited for in the snapshot is over
    c.pos = { x: a[1], y: a[2], z: a[3] };
    c.state = a[4];
    c.schedule_entry = a[5] < 0 ? null : a[5];
    c.running_late = a[6];
    c.departure_delay = a[7] < 0 ? null : a[7];
    c.total_loaded = a[8];
    c.loading_level = a[9];
  });
};

/* the live part of the top bar: the game's clock now, the snapshot's age, Refresh */
SV.liveTop = function () {
  var bar = document.getElementById("livebar");
  if (!bar || !SV.LIVE) return;
  var L = SV.LIVE, c = SV.liveCal(), h = '<span class="livedot' + (L.lost ? " lost" : "") + '"></span>';
  if (L.lost) h += '<span class="clock">the game does not answer</span>';
  else h += '<span class="clock" title="The game\'s clock now">' + esc(calendarText(L.now)) + (L.paused ? " (paused)" : "") + "</span>";
  if (SV.D) {
    var age = c.year && L.snapMinutes ? num(c.minutes) - L.snapMinutes : null;
    h += '<span class="sep">·</span><span title="Lines, stops, statistics and diagnostics are from the snapshot; the clock, trains and boards are live">snapshot ' +
      (has(age) ? (age < 1 ? "now" : age < 120 ? age + " game min ago" : fmtClock(L.snapMinutes % 1440, false)) : "") + "</span>" +
      (L.stale ? ' <b class="bad">another game is loaded</b>' : "") +
      ' <button class="btn small" id="liverefresh">' + (L.stale ? "Load it" : "Refresh") + "</button>";
  }
  bar.innerHTML = h;
};
SV.liveStatus = function (t) {
  var bar = document.getElementById("livestatus");
  if (bar) { bar.textContent = t; bar.hidden = !t; }
};
document.addEventListener("click", function (ev) {
  if (ev.target && ev.target.id === "liverefresh") SV.liveLoad(true);
});

/* a stop's boards, live: rendered now and every 2 s while shown */
SV.liveBoards = function (host, id, limit, opt) {
  opt = opt || {};
  var wrap = el("div", "boardcols");
  host.appendChild(wrap);
  var last = null, timer = null, gone = false;
  function draw(d) {
    if (gone) return;
    last = d;
    var cal = obj(obj(d.date).calendar), now = SV.liveMinuteOfDay(d.date);
    var kinds = SV.BOARD_KINDS.filter(function (k) { return obj(d.boards)[k.id]; });
    wrap.innerHTML = "";
    if (!kinds.length) { html(wrap, '<div class="empty">This stop has no passenger board.</div>'); return; }
    kinds.forEach(function (k) {
      var rows = SV.boardRows(d.boards, k.id, cal);
      var tracks = rows.some(function (r) { return r.platform; });
      renderBoard(wrap, limit ? rows.slice(0, limit) : rows, k.id, { title: opt.titles === false ? "" : k.label, clock: pad2(num(cal.hour)) + ":" + pad2(num(cal.minute)),
        tracks: tracks, relative: true, saved: true, now: now, empty: "Nothing on this board." });
    });
  }
  var busy = false;
  function load() {
    if (gone || busy || document.hidden) return;
    busy = true;
    SV.liveGet("api/stop?id=" + id).then(function (d) { busy = false; draw(d); }).catch(function () {
      busy = false;
      if (!last) html(wrap, '<div class="empty">The game does not answer.</div>');
    });
  }
  load();
  timer = setInterval(load, 2000);
  SV.cleanup.push(function () { gone = true; clearInterval(timer); });
  return wrap;
};

/* ------------------------------------------------------------ the full-screen board page */

SV.kioskOn = false;
SV.kioskRoute = function () {
  var m = /^#board(?:\/(\d+))?/.exec(location.hash);
  return m ? { id: m[1] ? +m[1] : null } : null;
};
SV.kioskStop = [];   // cleanups of the board page
SV.kiosk = function () {
  var r = SV.kioskRoute();
  if (!r) return;
  SV.kioskStop.forEach(function (f) { try { f(); } catch (e) {} });
  SV.kioskStop = [];
  SV.kioskOn = true;
  var k = document.getElementById("kiosk");
  document.body.classList.add("kiosk");
  document.getElementById("loader").hidden = true;
  document.getElementById("app").hidden = true;
  k.hidden = false;
  k.innerHTML = "";
  if (r.id) kioskBoard(k, r.id);
  else kioskPicker(k);
};
SV.kioskLeave = function () {
  SV.kioskStop.forEach(function (f) { try { f(); } catch (e) {} });
  SV.kioskStop = [];
  SV.kioskOn = false;
  document.body.classList.remove("kiosk");
  document.getElementById("kiosk").hidden = true;
  if (SV.D) { document.getElementById("app").hidden = false; SV.onHash(); }
  else {
    document.getElementById("loader").hidden = false;
    if (SV.LIVE) SV.liveLoad(false);
  }
};
window.addEventListener("hashchange", function () {
  if (SV.kioskRoute()) SV.kiosk();
  else if (SV.kioskOn) SV.kioskLeave();
});

/* a stop's name without its line codes: "Praha-Bubny [S4, S5] <090> / Praha, Vltavská [C]" -> "Praha-Bubny / Praha,
   Vltavská"; round brackets only when they hold codes ("(Ex1,Ex4,RJ1)"), not words ("(Mosty koło Jabłonkowa)") */
SV.plainStopName = function (n) {
  return str(n).replace(/\s*(\[[^\]]*\]|<[^>]*>|\{[^}]*\})/g, "")
    .replace(/\s*\(\s*[A-Za-z]{0,4}\d*[a-z]?(\s*,\s*[A-Za-z]{0,4}\d*[a-z]?)*\s*\)/g, function (m) { return /[A-Za-z0-9]/.test(m) ? "" : m; })
    .replace(/\s+/g, " ").trim();
};

function kioskBoard(k, id) {
  var head = el("div", "kiosk-head"), body = el("div", "kiosk-body");
  k.appendChild(head); k.appendChild(body);
  var gone = false, last = null, timer = null;
  SV.kioskStop.push(function () { gone = true; clearInterval(timer); });
  var back = SV.D ? '<a href="#stop/' + id + '">Stop page</a>' : "";
  function frame(name, date, note) {
    var c = obj(obj(date).calendar);
    head.innerHTML = '<div class="kiosk-name">' + esc(SV.plainStopName(name)) + '</div><div class="kiosk-side"><div class="kiosk-clock">' +
      (c.year ? pad2(num(c.hour)) + ":" + pad2(num(c.minute)) : "") + '</div><div class="kiosk-links">' +
      (note ? '<span class="bad">' + esc(note) + "</span> " : "") + back + ' <a href="#board">Other stop</a></div></div>';
  }
  function draw(d, note) {
    if (gone) return;
    last = d;
    var cal = obj(obj(d.date).calendar), now = SV.liveMinuteOfDay(d.date);
    frame(str(d.name), d.date, note);
    var kinds = SV.BOARD_KINDS.filter(function (x) { return obj(d.boards)[x.id]; });
    body.innerHTML = "";
    body.className = "kiosk-body n" + kinds.length;
    if (!kinds.length) { html(body, '<div class="empty">This stop has no passenger board.</div>'); return; }
    kinds.forEach(function (x) {
      var rows = SV.boardRows(d.boards, x.id, cal);
      renderBoard(body, rows.slice(0, 18), x.id, { title: x.label, clock: "", tracks: rows.some(function (r) { return r.platform; }),
        relative: true, saved: true, now: now, empty: "Nothing on this board." });
    });
  }
  if (!SV.LIVE) {
    var s = SV.D && SV.X.stop[id];
    if (!s) { frame("No such stop", null); return; }
    draw({ name: s.name, date: SV.D.meta.date, boards: s.boards || {} }, s.boards ? "as saved" : "this export has no boards");
    return;
  }
  var busy = false;
  function load() {
    if (gone || busy || document.hidden) return;
    busy = true;
    SV.liveGet("api/stop?id=" + id).then(function (d) {
      busy = false;
      if (!has(d.id)) { frame("No such stop", d.date); body.innerHTML = ""; return; }
      draw(d);
    }).catch(function () { busy = false; if (last) draw(last, "the game does not answer"); else frame("The game does not answer", null); });
  }
  load();
  timer = setInterval(load, 2000);
}

function kioskPicker(k) {
  html(k, '<div class="kiosk-head"><div class="kiosk-name">Departure boards</div><div class="kiosk-side"><div class="kiosk-links">' +
    (SV.D ? '<a href="#overview">Viewer</a>' : SV.LIVE ? '<a href="#overview">Load the whole viewer</a>' : "") + "</div></div></div>");
  var box = el("input", "kiosk-search");
  box.type = "search"; box.placeholder = "Stop name"; box.autocomplete = "off";
  var list = el("div", "kiosk-list");
  k.appendChild(box); k.appendChild(list);
  var stops = [];
  function show() {
    var q = fold(box.value).trim(), parts = q ? q.split(/\s+/) : [];
    var hit = stops.filter(function (s) { return parts.every(function (p) { return s.f.indexOf(p) >= 0; }); }).slice(0, 120);
    list.innerHTML = hit.map(function (s) {
      return '<a href="#board/' + s.id + '"><span>' + esc(SV.plainStopName(s.name)) + '</span><span class="faint">' + (s.kinds & 1 ? "trains" : "") +
        (s.kinds === 3 ? ", " : "") + (s.kinds & 2 ? "buses, trams" : "") + "</span></a>";
    }).join("") || '<div class="empty">' + (stops.length ? "Nothing found." : "Loading …") + "</div>";
  }
  box.addEventListener("input", show);
  setTimeout(function () { box.focus(); }, 30);
  if (SV.LIVE) {
    SV.liveGet("api/stops").then(function (d) {
      stops = arr(d.stops).map(function (a) { return { id: a[0], name: a[1], kinds: a[2], f: fold(a[1]) }; });
      stops.sort(function (a, b) { return a.name.localeCompare(b.name); });
      show();
    }).catch(function () { list.innerHTML = '<div class="empty">The game does not answer.</div>'; });
  } else if (SV.D) {
    stops = arr(SV.D.stops).filter(function (s) { return s.boards && (arr(s.boards.trains).length || arr(s.boards.others).length); })
      .map(function (s) { return { id: s.id, name: str(s.name), kinds: (s.boards.trains ? 1 : 0) | (s.boards.others ? 2 : 0), f: fold(str(s.name)) }; });
    stops.sort(function (a, b) { return a.name.localeCompare(b.name); });
  }
  show();
}
