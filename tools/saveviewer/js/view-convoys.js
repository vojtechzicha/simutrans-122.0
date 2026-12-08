/* Simutrans save viewer: convoys list and detail. */
"use strict";

/* what the convoy window shows under the destination (fork): why it waits, or when it leaves */
SV.waitText = function (c, links) {
  var w = obj(c.waiting_for), t = waitReasonText(w, links);
  if (t && w.held_at_platform) return "Held at the platform: " + t;
  return t || departureText(c);
};
function waitReasonText(w, links) {
  var stop = function (id) { return links ? SV.shortStopLink(id) : esc(SV.shortStop(id)); };
  switch (w.reason) {
    case "exit_signal": return "Exit signal red";
    case "passing_train": return "Waiting for " + (links ? SV.convoyLink(w.convoy_id) : esc(str(w.convoy_name, "a train"))) + " to pass";
    case "no_free_track": return "No free track at " + stop(w.halt_id);
    case "last_free_track": return "Keeping the last track at " + stop(w.halt_id) + " free";
    case "station_entry": return "Waiting to enter the station";
    case "single_track": return "Waiting for the single track";
    case "block_post": return "Waiting at the block post";
    case "yielding": return "Letting a train from " + stop(w.halt_id) + " through";
    case "coupling_partner": return "Waiting for the train to couple with";
    case "platform_after_uncoupling": return "Uncoupled, waiting for the platform";
    case "layover_bay": return "Waiting for a layover bay at " + stop(w.halt_id);
  }
  return w.reason ? esc(titleOf(w.reason)) : "";
}
function departureText(c) {
  var d = c.departure;
  if (!d) return "";
  return esc("Leaves " + (d.latest ? "by " : "") + pad2(num(d.hour)) + ":" + pad2(num(d.minute)) + (num(d.days_ahead) > 0 ? " +" + num(d.days_ahead) + "d" : "") +
    (num(d.in_minutes) > 0 ? " (in " + num(d.in_minutes) + " min)" : " (now)") + (num(d.ahead) > 0 ? ", " + num(d.ahead) + " ahead" : ""));
}
SV.convoyNotes = function (c) {
  var b = [];
  if (c.coupling === "primary") b.push('<span class="badge state ok" title="Coupled, the joined train runs behind">pair, front</span>');
  if (c.coupling === "joined") b.push('<span class="badge state ok" title="Coupled behind another train">pair, behind</span>');
  if (c.running_late) b.push('<span class="badge state warn" title="Missed its coupling">missed coupling</span>');
  if (c.hold_marker) b.push('<span class="badge state" title="Hold marker: lets passing trains overtake">hold</span>');
  if (c.hold_divert) b.push('<span class="badge state" title="Heading for a platform to let a train pass">diverted</span>');
  if (c.layover) b.push('<span class="badge state">layover</span>');
  var w = SV.waitText(c, false);
  if (w) b.push('<span class="note">' + w + "</span>");
  return b.join(" ");
};
/* the stop a line convoy heads for (its schedule entry) */
SV.convoyNext = function (c) {
  var l = has(c.line_id) ? SV.X.line[c.line_id] : null, sch = l ? l.schedule : c.schedule;
  var en = arr(obj(sch).entries);
  if (!en.length || !has(c.schedule_entry)) return null;
  for (var k = 0; k < en.length; k++) {
    var j = (c.schedule_entry + k) % en.length;
    if (SV.isStop(en[j])) return { idx: j, e: en[j] };
  }
  return null;
};

/* the destination sign: the board texts of the last stop it boarded at (or boards at now), as the convoy window's sign */
SV.convoySign = function (c) {
  var l = has(c.line_id) ? SV.X.line[c.line_id] : null;
  if (!l || !has(c.schedule_entry)) return null;
  var en = arr(obj(l.schedule).entries), n = en.length;
  var here = str(c.state) === "loading" ? 0 : 1;
  for (var k = here; k <= n; k++) {
    var i = ((c.schedule_entry - k) % n + n) % n, b = SV.boardOf(l, i);
    if (b) return b;
    var st = num(obj(en[i]).stop_type);
    if (SV.isStop(en[i]) && (st === 2 || st === 4)) return { number: "", to: "", notInService: true };
  }
  return null;
};
SV.convoySignHtml = function (c) {
  var b = SV.convoySign(c);
  if (!b) return "";
  if (b.notInService || !b.to) return '<span class="dim">Not in service</span>';
  var g = SV.X.blineOf[c.line_id];
  var chip = g && g.dirs.length ? SV.blineChip(g) : "";
  if (b.number && g && b.number !== g.number) chip += ' <span class="dim">(' + esc(b.number) + ")</span>";
  return chip + " → " + esc(b.to);
};
SV.convoyTable = function (host, list, opt) {
  opt = opt || {};
  var cols = [
    { key: "name", label: "Name", clip: true, value: function (c) { return str(c.name); }, html: function (c) { return SV.convoyLink(c.id); } }];
  cols.push({ key: "line", label: "Sign", clip: true, value: function (c) { var b = SV.convoySign(c); return b ? b.number + " " + b.to : ""; },
    html: function (c) { return SV.convoySignHtml(c) || (has(c.line_id) && SV.X.line[c.line_id] ? SV.lineChip(c.line_id) : '<span class="faint">no line</span>'); } });
  cols.push(
    { key: "state", label: "State", value: function (c) { return str(c.state); }, html: function (c) { return stateBadge(c.state); } },
    { key: "next", label: "Next stop", clip: true, value: function (c) { var n = SV.convoyNext(c); return n ? SV.shortStop(n.e.halt_id) : ""; },
      html: function (c) { var n = SV.convoyNext(c); return n ? SV.shortStopLink(n.e.halt_id) + (has(n.e.platform) ? ' <span class="plat">' + esc(n.e.platform) + "</span>" : "") : '<span class="faint">-</span>'; } },
    { key: "delay", label: "Delay", num: true, value: function (c) { return has(c.departure_delay) ? c.departure_delay : -1; },
      html: function (c) { return has(c.departure_delay) ? '<span class="' + (c.departure_delay >= 5 ? "warnc" : "dim") + '">' + c.departure_delay + "</span>" : '<span class="faint">-</span>'; } },
    { key: "load", label: "Load", num: true, value: function (c) { return num(c.loading_level); }, html: function (c) { return loadBar(c.loading_level); } },
    { key: "cap", label: "Loaded / capacity", num: true, value: function (c) { return num(c.total_loaded); }, html: function (c) { return fmtInt(c.total_loaded) + " / " + fmtInt(c.total_capacity); } },
    { key: "speed", label: "km/h", num: true, value: function (c) { return num(c.max_speed); } },
    { key: "profit", label: "Profit", num: true, title: "Profit this month", value: function (c) { return num(c.profit_this_month); }, html: function (c) { return signed(c.profit_this_month, true); } },
    { key: "notes", label: "Notes", value: function (c) { return SV.convoyNotes(c).replace(/<[^>]*>/g, ""); }, html: SV.convoyNotes });
  SV.table(host, cols, list, { state: opt.state, rerender: opt.rerender, short: opt.short, href: function (c) { return "#convoy/" + c.id; }, emptyText: opt.emptyText || "No convoys here." });
};

SV.VIEWS.convoys = function (host) {
  var f = SV.filters.convoys || (SV.filters.convoys = { q: "", owner: "", type: "", flag: "", state: { sort: null, dir: 1 } });
  html(host, "<h1>Convoys</h1>");
  var all = arr(SV.D.convoys);
  var FLAGS = {
    stuck: SV.convoyStuck,
    coupled: function (c) { return !!c.coupling; },
    waiting: function (c) { return !!c.waiting_for; },
    departure: function (c) { return !!c.departure; },
    late: function (c) { return num(c.departure_delay) >= 5; },
    missed: function (c) { return !!c.running_late; },
    hold: function (c) { return !!c.hold_marker || !!c.hold_divert; },
    crowded: function (c) { return num(obj(c.crowd).standing) + num(obj(c.crowd).overcrowded) > 0; },
    noline: function (c) { return !has(c.line_id); },
    obsolete: function (c) { return !!c.has_obsolete_vehicles; }
  };
  var rows = all.filter(function (c) {
    if (f.flag && FLAGS[f.flag] && !FLAGS[f.flag](c)) return false;
    if (f.owner !== "" && String(num(c.owner_id, -1)) !== f.owner) return false;
    var l = has(c.line_id) ? SV.X.line[c.line_id] : null;
    if (f.type && (!l || str(l.type) !== f.type)) return false;
    return matches(str(c.name) + " " + str(c.state) + " " + (l ? SV.X.chip[l.id] + " " + str(l.name) : ""), f.q);
  });
  var typeOpts = [{ value: "", label: "All types" }];
  Object.keys(SV.X.lineTypes).sort().forEach(function (t) { typeOpts.push({ value: t, label: titleOf(t) }); });
  SV.toolbar(host, [
    SV.textFilter(f.q, "Filter by name, state, line", function (v) { f.q = v; SV.rerender(); }),
    arr(SV.D.players).length > 1 ? SV.select(f.owner, SV.ownerOptions(), function (v) { f.owner = v; SV.rerender(); }) : null,
    SV.select(f.type, typeOpts, function (v) { f.type = v; SV.rerender(); }),
    SV.select(f.flag, [{ value: "", label: "All convoys" }, { value: "stuck", label: "Stuck a month or more" }, { value: "waiting", label: "Waiting (signal, passing, coupling)" },
      { value: "late", label: "5 min late or more" }, { value: "missed", label: "Missed a coupling" }, { value: "coupled", label: "Coupled" },
      { value: "departure", label: "With a planned departure" }, { value: "hold", label: "Hold marker or diverted" },
      { value: "crowded", label: "Standing or overcrowded passengers" }, { value: "obsolete", label: "With obsolete vehicles" }, { value: "noline", label: "Without a line" }],
      function (v) { f.flag = v; SV.rerender(); }),
    SV.countLabel(rows.length, all.length, "convoys")
  ]);
  SV.convoyTable(host, rows, { state: f.state, rerender: SV.rerender, emptyText: "No convoys match this filter." });
};

SV.DETAILS.convoy = function (host, id) {
  var c = SV.X.convoy[id];
  if (!c) { html(host, '<div class="empty">No convoy with id ' + esc(id) + " in this export.</div>"); return; }
  var l = has(c.line_id) ? SV.X.line[c.line_id] : null;
  var gl = l ? SV.X.blineOf[l.id] : null;
  html(host, '<div class="crumbs"><a href="#convoys">Trains</a>' + (gl && gl.dirs.length ? " / " + SV.blineChip(gl) + " " + SV.blineLink(gl) : l ? " / " + SV.lineLink(l.id) : "") + "</div>");
  html(host, '<div class="detail-head"><h1>' + esc(str(c.name, "Convoy " + c.id)) + "</h1>" + stateBadge(c.state) + " " + SV.convoyNotes(c).replace(/<span class="note">.*?<\/span>/, "") + "</div>");
  var nx = SV.convoyNext(c), wt = SV.waitText(c, true);
  var cols = el("div", "cols");
  host.appendChild(cols);
  var left = el("div"), right = el("div");
  cols.appendChild(left); cols.appendChild(right);
  html(left, '<div class="card">' + SV.kv([
    l ? ["Sign", SV.convoySignHtml(c) || '<span class="faint">-</span>'] : null,
    ["Game line", l ? SV.lineLink(l.id) : '<span class="faint">runs without a line</span>'],
    ["Position", fmtPos(c.pos) + ' <a href="#map/convoy/' + c.id + '">on the map</a>'],
    nx ? ["Next stop", SV.stopLink(nx.e.halt_id) + (has(nx.e.platform) ? ' <span class="plat">' + esc(nx.e.platform) + "</span>" : "") + ' <span class="dim">(entry ' + (nx.idx + 1) + ")</span>"] : null,
    wt ? [c.waiting_for ? "Waiting" : "Departure", wt.replace(/^Leaves /, "")] : null,
    has(c.departure_delay) ? ["Delay", (num(c.departure_delay) > 1 ? fmtInt(c.departure_delay) + " min" : "on time") + ' <span class="dim">(at its last timetabled stop)</span>'] : null,
    c.running_late ? ["Running late", "missed its coupling"] : null,
    c.hold_marker ? ["Hold marker", "lets passing trains overtake"] : null,
    c.hold_divert ? ["Diverted", "heading for a platform to let a passing train by"] : null,
    c.layover ? ["Layover", (obj(c.layover).parked ? "parked in" : "on its way to") + " bay " + (num(obj(c.layover).bay) + 1) + " " + fmtPos(obj(c.layover).pos)] : null,
    has(c.platform) ? ["Platform", esc(c.platform) + ' <span class="dim">(' + esc(str(c.platform_state)) + ")</span>"] : null,
    c.claim_boundary ? ["Claimed track", 'at the next station, boundary <span class="mono">(' + esc(c.claim_boundary) + ")</span>"] : null,
    ["Home depot", fmtPos(c.home_depot)],
    ["Speed and power", fmtInt(c.max_speed) + " km/h" + (num(c.sum_power) ? ", " + fmtInt(c.sum_power) + " kW" : "") + (c.coupling ? ' <span class="dim">(the pair)</span>' : "")],
    c.traction ? ["Traction", esc(titleOf(c.traction))] : null,
    ["Load", loadBar(c.loading_level) + " " + fmtInt(c.total_loaded) + " of " + fmtInt(c.total_capacity) + (num(c.loading_limit) > 0 ? ' <span class="dim">(waits for ' + num(c.loading_limit) + "%)</span>" : "")],
    c.crowd ? ["Passengers", "seated " + fmtInt(c.crowd.seated) + "/" + fmtInt(c.crowd.seats) + ", standing " + fmtInt(c.crowd.standing) + "/" + fmtInt(c.crowd.standing_places) +
      ", overcrowded " + fmtInt(c.crowd.overcrowded) + "/" + fmtInt(c.crowd.overcrowded_places)] : null,
    ["Revenue this month", fmtMoney(c.revenue_this_month)],
    ["Profit this month", signed(c.profit_this_month, true)],
    ["Profit last year", signed(c.profit_last_year, true)],
    ["Distance", fmtInt(c.distance_this_month) + " this month, " + fmtCompact(c.total_distance_traveled) + " in all"]
  ]) + "</div>");

  /* coupled pair */
  var partner = c.coupling ? SV.X.convoy[c.coupled_with] : null;
  if (c.coupling) {
    html(left, '<div class="card pair" style="margin-top:10px">' + SV.kv([
      [c.coupling === "primary" ? "Coupled with" : "Coupled to", SV.convoyLink(c.coupled_with) + ' <span class="dim">(' + (c.coupling === "primary" ? "behind this train" : "in front, it drives") + ")</span>"],
      partner && SV.X.line[partner.line_id] ? ["Its line", SV.lineChip(partner.line_id) + " " + SV.lineLink(partner.line_id)] : null,
      partner ? ["Its load", partner.crowd ? "seated " + fmtInt(partner.crowd.seated) + "/" + fmtInt(partner.crowd.seats) + ", standing " + fmtInt(partner.crowd.standing) +
        ", overcrowded " + fmtInt(partner.crowd.overcrowded) : loadBar(partner.loading_level)] : null,
      ["Uncouples at", has(c.uncouples_at) ? SV.stopLink(c.uncouples_at) : '<span class="dim">stays coupled</span>']
    ]) + "</div>");
  }
  /* track it holds */
  var tr = SV.X.tracks, held = tr ? arr(tr.resByConvoy[c.id]) : [];
  heading(right, "Where it is");
  var box = el("div", "layoutbox");
  box.style.height = "320px";
  right.appendChild(box);
  var p = obj(c.pos);
  if (typeof p.x === "number") {
    var others = arr(SV.D.convoys).filter(function (o) { var q = obj(o.pos); return Math.abs(q.x - p.x) < 40 && Math.abs(q.y - p.y) < 40; });
    var hl = {};
    held.forEach(function (t) { hl[t] = SV.convoyColor(c.id); });
    var cv = SV.canvasView(box, {
      maxScale: 60,
      paint: function (ctx, v) {
        var C = SV.trackColors();
        ctx.fillStyle = C.land; ctx.fillRect(0, 0, v.w, v.h);
        var bx0 = Math.floor(v.wx(0)) - 1, by0 = Math.floor(v.wy(0)) - 1, bx1 = Math.ceil(v.wx(v.w)) + 1, by1 = Math.ceil(v.wy(v.h)) + 1;
        SV.drawTracks(ctx, v, SV.tilesInBox(bx0, by0, bx1, by1), { colors: C, res: true, detail: true });
        SV.drawSignals(ctx, v, bx0, by0, bx1, by1, { colors: C });
        SV.drawConvoys(ctx, v, others, { colors: C });
      },
      hit: function (px, py, v) {
        for (var i = 0; i < others.length; i++) {
          var q = obj(others[i].pos);
          if (Math.abs(v.sx(q.x + 0.5) - px) < 10 && Math.abs(v.sy(q.y + 0.5) - py) < 9) return { tip: esc(str(others[i].name)), href: "#convoy/" + others[i].id };
        }
        var t = SV.tileTip(Math.floor(v.wx(px)), Math.floor(v.wy(py)));
        return t ? { tip: t } : null;
      }
    });
    cv.center(p.x + 0.5, p.y + 0.5, 22);
    if (held.length) html(right, '<div class="note" style="margin-top:4px">Holds ' + plural(held.length, "track tile") + " (shaded in its colour; other trains' reservations too).</div>");
  } else box.remove();

  /* vehicles, front first, the whole pair */
  var front = c.coupling === "joined" && partner ? partner : c;
  var back = c.coupling === "primary" ? partner : (c.coupling === "joined" ? c : null);
  var vrows = [];
  arr(front.vehicles).forEach(function (v) { vrows.push({ v: v, cnv: front }); });
  if (back && back !== front) arr(back.vehicles).forEach(function (v) { vrows.push({ v: v, cnv: back }); });
  var crowd = vrows.some(function (r) { return has(r.v.seated); });
  var vcols = [];
  if (back) vcols.push({ key: "part", label: "Train", html: function (r) { return r.cnv === c ? '<span class="dim">this one</span>' : SV.convoyLink(r.cnv.id); } });
  vcols.push({ key: "name", label: "Vehicle", html: function (r) { return esc(str(r.v.name, "unnamed")); } },
    { key: "catg", label: "Carries", html: function (r) { return esc(SV.catgName(num(r.v.goods_catg))); } },
    { key: "cap", label: crowd ? "Seats" : "Capacity", num: true, html: function (r) { return fmtInt(r.v.capacity); } },
    { key: "loaded", label: "Loaded", num: true, html: function (r) { return fmtInt(r.v.loaded); } });
  if (crowd) vcols.push({ key: "st", label: "Standing", num: true, html: function (r) { return has(r.v.seated) ? fmtInt(r.v.standing) + '<span class="faint">/' + fmtInt(r.v.standing_max) + "</span>" : ""; } });
  vcols.push({ key: "speed", label: "km/h", num: true, html: function (r) { return fmtInt(r.v.max_speed); } },
    { key: "power", label: "kW", num: true, html: function (r) { return num(r.v.power) ? fmtInt(r.v.power) + (r.v.idle ? ' <span class="dim">(idle)</span>' : "") : '<span class="faint">0</span>'; } });
  heading(host, back ? "Vehicles of the pair, front first" : "Vehicles");
  SV.table(host, vcols, vrows, { short: true, onSort: false, emptyText: "No vehicle list in this export." });

  heading(host, "Schedule");
  if (c.schedule) SV.scheduleList(host, c.schedule, { convoys: [c] });
  else if (l) SV.scheduleList(host, l.schedule, { line: l, convoys: [c] });
  else html(host, '<div class="empty">No schedule in the export.</div>');
};
