/* Simutrans save viewer: timetables from the schedules (fork calendar, documentation/fork-features/calendar-timetable.md).
   A timetabled entry has slots every departure_interval minutes at each of departure_offsets, counted from midnight
   each day. An entry without a timetable after one with it has run_time: the minutes from the anchor (the last
   timetabled entry before it) to being ready to leave here, learned by the line's trains or estimated by the game
   (simline_t::estimate_run_times), as the departure boards use them. A trip starts in a slot of the line's first
   timetabled entry and takes, at each later timetabled entry, the first slot it can reach. */
"use strict";

SV.DAY = 1440;

SV.offsetsOf = function (e) {
  e = obj(e);
  var o = arr(e.departure_offsets).length ? arr(e.departure_offsets).slice() : [num(e.departure_offset)];
  return o.sort(function (a, b) { return a - b; });
};
/* the slots of entry e in [from, to) */
SV.slotsIn = function (e, from, to) {
  var I = num(obj(e).departure_interval), out = [];
  if (I <= 0) return out;
  var offs = SV.offsetsOf(e);
  for (var d = Math.floor(from / SV.DAY); d * SV.DAY < to; d++) {
    for (var k = 0; k * I < SV.DAY; k++) {
      for (var j = 0; j < offs.length; j++) {
        var m = k * I + offs[j];
        if (m >= SV.DAY) continue;
        var t = d * SV.DAY + m;
        if (t >= from && t < to) out.push(t);
      }
    }
  }
  return out.sort(function (a, b) { return a - b; });
};
SV.slotAtOrAfter = function (e, t) {
  var s = SV.slotsIn(e, t, t + SV.DAY * 2);
  return s.length ? s[0] : null;
};
/* the game's estimate for driving (simline_t::estimate_run_times): a quarter more than straight across the tiles,
   at three quarters of the average top speed of the line's trains */
SV.driveMinutes = function (l, a, b) {
  var st = obj(SV.D.settings), mpm = num(st.minutes_per_month), bpm = num(st.bits_per_month, 18);
  if (!mpm) return 0;
  var sp = 0, n = 0;
  arr(l.convoy_ids).forEach(function (id) { var c = SV.X.convoy[id]; if (c && num(c.max_speed) > 0) { sp += c.max_speed; n++; } });
  var kmh = n ? sp / n * 0.75 : 50;
  var speed = Math.max(1, Math.floor(kmh * 64 / 5));
  var tiles = Math.floor((Math.abs(a.x - b.x) + Math.abs(a.y - b.y)) * 5 / 4);   /* koord_distance */
  return tiles * 1048576 / speed * mpm / Math.pow(2, bpm);
};

/* trips of a line whose first slot lies in [from, to); cached per line and window */
SV.tripsCache = {};
SV.lineTrips = function (l, from, to) {
  var key = l.id + "/" + from + "/" + to;
  if (SV.tripsCache[key]) return SV.tripsCache[key];
  var en = arr(obj(l.schedule).entries), n = en.length, t0 = -1;
  for (var i = 0; i < n; i++) if (num(en[i].departure_interval) > 0) { t0 = i; break; }
  var res = { t0: t0, trips: [] };
  if (t0 < 0) return (SV.tripsCache[key] = res);
  SV.slotsIn(en[t0], from, to).forEach(function (s) {
    var times = new Array(n), kind = new Array(n);
    times[t0] = s; kind[t0] = "slot";
    var prevT = s, prevPos = obj(en[t0].pos);
    for (var k = 1; k < n; k++) {
      var j = (t0 + k) % n, e = obj(en[j]);
      if (num(e.departure_interval) > 0) {
        var reach = prevT + Math.max(1, Math.round(SV.driveMinutes(l, prevPos, obj(e.pos))));
        times[j] = SV.slotAtOrAfter(e, reach); kind[j] = "slot";
      } else if (e.run_time && has(times[e.run_time.anchor])) {
        times[j] = times[e.run_time.anchor] + num(e.run_time.minutes);
        kind[j] = e.run_time.learned ? "learned" : "estimated";
      } else {
        times[j] = null;
      }
      if (has(times[j])) { prevT = times[j]; prevPos = obj(e.pos); }
    }
    res.trips.push({ times: times, kind: kind, start: s });
  });
  return (SV.tripsCache[key] = res);
};

/* the departures of one entry in [from, to), as the boards time them: its own slots, or the slots of its anchor (the
   last timetabled entry before it) plus the running time from there; [] when neither */
SV.entryTimes = function (l, i, from, to) {
  var en = arr(obj(l.schedule).entries), e = obj(en[i]);
  if (num(e.departure_interval) > 0) return SV.slotsIn(e, from, to).map(function (t) { return { t: t, kind: "slot" }; });
  var r = e.run_time;
  if (!r || !en[r.anchor] || num(en[r.anchor].departure_interval) <= 0) return [];
  var m = num(r.minutes), kind = r.learned ? "learned" : "estimated";
  return SV.slotsIn(en[r.anchor], from - m, to - m).map(function (t) { return { t: t + m, kind: kind }; });
};
/* departures from a stop between from and to: every line entry there */
SV.departuresAt = function (stopId, from, to) {
  var rows = [], untimed = [];
  SV.entriesAt(stopId).forEach(function (x) {
    var st = num(x.e.stop_type);
    var l = x.line;
    var times = SV.hasTimetable(l) ? SV.entryTimes(l, x.idx, from, to) : [];
    if (!times.length && !SV.hasTimetable(l)) { untimed.push(x); return; }
    times.forEach(function (t) {
      rows.push({ line: l, idx: x.idx, e: x.e, time: t.t, kind: t.kind, arrivalOnly: st === 2 || st === 4, hold: st === 5 });
    });
  });
  rows.sort(function (a, b) { return a.time - b.time; });
  return { rows: rows, untimed: untimed };
};

/* the current calendar time in minutes since the epoch day of the export (minute of today) */
SV.nowMinute = function () {
  var c = obj(obj(obj(SV.D.meta).date).calendar);
  return c.year ? num(c.hour) * 60 + num(c.minute) : 0;
};
SV.hasCalendar = function () { return !!obj(obj(obj(SV.D.meta).date).calendar).year && num(obj(SV.D.settings).minutes_per_month) > 0; };

/* clock-face pattern of an entry, e.g. "every 60 min at :14, :44" (timed from the anchor for entries without slots) */
SV.patternText = function (l, i) {
  var en = arr(obj(l.schedule).entries), e = obj(en[i]);
  if (num(e.departure_interval) > 0) {
    var I = e.departure_interval;
    return "every " + I + " min at " + SV.offsetsOf(e).map(function (o) { return minuteMark(o, I); }).join(", ");
  }
  var r = e.run_time;
  if (r && en[r.anchor] && num(en[r.anchor].departure_interval) > 0) {
    var a = en[r.anchor], I2 = a.departure_interval;
    return (r.learned ? "" : "~") + "every " + I2 + " min at " + SV.offsetsOf(a).map(function (o) {
      return minuteMark((o + num(r.minutes)) % SV.DAY, I2);
    }).join(", ");
  }
  return "";
};
function minuteMark(o, I) {
  if (I <= 60 && 60 % I === 0) return ":" + pad2(o % 60);
  return fmtClock(o % SV.DAY, false);
}
