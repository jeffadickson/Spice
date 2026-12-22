namespace Spice.App;

/// <summary>
/// Self-contained interactive EDA schematic studio and simulation workbench UI served by
/// <see cref="WorkbenchServer"/>. Delivers RSpice-parity schematic capture (component shelf,
/// pan/zoom canvas, snap grids &amp; cyan alignment guides, orthogonal wiring, mirror/rotate/align,
/// undo/redo, keyboard shortcuts, ERC problems, multi-sheet &amp; subckt-from-sheet, custom
/// component &amp; attached-model library studio, multi-dialect netlist/bundle/BOM/SVG export,
/// versioned .spice.json save/load, live DC V/I overlays, and interactive crosshair waveforms).
/// </summary>
public static class WorkbenchUi
{
    public const string Html = """
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="utf-8" />
  <meta name="viewport" content="width=device-width, initial-scale=1" />
  <title>Spice V2 Workbench — EDA Schematic Studio &amp; Native C++20 Engine</title>
  <style>
    :root {
      --bg: #070b14;
      --surface: #0f172a;
      --surface-2: #162033;
      --surface-3: #1e293b;
      --border: #263449;
      --border-hi: #38bdf8;
      --text: #f1f5f9;
      --muted: #94a3b8;
      --dim: #64748b;
      --accent: #38bdf8;
      --accent-dark: #0284c7;
      --green: #10b981;
      --amber: #f59e0b;
      --rose: #f43f5e;
      --indigo: #818cf8;
      --mono: ui-monospace, SFMono-Regular, Menlo, Consolas, monospace;
      --sans: ui-sans-serif, system-ui, -apple-system, Segoe UI, Roboto, sans-serif;
    }
    * { box-sizing: border-box; }
    html, body { height: 100%; }
    body {
      margin: 0; font-family: var(--sans); background: var(--bg); color: var(--text);
      display: flex; flex-direction: column; overflow: hidden;
    }
    header {
      display: flex; align-items: center; justify-content: space-between; gap: 12px;
      padding: 8px 16px; background: linear-gradient(180deg, #111b2e 0%, #0c1322 100%);
      border-bottom: 1px solid var(--border); flex-shrink: 0;
    }
    .brand { display: flex; align-items: center; gap: 10px; font-weight: 700; font-size: 14px; letter-spacing: 0.02em; }
    .logo-mark {
      width: 24px; height: 24px; border-radius: 6px;
      background: linear-gradient(135deg, #0ea5e9, #6366f1);
      display: grid; place-items: center; font-family: var(--mono); font-size: 12px; color: #fff; font-weight: 800;
      box-shadow: 0 0 12px rgba(56, 189, 248, 0.35);
    }
    .badge {
      font-size: 11px; padding: 3px 9px; border-radius: 999px;
      background: rgba(56, 189, 248, 0.12); color: var(--accent); border: 1px solid rgba(56, 189, 248, 0.3);
      font-family: var(--mono); white-space: nowrap;
    }
    .badge.ok { background: rgba(16, 185, 129, 0.14); color: #34d399; border-color: rgba(16, 185, 129, 0.35); }
    .nav-tabs { display: flex; gap: 4px; align-items: center; }
    .tab-btn {
      background: transparent; color: var(--muted); border: 1px solid transparent;
      padding: 6px 12px; border-radius: 6px; cursor: pointer; font-weight: 600; font-size: 12.5px;
      transition: all 0.15s;
    }
    .tab-btn:hover { color: var(--text); background: rgba(255,255,255,0.04); }
    .tab-btn.active { background: var(--surface-3); color: #fff; border-color: var(--border); box-shadow: inset 0 -2px 0 var(--accent); }
    .icon-btn {
      background: var(--surface-2); color: var(--text); border: 1px solid var(--border);
      border-radius: 6px; padding: 5px 9px; font-size: 12px; cursor: pointer; display: inline-flex; align-items: center; gap: 5px;
      transition: all 0.12s; white-space: nowrap;
    }
    .icon-btn:hover { background: var(--surface-3); border-color: #475569; }
    .icon-btn.primary { background: var(--accent-dark); border-color: var(--accent); color: #fff; font-weight: 600; }
    .icon-btn.primary:hover { background: #0369a1; }
    .icon-btn.sim-btn { background: #059669; border-color: #34d399; color: #fff; font-weight: 700; padding: 5px 14px; }
    .icon-btn.sim-btn:hover { background: #047857; }
    .icon-btn.mode-on { background: #b45309; border-color: var(--amber); color: #fff; font-weight: 600; }
    .icon-btn.danger { color: #fda4af; border-color: rgba(244, 63, 94, 0.35); }
    .icon-btn.danger:hover { background: rgba(244, 63, 94, 0.18); }

    select, input, textarea {
      background: var(--surface-2); color: var(--text); border: 1px solid var(--border);
      border-radius: 6px; padding: 5px 8px; font-size: 12px; font-family: var(--sans);
    }
    input:focus, select:focus, textarea:focus { outline: none; border-color: var(--accent); }
    textarea { font-family: var(--mono); width: 100%; resize: vertical; line-height: 1.45; }

    main { flex: 1; display: flex; flex-direction: column; min-height: 0; overflow: hidden; }
    .tab-pane { display: none; flex: 1; min-height: 0; overflow: hidden; }
    .tab-pane.active { display: flex; flex-direction: column; }

    /* ---- RIBBON TOOLBAR ---- */
    .ribbon {
      display: flex; flex-wrap: wrap; align-items: center; gap: 8px;
      padding: 7px 14px; background: var(--surface); border-bottom: 1px solid var(--border);
      flex-shrink: 0;
    }
    .rib-group {
      display: inline-flex; align-items: center; gap: 4px;
      padding-right: 8px; border-right: 1px solid var(--border);
    }
    .rib-group:last-child { border-right: none; padding-right: 0; }
    label.chk { display: inline-flex; align-items: center; gap: 4px; font-size: 11.5px; color: var(--muted); cursor: pointer; }

    /* ---- 3-PANE EDA SCHEMATIC STUDIO ---- */
    .studio-grid {
      flex: 1; min-height: 0; display: grid;
      grid-template-columns: 248px minmax(420px, 1fr) 410px;
      overflow: hidden;
    }
    .dock {
      background: var(--surface); border-right: 1px solid var(--border);
      display: flex; flex-direction: column; min-height: 0; overflow: hidden;
    }
    .dock.right { border-right: none; border-left: 1px solid var(--border); }
    .dock-tabs {
      display: flex; background: #0b1220; border-bottom: 1px solid var(--border); flex-shrink: 0;
    }
    .dock-tab {
      flex: 1; background: transparent; border: none; color: var(--muted);
      padding: 8px 6px; font-size: 11.5px; font-weight: 600; cursor: pointer;
      border-bottom: 2px solid transparent;
    }
    .dock-tab.active { color: var(--accent); border-bottom-color: var(--accent); background: rgba(56,189,248,0.06); }
    .dock-body { flex: 1; min-height: 0; overflow-y: auto; padding: 10px; display: flex; flex-direction: column; gap: 10px; }
    .dock-section { display: none; flex-direction: column; gap: 10px; }
    .dock-section.active { display: flex; }

    .sec-title {
      font-size: 10.5px; font-weight: 700; text-transform: uppercase; letter-spacing: 0.08em;
      color: var(--dim); margin: 2px 0; display: flex; justify-content: space-between; align-items: center;
    }

    /* ---- COMPONENT SHELF ---- */
    .shelf-grid { display: grid; grid-template-columns: 1fr 1fr; gap: 6px; }
    .shelf-item {
      background: var(--surface-2); border: 1px solid var(--border); border-radius: 7px;
      padding: 6px; cursor: pointer; display: flex; flex-direction: column; align-items: center; gap: 4px;
      transition: all 0.12s; text-align: center;
    }
    .shelf-item:hover { border-color: var(--accent); background: #1a2740; transform: translateY(-1px); }
    .shelf-item svg { width: 58px; height: 34px; }
    .shelf-item .sname { font-size: 11px; font-weight: 600; color: var(--text); line-height: 1.2; }
    .shelf-item .stag { font-size: 9.5px; font-family: var(--mono); color: var(--accent); }
    .shelf-item.custom-part { border-color: rgba(129, 140, 248, 0.4); }
    .shelf-item.custom-part .stag { color: #c7d2fe; }

    /* ---- CENTER CANVAS ---- */
    .canvas-stage {
      position: relative; display: flex; flex-direction: column; min-height: 0; background: var(--bg); overflow: hidden;
    }
    .sheet-bar {
      display: flex; align-items: center; justify-content: space-between; gap: 6px;
      padding: 4px 10px; background: #0a101e; border-bottom: 1px solid var(--border); flex-shrink: 0;
    }
    .sheet-tabs { display: flex; align-items: center; gap: 4px; overflow-x: auto; }
    .sheet-tab {
      background: var(--surface-2); color: var(--muted); border: 1px solid var(--border);
      border-radius: 5px; padding: 3px 10px; font-size: 11.5px; font-weight: 600; cursor: pointer;
      display: inline-flex; align-items: center; gap: 6px; white-space: nowrap;
    }
    .sheet-tab.active {
      background: rgba(56, 189, 248, 0.16); color: #fff; border-color: var(--accent);
    }
    .sheet-tab .sbadge {
      font-family: var(--mono); font-size: 9.5px; color: var(--dim);
    }
    #svg-host {
      flex: 1; min-height: 0; width: 100%; display: flex; align-items: stretch; justify-content: stretch;
      overflow: hidden; user-select: none; cursor: default;
    }
    #svg-host svg { width: 100%; height: 100%; touch-action: none; }
    #svg-host .spice-net { cursor: pointer; }
    #svg-host .spice-net:hover .spice-wire-path { stroke: #f59e0b; stroke-width: 3.6; }
    #svg-host .spice-net.probed .spice-wire-path { stroke-width: 3.6; filter: drop-shadow(0 0 5px rgba(244,63,94,0.75)); }
    #svg-host .spice-net.live-hover .spice-wire-path { stroke-width: 3.8; filter: drop-shadow(0 0 7px rgba(56,189,248,0.85)); }
    #svg-host .spice-wire-path { transition: stroke 0.12s linear, stroke-width 0.1s ease; }
    #svg-host .spice-junction { transition: fill 0.12s linear; }
    @keyframes spiceSoaPulse { 0%, 100% { opacity: 0.95; } 50% { opacity: 0.32; } }
    #svg-host .spice-component[data-overstressed="true"] .spice-thermal-halo { animation: spiceSoaPulse 1.1s ease-in-out infinite; }
    #svg-host .spice-component { cursor: grab; }
    #svg-host .spice-component.dragging { cursor: grabbing; opacity: 0.9; }
    #svg-host .spice-component.selected rect:first-of-type { stroke: #38bdf8; stroke-width: 2.2; filter: drop-shadow(0 0 6px rgba(56,189,248,0.45)); }
    #svg-host .spice-pin { cursor: crosshair; transition: r 0.1s; }
    #svg-host .spice-pin:hover { fill: #f59e0b; stroke: #fef3c7; r: 6; }
    #svg-host .spice-pin.wire-start { fill: #10b981; stroke: #a7f3d0; r: 6.5; }
    .live-hud {
      position: absolute; left: 12px; bottom: 38px; z-index: 25;
      display: flex; align-items: center; gap: 8px; flex-wrap: wrap;
      background: rgba(10, 16, 30, 0.92); border: 1px solid var(--border); border-radius: 8px;
      padding: 5px 9px; backdrop-filter: blur(8px); font-family: var(--mono); font-size: 10.5px; color: var(--text);
      box-shadow: 0 4px 16px rgba(0, 0, 0, 0.35);
    }
    .live-grad-wrap { display: flex; align-items: center; gap: 5px; }
    .live-grad-bar {
      width: 112px; height: 8px; border-radius: 99px; border: 1px solid rgba(148,163,184,0.35);
      background: linear-gradient(90deg, #c084fc 0%, #ef4444 20%, #fb923c 38%, #64748b 50%, #facc15 62%, #22c55e 76%, #06b6d4 90%, #3b82f6 100%);
    }
    .live-hud .hud-pill {
      background: #1e293b; border: 1px solid #334155; color: #cbd5e1;
      padding: 2px 6px; border-radius: 5px; cursor: pointer; font-family: var(--mono); font-size: 10px;
    }
    .live-hud .hud-pill.active { background: rgba(56,189,248,0.18); border-color: #38bdf8; color: #e0f2fe; }
    .live-hud .hud-time {
      padding: 2px 7px; border-radius: 5px; font-weight: 700;
      background: rgba(16,185,129,0.16); border: 1px solid #10b981; color: #a7f3d0;
    }
    .live-hud .hud-time.scrub { background: rgba(245,158,11,0.18); border-color: #f59e0b; color: #fde68a; cursor: pointer; }
    .live-deck {
      display: flex; align-items: center; gap: 10px; flex-wrap: wrap;
      padding: 5px 12px; background: linear-gradient(90deg, rgba(15,23,42,0.97), rgba(14,30,52,0.95));
      border-bottom: 1px solid rgba(56,189,248,0.35); font-family: var(--mono); font-size: 11px;
    }
    .ld-group { display: flex; align-items: center; gap: 5px; padding-right: 10px; border-right: 1px solid var(--border); }
    .ld-group:last-child { border-right: none; padding-right: 0; }
    .ld-badge {
      padding: 2px 7px; border-radius: 5px; font-weight: 700; font-size: 10.5px;
      background: rgba(56,189,248,0.12); border: 1px solid rgba(56,189,248,0.4); color: #bae6fd;
    }
    .canvas-stage.flir-mode #svg-host svg > rect:first-of-type { fill: #09061a; }
    .canvas-stage.flir-mode .spice-snap-grid { opacity: 0.25; }
    #pinned-scopes-layer { position: absolute; inset: 0; pointer-events: none; z-index: 22; }
    .pinned-scope {
      position: absolute; width: 156px; pointer-events: auto;
      background: rgba(8,13,26,0.90); border: 1px solid rgba(56,189,248,0.55); border-radius: 8px;
      padding: 5px 6px; backdrop-filter: blur(8px); font-family: var(--mono);
      box-shadow: 0 6px 20px rgba(0,0,0,0.45);
    }
    .pinned-scope .ps-head {
      display: flex; justify-content: space-between; align-items: center;
      font-size: 10px; color: #94a3b8; cursor: move; user-select: none; margin-bottom: 2px;
    }
    .pinned-scope .ps-close {
      background: transparent; border: none; color: #94a3b8; cursor: pointer; font-size: 13px; line-height: 1; padding: 0 2px;
    }
    .pinned-scope .ps-val { font-size: 12px; font-weight: 700; margin-bottom: 2px; }
    .pinned-scope .ps-pp { font-size: 9.5px; color: #64748b; }
    .xy-bar {
      display: flex; align-items: center; gap: 6px; padding: 4px 8px;
      background: rgba(15,23,42,0.88); border: 1px solid var(--border); border-radius: 6px;
      font-family: var(--mono); font-size: 10.5px; margin-bottom: 4px;
    }
    .zoom-hud {
      position: absolute; right: 12px; bottom: 38px;
      display: flex; align-items: center; gap: 3px;
      background: rgba(15, 23, 42, 0.9); border: 1px solid var(--border); border-radius: 8px; padding: 3px;
      backdrop-filter: blur(6px);
    }
    .zoom-hud button { background: transparent; border: none; color: var(--text); padding: 3px 7px; border-radius: 4px; cursor: pointer; font-family: var(--mono); font-size: 11.5px; }
    .zoom-hud button:hover { background: var(--surface-3); }
    .canvas-statusbar {
      display: flex; align-items: center; justify-content: space-between; gap: 10px;
      padding: 5px 12px; background: #0a101e; border-top: 1px solid var(--border);
      font-family: var(--mono); font-size: 11px; color: var(--muted); flex-shrink: 0;
    }

    /* ---- WAVEFORM & TABLES ---- */
    canvas.plot { width: 100%; height: 225px; background: #080e1a; border: 1px solid var(--border); border-radius: 8px; cursor: crosshair; display: block; }
    .wv-toolbar { display: flex; align-items: center; justify-content: space-between; gap: 4px; flex-wrap: wrap; }
    .wv-math-bar { display: flex; gap: 5px; align-items: center; }
    .wv-math-bar input {
      flex: 1; min-width: 120px; padding: 4px 8px; border-radius: 6px;
      border: 1px solid var(--border); background: #080e1a; color: var(--text);
      font-family: var(--mono); font-size: 11px;
    }
    .wv-panes { display: flex; flex-direction: column; gap: 6px; }
    .wv-pane-wrap { position: relative; }
    .wv-pane-hdr {
      position: absolute; top: 4px; right: 6px; z-index: 2; display: flex; gap: 4px; align-items: center;
      font-family: var(--mono); font-size: 10px; color: var(--muted); pointer-events: auto;
    }
    .wv-pane-badge {
      background: rgba(8, 14, 26, 0.85); border: 1px solid var(--border); border-radius: 4px;
      padding: 1px 5px; color: var(--text);
    }
    .wv-meas-strip {
      display: grid; grid-template-columns: repeat(auto-fit, minmax(112px, 1fr)); gap: 4px;
      background: #0a101e; border: 1px solid var(--border); border-radius: 6px; padding: 5px 7px;
      font-family: var(--mono); font-size: 10.5px; color: var(--muted);
    }
    .wv-meas-cell b { color: var(--text); font-weight: 600; }
    .wv-bode-strip { display: flex; flex-wrap: wrap; gap: 5px; font-family: var(--mono); font-size: 10.5px; }
    .wv-bode-pill {
      padding: 2px 7px; border-radius: 999px; background: rgba(16, 185, 129, 0.14);
      border: 1px solid rgba(16, 185, 129, 0.4); color: #6ee7b7;
    }
    .chips { display: flex; flex-wrap: wrap; gap: 5px; }
    .chip {
      font-family: var(--mono); font-size: 11px; padding: 3px 8px; border-radius: 999px;
      border: 1px solid var(--border); background: var(--surface-2); color: var(--muted); cursor: pointer;
    }
    .chip.on { color: #fff; border-color: var(--accent); background: rgba(56, 189, 248, 0.22); }
    .chip.math { border-color: #a855f7; }
    .chip.math.on { background: rgba(168, 85, 247, 0.26); border-color: #c084fc; }
    table { width: 100%; border-collapse: collapse; font-size: 11.5px; font-family: var(--mono); }
    th, td { border-bottom: 1px solid var(--border); padding: 4px 6px; text-align: left; }
    th { color: var(--dim); font-weight: 600; font-size: 10.5px; }
    .op-grid { display: grid; grid-template-columns: 1fr 1fr; gap: 8px; }
    .ok { color: #34d399; }
    .err { color: #fb7185; }
    .amber { color: #fcd34d; }
    .nav-list { display: flex; flex-direction: column; gap: 3px; }
    .nav-row {
      display: flex; justify-content: space-between; align-items: center; gap: 6px;
      padding: 5px 8px; border-radius: 6px; background: var(--surface-2); border: 1px solid transparent;
      font-family: var(--mono); font-size: 11.5px; cursor: pointer;
    }
    .nav-row:hover { border-color: var(--border-hi); }
    .nav-row.active { border-color: var(--accent); background: rgba(56,189,248,0.12); }

    /* ---- LIBRARY STUDIO & OTHER WORKSPACES ---- */
    .split-workspace {
      flex: 1; min-height: 0; display: grid; grid-template-columns: minmax(380px, 1.05fr) minmax(420px, 1.15fr);
      gap: 14px; padding: 14px; overflow-y: auto;
    }
    .card {
      background: var(--surface); border: 1px solid var(--border); border-radius: 10px;
      padding: 14px; display: flex; flex-direction: column; gap: 10px; min-height: 0;
    }
    .card h3 { margin: 0; font-size: 11.5px; text-transform: uppercase; letter-spacing: 0.07em; color: var(--muted); }
    .lib-cards { display: grid; grid-template-columns: repeat(auto-fill, minmax(220px, 1fr)); gap: 10px; overflow-y: auto; padding-right: 4px; }
    .lib-card {
      background: var(--surface-2); border: 1px solid var(--border); border-radius: 9px; padding: 10px;
      display: flex; flex-direction: column; gap: 6px;
    }
    .lib-card.user-owned { border-color: rgba(129, 140, 248, 0.55); }
    .lib-card-head { display: flex; align-items: center; gap: 8px; }
    .lib-card-head svg { width: 54px; height: 36px; background: #080e1a; border-radius: 6px; border: 1px solid var(--border); flex-shrink: 0; }
    .form-grid { display: grid; grid-template-columns: 1fr 1fr; gap: 8px; }
    .field { display: flex; flex-direction: column; gap: 3px; }
    .field label { font-size: 11px; color: var(--muted); font-weight: 600; }

    /* ---- VECTOR SYMBOL DRAWING CANVAS ---- */
    .sym-studio {
      background: #080e1a; border: 1px solid var(--border); border-radius: 9px;
      padding: 8px; display: flex; flex-direction: column; gap: 7px;
    }
    .sym-toolbar { display: flex; flex-wrap: wrap; align-items: center; gap: 4px; }
    .sym-swatch {
      width: 18px; height: 18px; border-radius: 4px; border: 2px solid transparent;
      cursor: pointer; padding: 0;
    }
    .sym-swatch.active { border-color: #fff; box-shadow: 0 0 0 1px var(--accent); }
    #sym-canvas {
      width: 100%; height: 220px; background: #060a13; border: 1px solid var(--border);
      border-radius: 7px; cursor: crosshair; user-select: none; touch-action: none;
    }
    #sym-canvas .sym-pin-node { cursor: grab; }
    #sym-canvas .sym-pin-node:hover circle { fill: #f59e0b; r: 4.5; }
    .sym-meta {
      display: flex; justify-content: space-between; align-items: center;
      font-family: var(--mono); font-size: 10.5px; color: var(--muted);
    }

    /* ---- MODAL ---- */
    .modal-backdrop {
      position: fixed; inset: 0; background: rgba(2, 6, 23, 0.72); backdrop-filter: blur(4px);
      display: none; align-items: center; justify-content: center; z-index: 50;
    }
    .modal-backdrop.open { display: flex; }
    .modal {
      background: var(--surface); border: 1px solid var(--border); border-radius: 12px;
      width: min(640px, 92vw); max-height: 85vh; overflow-y: auto; padding: 18px;
      display: flex; flex-direction: column; gap: 12px; box-shadow: 0 24px 60px rgba(0,0,0,0.6);
    }
    .kbd {
      font-family: var(--mono); font-size: 11px; padding: 2px 6px; border-radius: 4px;
      background: var(--surface-3); border: 1px solid #475569; color: var(--text);
    }
    @keyframes spiceSmokeRise {
      0% { transform: translateY(0px) scale(0.75); opacity: 0.85; }
      60% { transform: translateY(-14px) scale(1.25); opacity: 0.48; }
      100% { transform: translateY(-26px) scale(1.65); opacity: 0; }
    }
    .spice-smoke-puff { transform-box: fill-box; transform-origin: center; }
    g.spice-component[data-overstressed="true"] .spice-smoke-puff.p1 { animation: spiceSmokeRise 1.5s ease-out infinite; }
    g.spice-component[data-overstressed="true"] .spice-smoke-puff.p2 { animation: spiceSmokeRise 1.5s ease-out 0.45s infinite; }
    g.spice-component[data-overstressed="true"] .spice-smoke-puff.p3 { animation: spiceSmokeRise 1.5s ease-out 0.9s infinite; }
    g.spice-net.dmm-pos path, g.spice-net.dmm-pos line { filter: drop-shadow(0 0 5px #ef4444); stroke: #ef4444 !important; stroke-width: 3.2px !important; }
    g.spice-net.dmm-neg path, g.spice-net.dmm-neg line { filter: drop-shadow(0 0 5px #94a3b8); stroke: #e2e8f0 !important; stroke-width: 3.2px !important; stroke-dasharray: 6 3; }
    #dmm-hud {
      position: absolute; right: 16px; top: 52px; width: 248px; z-index: 16;
      background: linear-gradient(180deg, #1e293b 0%, #0f172a 100%);
      border: 2px solid #f59e0b; border-radius: 10px; padding: 8px 10px;
      box-shadow: 0 14px 36px rgba(0,0,0,0.65); display: none; user-select: none;
    }
    #dmm-hud .dmm-head {
      display: flex; align-items: center; justify-content: space-between;
      font-size: 10.5px; font-weight: 700; color: #fbbf24; cursor: move;
      border-bottom: 1px solid rgba(245,158,11,0.28); padding-bottom: 5px; margin-bottom: 6px;
    }
    #dmm-hud .dmm-lcd {
      background: #071713; border: 1px solid #134e4a; border-radius: 6px;
      padding: 7px 9px; font-family: var(--mono); color: #34d399;
      box-shadow: inset 0 2px 8px rgba(0,0,0,0.65);
    }
    #dmm-hud .dmm-main { font-size: 20px; font-weight: 800; letter-spacing: 0.4px; text-align: right; color: #6ee7b7; }
    #dmm-hud .dmm-sub { display: grid; grid-template-columns: 1fr 1fr; gap: 3px 8px; font-size: 10px; color: #99f6e4; margin-top: 5px; }
    #dmm-hud .dmm-bar-bg { height: 6px; background: #0f2922; border-radius: 3px; margin-top: 6px; overflow: hidden; }
    #dmm-hud .dmm-bar-fill { height: 100%; width: 0%; background: linear-gradient(90deg, #10b981, #38bdf8, #f59e0b); transition: width 0.08s linear; }
    #dmm-hud .dmm-leads { display: flex; gap: 5px; margin-top: 7px; align-items: center; font-size: 10px; }
    #dmm-hud .dmm-lead-btn {
      flex: 1; padding: 3px 6px; border-radius: 5px; font-family: var(--mono); font-size: 10px;
      border: 1px solid #475569; background: #0f172a; color: #e2e8f0; cursor: pointer;
    }
    #dmm-hud .dmm-lead-btn.red { border-color: #ef4444; color: #fca5a5; }
    #dmm-hud .dmm-lead-btn.red.picking { background: #7f1d1d; color: #fff; }
    #dmm-hud .dmm-lead-btn.blk { border-color: #94a3b8; color: #cbd5e1; }
    #dmm-hud .dmm-lead-btn.blk.picking { background: #334155; color: #fff; }
    @media (max-width: 1120px) {
      body { overflow: auto; }
      .studio-grid { grid-template-columns: 1fr; }
      .dock { max-height: 360px; border: none; border-bottom: 1px solid var(--border); }
      .canvas-stage { min-height: 460px; }
      .split-workspace { grid-template-columns: 1fr; }
    }
  </style>
</head>
<body>
  <header>
    <div class="brand">
      <div class="logo-mark">S2</div>
      <span>Spice V2 Workbench</span>
      <span id="abi-badge" class="badge">Connecting...</span>
    </div>
    <div class="nav-tabs">
      <button class="tab-btn active" data-tab="schematic">1. Schematic Studio</button>
      <button class="tab-btn" data-tab="library">2. Component &amp; Model Library</button>
      <button class="tab-btn" data-tab="deck">3. SPICE / Spectre / RF Deck</button>
      <button class="tab-btn" data-tab="campaign">4. Parallel Campaign</button>
      <button class="tab-btn" data-tab="cameo">5. Cameo Studio</button>
    </div>
    <div style="display:flex;align-items:center;gap:8px">
      <span id="runtime-info" class="badge">Native C++20</span>
      <button id="btn-shortcuts" class="icon-btn" title="Keyboard Shortcuts">? Keys</button>
    </div>
  </header>

  <main>
    <!-- ========================================================================= -->
    <!-- TAB 1: EDA SCHEMATIC STUDIO                                               -->
    <!-- ========================================================================= -->
    <section id="tab-schematic" class="tab-pane active">
      <div class="ribbon">
        <div class="rib-group">
          <select id="schem-preset" title="Load circuit template">
            <option value="divider">Resistive Divider (10V, 1k, 2k)</option>
            <option value="rc">RC Low-Pass Filter (5V, 1k, 1uF)</option>
            <option value="rlc_ring">Live: Underdamped RLC Ringing Tank</option>
            <option value="led_pwm">Live: PWM Blinking LED + RC Filter</option>
            <option value="switch_dimmer">Live: Interactive Toggle Switch + Pot LED Dimmer</option>
            <option value="lc_tank_sw">Live: Switched RLC Impulse Ringing Tank</option>
            <option value="button_rc_pulse">Live: Momentary Pushbutton + RC Debouncer + LED</option>
            <option value="buck_pot_lc">Live: Buck LC Filter + Live Potentiometer Load</option>
            <option value="spdt_charge_pump">Live: SPDT Charge/Discharge LED Tank</option>
            <option value="active_bode_rlc">Live: Tunable RLC Resonant Filter (Bode + Ctrl+Drag)</option>
            <option value="relay_driver_flyback">Live: SPDT Relay Driver + Flyback Diode + LEDs</option>
            <option value="sevenseg_led_demo">Live: 7-Segment LED Display (Digit 3)</option>
            <option value="fuse_overcurrent_lab">Live: Overcurrent Fuse Protection Lab</option>
            <option value="digital_logic_bench">Live: CMOS Digital Logic Gate Bench</option>
            <option value="pz_rlc_stability">Stability: s-Plane RLC Pole-Zero Map (.PZ)</option>
            <option value="curve_tracer_mos">Curve Tracer: BSIM4 65nm NMOS Bench</option>
            <option value="bridge_rect">Live: 60 Hz Full-Wave Bridge Rectifier</option>
            <option value="sallen_key">Live: Sallen-Key Active Low-Pass Filter</option>
            <option value="multisheet_rc">Multi-Sheet: 2-Stage Cascaded RC Filter</option>
            <option value="diode">1N4148 Diode Forward Bias</option>
            <option value="bsim4_inv">BSIM4 65nm CMOS Inverter</option>
            <option value="bjt_amp">2N2222 NPN Common-Emitter Amp</option>
            <option value="opamp_buf">Ideal Op-Amp Non-Inverting (Gain=3)</option>
            <option value="rf_pi_matching_50ohm">RF VNA: 50Ω Pi Matching Network (100 MHz)</option>
            <option value="rf_tline_stub_filter">RF VNA: Quarter-Wave T-Line Stub Notch (1 GHz)</option>
            <option value="rf_diode_mixer_hb">RF HB: Pumped Diode Mixer Spectrum</option>
          </select>
        </div>

        <div class="rib-group">
          <button id="btn-save-schem" class="icon-btn" title="Save versioned .spice.json (Ctrl+S)">Save</button>
          <button id="btn-open-schem" class="icon-btn" title="Open saved .spice.json file">Open</button>
          <input id="file-open-schem" type="file" accept=".json,.spice.json" style="display:none" />
          <button id="btn-import-spice" class="icon-btn" title="Import legacy SPICE deck onto schematic">Import SPICE</button>
          <button id="btn-import-ext" class="icon-btn" title="Import LTspice (.asc), KiCad (.kicad_sch), EasyEDA Pro (.esch), Altium ASCII (.SchDoc), or NI Multisim (.ms14/.xml)">Import EDA</button>
          <input id="file-import-ext" type="file" accept=".asc,.kicad_sch,.esch,.epro,.schdoc,.ms14,.ms13,.xml" style="display:none" />
          <button id="btn-import-spicenet" class="icon-btn primary" title="Import hierarchical .spicenet, polyglot .spice.svg, or VeloSim JSON (auto-layout)">Import .spicenet</button>
          <button id="btn-examples-120" class="icon-btn" title="Browse 1,005 curated verified example circuits across 26 categories">Examples (1,005)</button>
        </div>

        <div class="rib-group">
          <button id="btn-undo" class="icon-btn" title="Undo (Ctrl+Z)">Undo</button>
          <button id="btn-redo" class="icon-btn" title="Redo (Ctrl+Y)">Redo</button>
          <button id="btn-rotate" class="icon-btn" title="Rotate selected 90° (Ctrl+R)">Rot 90°</button>
          <button id="btn-mirror" class="icon-btn" title="Mirror horizontal (Ctrl+M)">Mirror</button>
          <button id="btn-bypass" class="icon-btn" title="Cycle Bypass Mode: Normal / Open / Short without deleting wires (Ctrl+Shift+D)">Bypass</button>
          <button id="btn-align-x" class="icon-btn" title="Align all components horizontally">Align Y</button>
          <button id="btn-snap-all" class="icon-btn" title="Snap all components to grid">Snap</button>
          <button id="btn-delete" class="icon-btn danger" title="Delete selected component (Del)">Del</button>
        </div>

        <div class="rib-group">
          <button id="mode-move" class="icon-btn mode-on" title="Select, move with snap lines, or click nets to probe (Esc)">Select / Probe</button>
          <button id="mode-wire" class="icon-btn" title="Click two pins to draw an orthogonal wire; press Space to flip bend (W)">Wire (W)</button>
          <button id="btn-auto-connect" class="icon-btn primary" title="Auto-connect touching pins, wire T-taps, ground/port pins, and aligned floating pins (A)">Auto-Connect (A)</button>
          <button id="btn-gloss-wires" class="icon-btn" title="Run obstacle-aware orthogonal routing gloss pass to remove jogs, U-turns, and overlaps (G)">Gloss Wires (G)</button>
          <button id="btn-auto-layout" class="icon-btn" title="Run topological signal-flow auto-layout on active sheet">Auto-Layout</button>
          <button id="btn-add-directive" class="icon-btn" title="Add SPICE directive / note to sheet (T)">+ Directive</button>
          <button id="btn-add-port" class="icon-btn" title="Add off-sheet / interface port pin (P)">+ Port</button>
        </div>

        <div class="rib-group">
          <select id="grid-style" title="Grid display style">
            <option value="lines">Grid: Lines</option>
            <option value="dots">Grid: Dots</option>
            <option value="off">Grid: Off</option>
          </select>
          <select id="grid-pitch" title="Snap grid pitch">
            <option value="10">10px</option>
            <option value="20" selected>20px</option>
            <option value="40">40px</option>
          </select>
          <label class="chk"><input id="chk-op" type="checkbox" checked /> DC V/I</label>
          <label class="chk" title="Color wires by voltage and animate current-flow dashes"><input id="chk-live-look" type="checkbox" checked /> Live Look</label>
        </div>

        <div class="rib-group">
          <select id="schem-analysis" title="Simulation analysis">
            <option value="tran">TRAN (BDF2) + DC OP</option>
            <option value="ac">AC Sweep + DC OP</option>
            <option value="dc">DC Sweep + DC OP</option>
            <option value="op">DC Operating Point</option>
            <option value="noise">Noise Spectral Density (.NOISE)</option>
            <option value="pz">Pole-Zero Analysis (.PZ)</option>
            <option value="stb">Loop Stability Margins (.STB)</option>
          </select>
          <button id="schem-run" class="icon-btn sim-btn" title="Run native C++26 simulation (F5)">&#9654; Simulate</button>
          <button id="btn-live-run" class="icon-btn primary" title="Start/Pause state-preserving C++26 Live Simulation (streams live scope + hot-swaps edits)">&#9889; Live Run</button>
          <button id="btn-param-sweep" class="icon-btn" title="Open Parametric Family Sweep panel (2-9 real C++26 overlaid curves)">&#128200; Sweep</button>
          <button id="btn-curve-tracer" class="icon-btn" title="Open Semiconductor Curve Tracer (real C++26 2D .DC Id/Ic family curves)">&#128202; Curve Tracer</button>
          <button id="btn-monte-carlo" class="icon-btn" title="Open Monte Carlo Studio (deterministic native C++26 yield histogram, Cp/Cpk)">&#127922; Monte Carlo</button>
          <button id="btn-rf-vna" class="icon-btn" title="Open RF VNA &amp; Smith Chart (.SP S-parameters, VSWR, Touchstone .s2p)">&#128225; RF VNA</button>
          <button id="btn-hb-studio" class="icon-btn" title="Open Harmonic Balance Spectrum &amp; Distortion Studio (.HB)">&#127911; HB Spectrum</button>
          <button id="btn-tol-band" class="icon-btn" title="Compute shaded min/max Live Tolerance Band (±5% component corners)">Tol Band</button>
          <button id="btn-power-flow" class="icon-btn" title="Toggle Energy / Power Flow &amp; SOA Overstress Ledger (Alt+E)">Power Flow</button>
          <button id="btn-auto-step" class="icon-btn" title="Auto-select transient timestep from source edges and RC/LC time constants">Auto Step</button>
          <button id="btn-part-wizard" class="icon-btn" title="Synthesize SPICE .MODEL/.SUBCKT from datasheet numbers">Part Wizard</button>
          <button id="btn-model-compare" class="icon-btn" title="Compare 2-3 SPICE models side-by-side on native C++26 benches">Compare Models</button>
          <button id="btn-mcu-buck" class="icon-btn" title="Interactive Digital Buck Converter with Programmable PI-PWM MCU in the Loop">MCU Buck</button>
          <button id="btn-html-report" class="icon-btn" title="Generate one-click standalone HTML Engineering Report">HTML Report</button>
          <button id="btn-share-interactive-html" class="icon-btn" title="Export self-contained offline Shareable Interactive HTML (schematic + waveform viewer + OP table)">Share HTML</button>
          <button id="btn-calculators" class="icon-btn" title="Open 17 Interactive Engineering Calculators">Calculators</button>
        </div>
      </div>
      <div id="power-flow-banner" style="display:none;padding:6px 12px;background:rgba(15,23,42,0.92);border-bottom:1px solid var(--border);font-size:11.5px;display:none;gap:14px;align-items:center;flex-wrap:wrap"></div>
      <div id="live-deck-bar" class="live-deck" style="display:none">
        <div class="ld-group">
          <button id="btn-live-step1" class="icon-btn" title="Single-step live C++26 solver by 1 timestep">&#9197; Step 1&times;</button>
          <button id="btn-live-reset" class="icon-btn" title="Reset live solver to t = 0 s">&#8634; Reset</button>
          <button id="btn-live-stop" class="icon-btn danger" title="Stop and close C++26 LiveSession">&#9209; Stop</button>
          <select id="sel-live-speed" title="Live simulation speed multiplier">
            <option value="0.25">0.25&times;</option>
            <option value="0.5">0.5&times;</option>
            <option value="1" selected>1&times;</option>
            <option value="2">2&times;</option>
            <option value="4">4&times;</option>
          </select>
          <span id="live-energy-badge" class="ld-badge" title="Total reactive stored energy (½CV² + ½LI²)">E: 0 J</span>
        </div>
        <div class="ld-group">
          <button id="btn-live-snap" class="icon-btn" title="Save C++26 live checkpoint snapshot">&#128248; Snap</button>
          <select id="sel-live-snaps" title="Saved live time-machine snapshots"><option value="">(no snapshots)</option></select>
          <button id="btn-live-rewind" class="icon-btn" title="Rewind solver state to selected snapshot">&#9194; Rewind</button>
          <button id="btn-live-restore" class="icon-btn" title="Rewind solver state AND restore circuit topology/values">&#9194; Restore Ckt</button>
          <button id="btn-live-ghost" class="icon-btn" title="Lock/clear dashed Ghost A/B reference trace on scope">&#128123; Ghost A/B</button>
        </div>
        <div class="ld-group">
          <span style="color:var(--muted);font-size:10.5px">FG:</span>
          <select id="live-fg-src" title="Source to modulate live"></select>
          <select id="live-fg-wave" title="Live waveform shape">
            <option value="dc">DC</option>
            <option value="sin">SIN</option>
            <option value="pulse">PULSE</option>
          </select>
          <input id="live-fg-amp" type="range" min="0.1" max="24" step="0.1" value="5" style="width:68px" title="Amplitude / DC level" />
          <input id="live-fg-freq" type="range" min="1" max="5" step="0.05" value="3" style="width:68px" title="Frequency (10 Hz - 100 kHz log scale)" />
          <span id="live-fg-readout" class="ld-badge">DC 5.0</span>
          <button id="btn-live-glitch" class="icon-btn" title="Inject a live +2V transient glitch pulse (hot-swapped)">&#9889; Glitch +2V</button>
        </div>
        <div class="ld-group">
          <button id="btn-live-trig" class="icon-btn" title="Cycle Scope Edge Trigger Lock (Off / Rising / Falling) to freeze periodic waveforms">&#127919; Trig: Off</button>
          <button id="btn-live-fft" class="icon-btn" title="Toggle Real-Time FFT Spectrum Analyzer &amp; THD% HUD during Live Run">&#128202; Live FFT</button>
          <button id="btn-live-waterfall" class="icon-btn" title="Toggle scrolling FFT Spectrogram Waterfall mode during Live Run">&#127754; Waterfall</button>
          <button id="btn-live-siggen" class="icon-btn" title="Open Live Signal Generator with logarithmic frequency auto-sweep">&#127926; SigGen</button>
          <button id="btn-live-logic" class="icon-btn" title="Toggle synchronized multi-channel Digital Logic Timing Strip during Live Run">&#128246; Logic Strip</button>
          <button id="btn-live-bode" class="icon-btn" title="Run real-time native C++26 AC Bode Network Analyzer (Mag dB, Phase, -3 dB fc, PM/GM)">&#128200; Bode</button>
          <button id="btn-scope-cursors" class="icon-btn" title="Toggle interactive draggable dual scope measurement cursors C1/C2 (dt, Hz, dV, dV/dt)">&#8853; Cursors</button>
          <button id="btn-live-csv" class="icon-btn" title="Export rolling live scope samples to RFC-4180 CSV">&#11015; CSV</button>
          <button id="btn-live-png" class="icon-btn" title="Snapshot live oscilloscope canvas as PNG">&#128247; PNG</button>
          <select id="sel-live-fault" title="Inject a live fault onto the selected component (rewind with Restore Ckt)">
            <option value="">&#128293; Fault Lab...</option>
            <option value="short">Short Selected (1µΩ)</option>
            <option value="open">Open Selected (1TΩ)</option>
            <option value="surge">2× Supply Surge (SOA Stress)</option>
            <option value="clear">Clear All Faults</option>
          </select>
        </div>
      </div>
      <div id="siggen-panel" class="live-deck" style="display:none;background:rgba(15,23,42,0.95);border-bottom:1px solid #a855f7">
        <div class="ld-group">
          <span style="color:#c084fc;font-weight:700;font-size:11px">SIGGEN:</span>
          <select id="sg-src" title="Target source"></select>
          <select id="sg-wave" title="Waveform shape">
            <option value="dc">DC</option>
            <option value="sin" selected>SIN</option>
            <option value="pulse">PULSE</option>
            <option value="square">SQUARE</option>
            <option value="triangle">TRIANGLE</option>
          </select>
          <label style="font-size:10.5px;color:var(--muted)">Amp</label>
          <input id="sg-amp" type="range" min="0.1" max="20" step="0.1" value="5" style="width:68px" />
          <label style="font-size:10.5px;color:var(--muted)">Off</label>
          <input id="sg-offset" type="range" min="-10" max="10" step="0.1" value="0" style="width:60px" />
          <label style="font-size:10.5px;color:var(--muted)">Freq</label>
          <input id="sg-freq" type="range" min="1" max="5" step="0.02" value="3" style="width:76px" title="Log frequency 10 Hz - 100 kHz" />
          <label style="font-size:10.5px;color:var(--muted)">Duty</label>
          <input id="sg-duty" type="range" min="5" max="95" step="1" value="50" style="width:52px" />
          <span id="sg-readout" class="ld-badge">SIN 5.0V +0.0V · 1kHz · 50%</span>
          <input id="sg-sweep-start" type="number" min="1" value="50" style="width:58px" title="Auto-sweep start Hz" />
          <span style="color:var(--muted)">&rarr;</span>
          <input id="sg-sweep-stop" type="number" min="10" value="5000" style="width:64px" title="Auto-sweep stop Hz" />
          <button id="btn-sg-sweep-toggle" class="icon-btn" title="Start/stop logarithmic frequency auto-sweep">Sweep Hz</button>
        </div>
      </div>
      <div id="param-sweep-bar" class="live-deck" style="display:none;background:rgba(15,23,42,0.95);border-bottom:1px solid #38bdf8">
        <div class="ld-group">
          <span style="color:#38bdf8;font-weight:700;font-size:11px">FAMILY SWEEP:</span>
          <select id="swp-comp" title="Component to sweep"></select>
          <select id="swp-param" title="Parameter to sweep"></select>
          <input id="swp-start" type="number" step="any" style="width:76px" title="Start value" placeholder="Start" />
          <span style="color:var(--muted)">&rarr;</span>
          <input id="swp-stop" type="number" step="any" style="width:76px" title="Stop value" placeholder="Stop" />
          <input id="swp-steps" type="number" min="2" max="9" value="5" style="width:46px" title="Number of curves (2-9)" />
          <label style="font-size:11px;color:var(--muted);display:flex;align-items:center;gap:3px"><input id="swp-log" type="checkbox" checked />Log</label>
          <button id="btn-swp-run" class="icon-btn primary" title="Run real C++26 multi-curve family sweep">&#9654; Run Family</button>
          <button id="btn-swp-clear" class="icon-btn" title="Clear family sweep overlay">Clear</button>
        </div>
      </div>
      <div id="curve-tracer-bar" class="live-deck" style="display:none;background:rgba(15,23,42,0.95);border-bottom:1px solid #22d3ee">
        <div class="ld-group">
          <span style="color:#22d3ee;font-weight:700;font-size:11px">CURVE TRACER:</span>
          <select id="ct-target" title="Target semiconductor device"></select>
          <label style="font-size:11px;color:var(--muted);display:flex;align-items:center;gap:3px"><input id="ct-isolated" type="checkbox" checked />Isolated Bench</label>
          <input id="ct-vstart" type="number" step="any" value="0" style="width:62px" title="Primary sweep start (V)" placeholder="V start" />
          <span style="color:var(--muted)">&rarr;</span>
          <input id="ct-vstop" type="number" step="any" value="5" style="width:62px" title="Primary sweep stop (V)" placeholder="V stop" />
          <span style="color:var(--muted);font-size:10.5px">Step:</span>
          <input id="ct-sstart" type="number" step="any" value="1" style="width:62px" title="Step parameter start (Vgs/Ib)" placeholder="S start" />
          <span style="color:var(--muted)">&rarr;</span>
          <input id="ct-sstop" type="number" step="any" value="5" style="width:62px" title="Step parameter stop (Vgs/Ib)" placeholder="S stop" />
          <input id="ct-steps" type="number" min="2" max="9" value="5" style="width:44px" title="Number of curves (2-9)" />
          <button id="btn-ct-run" class="icon-btn primary" title="Run real C++26 2D .DC Curve Tracer">&#9654; Trace</button>
          <button id="btn-ct-clear" class="icon-btn" title="Clear curve tracer overlay">Clear</button>
          <div id="ct-kpi-bar" style="display:inline-flex;gap:6px;align-items:center;margin-left:6px"></div>
        </div>
      </div>
      <div id="mc-studio-bar" class="live-deck" style="display:none;background:rgba(15,23,42,0.95);border-bottom:1px solid #fbbf24">
        <div class="ld-group">
          <span style="color:#fbbf24;font-weight:700;font-size:11px">MONTE CARLO:</span>
          <label style="font-size:10.5px;color:var(--muted)">Runs <input id="mc-runs" type="number" min="5" max="50" value="20" style="width:46px" /></label>
          <label style="font-size:10.5px;color:var(--muted)">Tol% <input id="mc-tol" type="number" min="0.5" max="50" step="0.5" value="5" style="width:48px" /></label>
          <label style="font-size:10.5px;color:var(--muted)">Seed <input id="mc-seed" type="number" value="42" style="width:52px" /></label>
          <select id="mc-metric" title="Output metric">
            <option value="final">Final Value</option>
            <option value="max">Max</option>
            <option value="min">Min</option>
            <option value="peak_to_peak">Peak-to-Peak</option>
            <option value="bandwidth_3db">-3 dB BW (AC)</option>
            <option value="dc_gain_db">DC Gain dB (AC)</option>
          </select>
          <input id="mc-lsl" type="number" step="any" placeholder="LSL" style="width:60px" title="Lower spec limit" />
          <input id="mc-usl" type="number" step="any" placeholder="USL" style="width:60px" title="Upper spec limit" />
          <button id="btn-mc-run" class="icon-btn primary" title="Run deterministic native C++26 Monte Carlo">&#9654; Run MC</button>
          <button id="btn-mc-clear" class="icon-btn" title="Clear Monte Carlo histogram">Clear</button>
          <span id="mc-kpi-bar" style="font-family:var(--mono);font-size:10.5px;color:#4ade80;margin-left:6px"></span>
        </div>
      </div>
      <div id="rf-vna-bar" class="live-deck" style="display:none;flex-direction:column;gap:8px;background:rgba(15,23,42,0.96);border-bottom:1px solid #38bdf8;padding:8px 12px">
        <div class="ld-group" style="flex-wrap:wrap;gap:6px">
          <span style="color:#38bdf8;font-weight:700;font-size:11px">RF VNA / SMITH CHART:</span>
          <label style="font-size:10.5px;color:var(--muted)">fStart (Hz) <input id="vna-fstart" type="number" step="any" value="1000000" style="width:92px" /></label>
          <label style="font-size:10.5px;color:var(--muted)">fStop (Hz) <input id="vna-fstop" type="number" step="any" value="2000000000" style="width:104px" /></label>
          <label style="font-size:10.5px;color:var(--muted)">Pts <input id="vna-pts" type="number" min="11" max="512" value="101" style="width:52px" /></label>
          <label style="font-size:10.5px;color:var(--muted)">Z0 (&Omega;) <input id="vna-z0" type="number" step="any" value="50" style="width:50px" /></label>
          <button id="btn-vna-run" class="icon-btn primary" title="Run native C++26 S-parameter sweep (.SP)">&#9654; Sweep .SP</button>
          <button id="btn-vna-s2p" class="icon-btn" title="Download Touchstone .s2p file" disabled>Download .s2p</button>
          <button id="btn-vna-close" class="icon-btn">Close</button>
          <span id="vna-kpi-bar" style="font-family:var(--mono);font-size:10.5px;color:#7dd3fc;margin-left:6px"></span>
        </div>
        <div style="display:flex;gap:12px;align-items:stretch;flex-wrap:wrap">
          <div id="vna-smith-host" style="flex:0 0 260px;min-height:240px;background:#090d16;border:1px solid #1e293b;border-radius:6px;display:flex;align-items:center;justify-content:center;color:#64748b;font-size:11px">Click Sweep .SP for Smith Chart</div>
          <div id="vna-bode-host" style="flex:1;min-width:300px;min-height:240px;background:#090d16;border:1px solid #1e293b;border-radius:6px;display:flex;align-items:center;justify-content:center;color:#64748b;font-size:11px">S11 / S21 Magnitude (dB) &amp; VSWR</div>
        </div>
      </div>
      <div id="hb-studio-bar" class="live-deck" style="display:none;flex-direction:column;gap:8px;background:rgba(15,23,42,0.96);border-bottom:1px solid #f59e0b;padding:8px 12px">
        <div class="ld-group" style="flex-wrap:wrap;gap:6px">
          <span style="color:#f59e0b;font-weight:700;font-size:11px">HARMONIC BALANCE (.HB):</span>
          <label style="font-size:10.5px;color:var(--muted)">f0 (Hz) <input id="hb-f0" type="number" step="any" value="1000000" style="width:92px" /></label>
          <label style="font-size:10.5px;color:var(--muted)">Harmonics <input id="hb-harms" type="number" min="1" max="31" value="7" style="width:48px" /></label>
          <label style="font-size:10.5px;color:var(--muted)">Signal <input id="hb-sig" type="text" value="v(out)" style="width:80px" /></label>
          <button id="btn-hb-run" class="icon-btn primary" title="Run native C++26 Fourier-Newton Harmonic Balance">&#9654; Solve .HB</button>
          <button id="btn-hb-close" class="icon-btn">Close</button>
          <span id="hb-kpi-bar" style="font-family:var(--mono);font-size:10.5px;color:#fcd34d;margin-left:6px"></span>
        </div>
        <div style="display:flex;gap:12px;align-items:stretch;flex-wrap:wrap">
          <div id="hb-spectrum-host" style="flex:1;min-width:280px;min-height:190px;background:#090d16;border:1px solid #1e293b;border-radius:6px;display:flex;align-items:center;justify-content:center;color:#64748b;font-size:11px">Click Solve .HB for Harmonic Spectrum (dBV)</div>
          <div id="hb-wave-host" style="flex:1;min-width:280px;min-height:190px;background:#090d16;border:1px solid #1e293b;border-radius:6px;display:flex;align-items:center;justify-content:center;color:#64748b;font-size:11px">Steady-State Periodic Waveform</div>
        </div>
      </div>

      <div class="studio-grid">
        <!-- LEFT DOCK: COMPONENT SHELF & NAVIGATOR -->
        <aside class="dock">
          <div class="dock-tabs">
            <button class="dock-tab active" data-dock="left" data-pane="shelf">Component Shelf</button>
            <button class="dock-tab" data-dock="left" data-pane="navigator">Navigator &amp; ERC</button>
          </div>
          <div class="dock-body">
            <div id="left-shelf" class="dock-section active">
              <input id="shelf-filter" placeholder="Search parts &amp; models..." />
              <div class="sec-title"><span>Primitives</span><span>Keys: R C L V I D</span></div>
              <div id="shelf-primitives" class="shelf-grid"></div>
              <div class="sec-title">
                <span>Foundation &amp; Custom Library</span>
                <button id="btn-jump-lib" class="icon-btn" style="padding:2px 6px;font-size:10.5px">+ Custom</button>
              </div>
              <div id="shelf-library" class="shelf-grid"></div>
            </div>

            <div id="left-navigator" class="dock-section">
              <div class="sec-title">
                <span>Sheets &amp; Subsheets</span>
                <button id="btn-sheet-to-part" class="icon-btn primary" style="padding:2px 7px;font-size:10.5px">Save as .SUBCKT</button>
              </div>
              <div id="nav-sheets" class="nav-list"></div>

              <div class="sec-title"><span>Instances (Active Sheet)</span><span id="nav-inst-count">0</span></div>
              <div id="nav-instances" class="nav-list"></div>

              <div class="sec-title"><span>Nets (Click to Probe)</span><span id="nav-net-count">0</span></div>
              <div id="nav-nets" class="nav-list"></div>

              <div class="sec-title"><span>ERC Diagnostics</span><span id="nav-erc-count">0</span></div>
              <div id="nav-erc" class="nav-list"></div>
            </div>
          </div>
        </aside>

        <!-- CENTER STAGE: MULTI-SHEET TAB BAR + INTERACTIVE PAN/ZOOM SCHEMATIC CANVAS -->
        <section id="schem-stage" class="canvas-stage">
          <div id="sheet-bar" class="sheet-bar">
            <div id="sheet-tabs" class="sheet-tabs"></div>
            <div style="display:flex;align-items:center;gap:4px;flex-shrink:0">
              <button id="btn-sheet-parent" class="icon-btn" style="padding:2px 7px;font-size:11px;display:none" title="Return to Root Sheet (Shift+H)">&#8592; Root</button>
              <button id="btn-sheet-add" class="icon-btn" style="padding:2px 7px;font-size:11px" title="Add a new linked subsheet">+ Sheet</button>
              <button id="btn-sheet-rename" class="icon-btn" style="padding:2px 7px;font-size:11px" title="Rename active sheet">Rename</button>
              <button id="btn-sheet-del" class="icon-btn danger" style="padding:2px 7px;font-size:11px;display:none" title="Delete active subsheet">Del Sheet</button>
            </div>
          </div>
          <div id="svg-host"></div>
          <div id="pinned-scopes-layer"></div>
          <div id="live-tune-hud" style="display:none;position:fixed;z-index:9999;pointer-events:none;background:rgba(2,6,23,0.92);border:1px solid #38bdf8;border-radius:6px;padding:3px 8px;color:#e0f2fe;font:700 11px monospace;box-shadow:0 4px 12px rgba(0,0,0,0.45)"></div>
          <div id="dmm-hud" title="Interactive Differential Digital Multimeter — attach Red (+) and Black (−) leads to any schematic nets or clamp I/P onto a part">
            <div class="dmm-head" id="dmm-drag-head">
              <span>&#128223; BENCH DMM</span>
              <div style="display:flex;gap:3px;align-items:center">
                <button id="btn-dmm-mode-v" class="dmm-lead-btn active" style="padding:1px 5px" title="Differential Voltage Mode">V</button>
                <button id="btn-dmm-mode-i" class="dmm-lead-btn" style="padding:1px 5px" title="Branch Current Clamp Mode">I</button>
                <button id="btn-dmm-mode-p" class="dmm-lead-btn" style="padding:1px 5px" title="Power / Thermal / Energy Mode">P</button>
                <button id="btn-dmm-close" style="background:none;border:none;color:#fbbf24;cursor:pointer;font-size:13px;line-height:1">&times;</button>
              </div>
            </div>
            <div class="dmm-lcd">
              <div id="dmm-main-val" class="dmm-main">0.000 V</div>
              <div class="dmm-sub">
                <span id="dmm-rms">Vrms: --</span>
                <span id="dmm-pp">Vpp: --</span>
                <span id="dmm-dc">DC: --</span>
                <span id="dmm-freq">Freq: --</span>
              </div>
              <div class="dmm-bar-bg"><div id="dmm-bar-fill" class="dmm-bar-fill"></div></div>
            </div>
            <div class="dmm-leads">
              <button id="btn-dmm-pos" class="dmm-lead-btn red" title="Click then click any wire net to attach Red (+) probe">+ Red: out</button>
              <button id="btn-dmm-neg" class="dmm-lead-btn blk" title="Click then click any wire net to attach Black (−) probe">− Blk: GND</button>
              <button id="btn-dmm-pick-comp" class="dmm-lead-btn" style="display:none;border-color:#38bdf8;color:#7dd3fc" title="Click then click any schematic component to clamp I/P">Clamp: --</button>
            </div>
          </div>
          <div id="live-hud" class="live-hud" title="Live Voltage Wire Coloring, Current Flow Particles &amp; Thermal Glow">
            <div class="live-grad-wrap">
              <span id="hud-vmin" style="color:#fca5a5">-12V</span>
              <div class="live-grad-bar" title="Negative (coral/red/violet) · 0V (slate) · Positive (gold/emerald/cyan/azure)"></div>
              <span id="hud-vmax" style="color:#86efac">+12V</span>
            </div>
            <button id="hud-scale-mode" class="hud-pill active" title="Toggle between Logarithmic (1mV..1kV) and Auto-Linear (±Vmax) voltage wire color scale">Log</button>
            <button id="hud-toggle-flow" class="hud-pill active" title="Toggle animated 60 fps current-flow particles on wires">Flow</button>
            <button id="hud-toggle-heat" class="hud-pill active" title="Cycle Thermal Glow / FLIR Ironbow Cam / Off">Heat</button>
            <button id="hud-pin-scope" class="hud-pill" title="Pin draggable mini-oscilloscopes for probed nets (or Alt+Click any wire net)">Pin Scope</button>
            <button id="hud-dmm" class="hud-pill" title="Open Floating Differential Digital Multimeter with Red (+) / Black (−) schematic probe leads">DMM</button>
            <span id="hud-time-badge" class="hud-time" title="Click while scrubbed to return to DC OP">DC OP</span>
          </div>
          <div class="zoom-hud">
            <button id="zoom-out" title="Zoom out (-)">−</button>
            <button id="zoom-reset" title="Reset 100%">100%</button>
            <button id="zoom-in" title="Zoom in (+)">+</button>
            <button id="zoom-fit" title="Fit sheet (F)">Fit</button>
          </div>
          <div class="canvas-statusbar">
            <span id="erc-status">Ready — drag parts to see cyan alignment snap guides, or click nets to cross-probe.</span>
            <span id="cursor-coords">X: 0  Y: 0  |  Grid: 20px</span>
          </div>
        </section>

        <!-- RIGHT DOCK: WAVEFORMS/DC OP, INSPECTOR, MULTI-FORMAT EXPORT -->
        <aside class="dock right">
          <div class="dock-tabs">
            <button class="dock-tab active" data-dock="right" data-pane="results">Results &amp; DC V/I</button>
            <button class="dock-tab" data-dock="right" data-pane="inspector">Inspector</button>
            <button class="dock-tab" data-dock="right" data-pane="export">Netlist &amp; Export</button>
          </div>
          <div class="dock-body">
            <!-- RESULTS & WAVEFORMS -->
            <div id="right-results" class="dock-section active">
              <div class="sec-title">
                <span>SPICE Waveform Viewer</span>
                <div style="display:flex;gap:4px;flex-wrap:wrap">
                  <button id="btn-schem-gpu" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Toggle GPU WebGL2 accelerated trace rendering vs Canvas 2D">GPU: Auto</button>
                  <button id="btn-bode-toggle" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Toggle 20*log10 dB scale">dB: Off</button>
                  <button id="btn-schem-phase" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Toggle Bode Phase pane">Phase</button>
                  <button id="btn-schem-fft" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Compute FFT Spectrum &amp; THD%">FFT</button>
                  <button id="btn-schem-eye" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Fold transient waveform into GPU Phosphor Eye Diagram">Eye</button>
                  <button id="btn-schem-xy" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Live XY Lissajous / Phase Portrait mode">XY Phase</button>
                  <button id="btn-schem-logic" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Show synchronized digital/mixed-signal logic strip">Logic</button>
                  <button id="btn-schem-timing" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Automated .MEAS Rise/Fall/Slew/Overshoot/Settling/Period/PropDelay">Timing</button>
                  <button id="btn-schem-pin" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Pin current run as Golden Reference for diff overlay">Pin Ref</button>
                  <button id="btn-schem-diff" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Compare active waveform against pinned Golden Reference with tolerance mask">Diff</button>
                  <button id="btn-schem-live" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Start Live Streaming Oscilloscope from C++26 transient solver">Live</button>
                  <button id="btn-schem-add-pane" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Add synchronized split pane">+ Pane</button>
                  <button id="btn-schem-fit" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Reset X zoom to full sweep (double-click)">Fit</button>
                  <button id="btn-schem-clr-cur" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Clear cursors A &amp; B">Clr A/B</button>
                  <button id="btn-schem-import" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Import external .fst, .vcd, .csv, or SPICE .raw waveform">Import</button>
                  <input id="file-schem-import" type="file" accept=".fst,.vcd,.csv,.raw" style="display:none" />
                  <button id="btn-schem-save-view" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Save .spicewave.json workspace view">Save</button>
                  <button id="btn-schem-load-view" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Load .spicewave.json workspace view">Load</button>
                  <input id="file-schem-view" type="file" accept=".json,.spicewave.json" style="display:none" />
                  <button id="btn-schem-png" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Export plot snapshot as PNG">PNG</button>
                  <button id="btn-schem-fst" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Export compressed FST waveform (Surfer/GTKWave)">FST</button>
                  <button id="btn-schem-vcd" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Export IEEE 1364 VCD waveform">VCD</button>
                  <button id="btn-schem-h5" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Export scientific HDF5 (.h5) waveform (h5py/MATLAB/Julia)">H5</button>
                  <button id="btn-schem-arrow" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Export Apache Arrow IPC (.arrow / Feather v2) waveform (PyArrow/Polars)">Arrow</button>
                  <button id="btn-csv-wave" class="icon-btn" style="padding:2px 6px;font-size:10.5px">CSV</button>
                  <select id="sel-wave-digits" class="icon-btn" style="padding:2px 4px;font-size:10.5px" title="Significant digits for axis &amp; cursor readouts (auto switches to Base+Offset on zoomed ripple)">
                    <option value="auto" selected>Digits: Auto</option>
                    <option value="3">3 sig figs</option>
                    <option value="4">4 sig figs</option>
                    <option value="5">5 sig figs</option>
                    <option value="6">6 sig figs</option>
                    <option value="7">7 sig figs</option>
                    <option value="8">8 sig figs</option>
                    <option value="9">9 sig figs</option>
                  </select>
                </div>
              </div>
              <div id="schem-xy-bar" class="xy-bar" style="display:none">
                <span>XY Phase X:</span><select id="sel-xy-x"></select>
                <span>Y:</span><select id="sel-xy-y"></select>
              </div>
              <div class="wv-math-bar">
                <input id="schem-math-input" placeholder="Trace math: v(in)-v(out), d(v(out)), db(v(out)), v(out)*i(v1)" />
                <button id="btn-schem-math" class="icon-btn primary" style="padding:3px 8px;font-size:10.5px">Add</button>
                <input id="inp-sig-filter" placeholder="Filter signals (V/I)..." style="max-width:150px" title="Filter All Signals list; hover chips to highlight nets on schematic" />
              </div>
              <div style="display:flex;align-items:center;gap:6px;flex-wrap:wrap">
                <div class="chips" id="schem-signals" style="flex:1"></div>
                <span id="schem-notes-chip" class="chip" style="display:none;background:rgba(245,158,11,0.16);border-color:#f59e0b;color:#fde68a;cursor:pointer" title="Simulation, convergence, auto-step, and SOA notes">Notes</span>
              </div>
              <div id="schem-bode-strip" class="wv-bode-strip"></div>
              <div id="bode-kpi-bar" style="display:none;flex-wrap:wrap;gap:5px;padding:4px 6px;background:rgba(2,6,23,0.92);border:1px solid #38bdf8;border-radius:6px;margin-bottom:4px;font-size:10.5px"></div>
              <div id="schem-panes" class="wv-panes">
                <div class="wv-pane-wrap">
                  <canvas id="schem-canvas" class="plot" width="700" height="230"></canvas>
                </div>
              </div>
              <div id="cursor-readout-bar" style="display:none;flex-wrap:wrap;gap:5px;padding:4px 6px;background:rgba(2,6,23,0.92);border:1px solid #475569;border-radius:6px;margin:4px 0;font-size:10.5px"></div>
              <div id="schem-readout" style="font-family:var(--mono);font-size:11px;color:var(--muted)">Drag to zoom · Click=Cursor A · Right-click=Cursor B · Shift+Click net=Diff probe</div>
              <div id="schem-meas-strip" class="wv-meas-strip" style="display:none"></div>

              <div class="sec-title"><span>DC Operating Point (Live Node V &amp; Branch I)</span></div>
              <div class="op-grid">
                <table id="op-v-table">
                  <thead><tr><th>Net</th><th>DC Voltage</th></tr></thead>
                  <tbody></tbody>
                </table>
                <table id="op-i-table">
                  <thead><tr><th>Element</th><th>DC Current</th></tr></thead>
                  <tbody></tbody>
                </table>
              </div>
            </div>

            <!-- INSPECTOR -->
            <div id="right-inspector" class="dock-section">
              <div class="sec-title"><span>Selected Component Properties</span></div>
              <div id="inspector-host" style="display:flex;flex-direction:column;gap:8px"></div>
              <div class="sec-title"><span>All Sheet Components</span></div>
              <div id="comp-editor"></div>
            </div>

            <!-- MULTI-DIALECT NETLIST & ARTIFACT EXPORT -->
            <div id="right-export" class="dock-section">
              <div class="sec-title"><span>Netlist &amp; Publication Export Options</span></div>
              <div style="display:flex;gap:6px;flex-wrap:wrap">
                <select id="export-format" style="flex:1">
                  <option value="spicenet">Flagship Hierarchical Netlist (.spicenet)</option>
                  <option value="polyglot_svg">Polyglot Self-Viewing Schematic (.spice.svg)</option>
                  <option value="velosim">VeloSim Ingestion Package (.velosim.json)</option>
                  <option value="circuit_json">tscircuit-Aligned Circuit JSON (.circuit.json)</option>
                  <option value="spice" selected>SPICE3f5 Canonical (.cir)</option>
                  <option value="ngspice">ngspice Dialect (.cir + .SAVE)</option>
                  <option value="xyce">Xyce Dialect (.cir + .PRINT CSV)</option>
                  <option value="ltspice">LTspice Compatible (.net + .backanno)</option>
                  <option value="spectre">Spectre Dialect (.scs)</option>
                  <option value="cameo">Cameo Script (.cameo)</option>
                  <option value="bom">Bill of Materials (.bom.csv)</option>
                  <option value="bundle">Self-Contained Bundle + SHA-256 (.bundle.json)</option>
                  <option value="json">Versioned Schematic Save (.spice.json)</option>
                  <option value="svg">Vector SVG — Dark Studio (.svg)</option>
                  <option value="svg_light">Publication SVG — Light Print (.svg)</option>
                </select>
                <button id="btn-export-copy" class="icon-btn">Copy</button>
                <button id="btn-export-download" class="icon-btn primary">Download</button>
              </div>
              <div id="export-meta" style="font-family:var(--mono);font-size:11px;color:var(--dim)"></div>
              <textarea id="schem-spice" rows="18" readonly></textarea>
            </div>
          </div>
        </aside>
      </div>
    </section>

    <!-- ========================================================================= -->
    <!-- TAB 2: CUSTOM COMPONENT, VECTOR SYMBOL CANVAS & MODEL LIBRARY STUDIO      -->
    <!-- ========================================================================= -->
    <section id="tab-library" class="tab-pane">
      <div class="split-workspace">
        <div class="card">
          <div style="display:flex;justify-content:space-between;align-items:center;gap:8px;flex-wrap:wrap">
            <h3>Component &amp; Model Library (Foundation + Persistent User Library)</h3>
            <div style="display:flex;gap:5px;align-items:center">
              <button id="btn-lib-export-json" class="icon-btn" title="Export custom library as .spice-lib.json">Export JSON</button>
              <button id="btn-lib-import-json" class="icon-btn" title="Import .spice-lib.json file">Import JSON</button>
              <input id="file-lib-import-json" type="file" accept=".json,.spice-lib.json" style="display:none" />
              <span id="lib-path-badge" class="badge">library.spice-lib.json</span>
            </div>
          </div>
          <div style="display:flex;gap:6px">
            <input id="lib-search" placeholder="Filter by name, category, or attached model..." style="flex:1" />
            <button id="btn-lib-new" class="icon-btn primary">+ New Blank Part</button>
          </div>

          <!-- BULK .LIB / .MOD / .SUB SPICE LIBRARY IMPORTER -->
          <div style="background:var(--surface-2);border:1px solid var(--border);border-radius:8px;padding:10px;display:flex;flex-direction:column;gap:8px">
            <div style="display:flex;justify-content:space-between;align-items:center;gap:8px;flex-wrap:wrap">
              <span style="font-size:11px;font-weight:700;text-transform:uppercase;letter-spacing:0.06em;color:var(--accent)">Bulk Import SPICE .LIB / .MOD / .SUB</span>
              <div style="display:flex;gap:6px;align-items:center">
                <button id="btn-bulk-load-file" class="icon-btn" style="padding:3px 8px;font-size:11px">Load .LIB/.MOD/.SUB File</button>
                <input id="file-bulk-spice" type="file" accept=".lib,.mod,.sub,.cir,.sp,.txt" style="display:none" />
              </div>
            </div>
            <textarea id="bulk-spice-text" rows="4" placeholder="Paste vendor .LIB / .MOD / .SUB text containing .MODEL cards (D, NPN, PNP, NMOS, PMOS, VDMOS, NJF, PJF, NMF, SW, CSW, CORE) and .SUBCKT ... .ENDS blocks..."></textarea>
            <div style="display:flex;gap:8px;align-items:center;flex-wrap:wrap">
              <input id="bulk-spice-cat" value="Vendor Import" placeholder="Default category" style="width:155px" />
              <label class="chk"><input id="bulk-spice-overwrite" type="checkbox" /> Overwrite existing</label>
              <button id="btn-bulk-preview" class="icon-btn">Preview (Dry Run)</button>
              <button id="btn-bulk-import" class="icon-btn sim-btn">Bulk Import All</button>
            </div>
            <div id="bulk-import-status" style="font-family:var(--mono);font-size:11px;color:var(--muted)"></div>
            <div id="bulk-import-preview" style="display:grid;grid-template-columns:repeat(auto-fill,minmax(175px,1fr));gap:6px"></div>
            <div id="bulk-import-diags" style="display:flex;flex-direction:column;gap:3px;font-family:var(--mono);font-size:11px"></div>
          </div>

          <div id="lib-cards" class="lib-cards"></div>
        </div>

        <div class="card" style="overflow-y:auto">
          <div style="display:flex;justify-content:space-between;align-items:center;gap:8px">
            <h3>Custom Symbol Canvas &amp; Attached Model Studio</h3>
            <div style="display:flex;gap:4px">
              <button class="icon-btn" data-tpl="diode">Tpl: Diode</button>
              <button class="icon-btn" data-tpl="mosfet">Tpl: BSIM4</button>
              <button class="icon-btn" data-tpl="subckt">Tpl: .SUBCKT</button>
            </div>
          </div>

          <!-- INTERACTIVE VECTOR SYMBOL DRAWING CANVAS -->
          <div class="sym-studio">
            <div class="sym-toolbar">
              <button class="icon-btn mode-on" data-sym-tool="line" title="Draw snapped line">Line</button>
              <button class="icon-btn" data-sym-tool="rect" title="Draw snapped rectangle">Rect</button>
              <button class="icon-btn" data-sym-tool="circle" title="Draw snapped circle">Circle</button>
              <button class="icon-btn" data-sym-tool="polygon" title="Click points, double-click to finish polygon">Poly</button>
              <button class="icon-btn" data-sym-tool="text" title="Place monospace label on symbol">Text</button>
              <button class="icon-btn" data-sym-tool="pin" title="Place electrical terminal pin">Pin</button>
              <button class="icon-btn" data-sym-tool="select" title="Drag pins on 10px grid">Move Pin</button>
              <span style="width:1px;height:18px;background:var(--border);margin:0 2px"></span>
              <button class="sym-swatch active" data-sym-color="#38bdf8" style="background:#38bdf8" title="Sky"></button>
              <button class="sym-swatch" data-sym-color="#e2e8f0" style="background:#e2e8f0" title="White"></button>
              <button class="sym-swatch" data-sym-color="#10b981" style="background:#10b981" title="Emerald"></button>
              <button class="sym-swatch" data-sym-color="#f59e0b" style="background:#f59e0b" title="Amber"></button>
              <button class="sym-swatch" data-sym-color="#f43f5e" style="background:#f43f5e" title="Rose"></button>
              <label class="chk" style="margin-left:3px"><input id="sym-fill-chk" type="checkbox" /> Fill</label>
              <span style="width:1px;height:18px;background:var(--border);margin:0 2px"></span>
              <button id="sym-undo" class="icon-btn" title="Undo last drawn shape">Undo</button>
              <button id="sym-clear" class="icon-btn danger" title="Clear custom vector shapes (reverts to Symbol Style preset)">Clear</button>
            </div>
            <div class="sym-toolbar">
              <span style="font-size:10.5px;color:var(--dim);font-weight:600">Starters:</span>
              <button class="icon-btn" data-sym-starter="ic" style="padding:2px 7px;font-size:11px">IC Box</button>
              <button class="icon-btn" data-sym-starter="opamp" style="padding:2px 7px;font-size:11px">Op-Amp</button>
              <button class="icon-btn" data-sym-starter="diode" style="padding:2px 7px;font-size:11px">Diode / LED</button>
              <button class="icon-btn" data-sym-starter="pi" style="padding:2px 7px;font-size:11px">Pi Network</button>
              <button class="icon-btn" data-sym-starter="xfmr" style="padding:2px 7px;font-size:11px">Buffer / Amp</button>
            </div>
            <svg id="sym-canvas" viewBox="-60 -40 120 80" xmlns="http://www.w3.org/2000/svg"></svg>
            <div class="sym-meta">
              <span id="sym-status">Draw shapes or place pins on the 10px snap grid (Origin 0,0 marked by crosshair).</span>
              <span id="sym-counts">0 shapes · 2 pins</span>
            </div>
          </div>

          <div class="form-grid">
            <div class="field"><label>Component ID (unique)</label><input id="lib-id" value="user.diode.led_red" /></div>
            <div class="field"><label>Display Name</label><input id="lib-name" value="Red LED (1.8V)" /></div>
            <div class="field"><label>Category</label><input id="lib-cat" value="Custom Library" /></div>
            <div class="field"><label>Base Device Kind</label>
              <select id="lib-kind">
                <option value="spice.diode">spice.diode (D)</option>
                <option value="spice.mosfet">spice.mosfet (M — BSIM/MOS)</option>
                <option value="spice.vdmos">spice.vdmos (M — Power VDMOS)</option>
                <option value="spice.bjt">spice.bjt (Q — Gummel-Poon)</option>
                <option value="spice.jfet">spice.jfet (J — JFET)</option>
                <option value="spice.mesfet">spice.mesfet (Z — Statz/Curtice MESFET)</option>
                <option value="spice.igbt">spice.igbt (Z — Power IGBT)</option>
                <option value="spice.scr">spice.scr (Z — Power SCR Thyristor)</option>
                <option value="spice.triac">spice.triac (Z — Bidirectional Power TRIAC)</option>
                <option value="spice.switch">spice.switch (S — Voltage Switch)</option>
                <option value="spice.cswitch">spice.cswitch (W — Current Switch)</option>
                <option value="spice.core">spice.core (L+CORE — Saturable Core)</option>
                <option value="spice.subckt">spice.subckt (X — Custom Macro)</option>
                <option value="spice.osdi">spice.osdi (X — Compiled Verilog-A)</option>
                <option value="spice.resistor">spice.resistor (R)</option>
                <option value="spice.capacitor">spice.capacitor (C)</option>
                <option value="spice.inductor">spice.inductor (L)</option>
              </select>
            </div>
            <div class="field"><label>Fallback Symbol Style</label>
              <select id="lib-sym">
                <option value="custom">Custom Vector Canvas</option>
                <option value="diode" selected>Diode</option>
                <option value="zener">Zener Diode</option>
                <option value="led">LED</option>
                <option value="schottky">Schottky Diode</option>
                <option value="nmos">NMOS MOSFET</option>
                <option value="pmos">PMOS MOSFET</option>
                <option value="vdmos">N-Ch Power VDMOS</option>
                <option value="pvdmos">P-Ch Power VDMOS</option>
                <option value="npn">NPN BJT</option>
                <option value="pnp">PNP BJT</option>
                <option value="jfet">JFET</option>
                <option value="mesfet">RF MESFET</option>
                <option value="switch">Voltage Switch (SW)</option>
                <option value="cswitch">Current Switch (CSW)</option>
                <option value="core">Saturable Core (CORE)</option>
                <option value="opamp">Op-Amp Triangle</option>
                <option value="ic_box">IC / Subcircuit Block</option>
              </select>
            </div>
            <div class="field"><label>Attached Model Kind</label>
              <select id="lib-mkind">
                <option value="spiceModelCard">SPICE .MODEL Card</option>
                <option value="subcircuit">SPICE .SUBCKT Block</option>
                <option value="osdi">Compiled Verilog-A (.OSDI)</option>
              </select>
            </div>
          </div>
          <div class="form-grid">
            <div class="field"><label>Attached Model / Subckt Name</label><input id="lib-mname" value="LED_RED" /></div>
            <div class="field"><label>Description</label><input id="lib-desc" value="Custom red GaAsP LED with attached SPICE .MODEL card." /></div>
          </div>
          <div class="form-grid">
            <div class="field">
              <label>Ordered Pins (name,x,y,role — Netlist Order!)</label>
              <textarea id="lib-pins" rows="3">p,-40,0,anode
n,40,0,cathode</textarea>
            </div>
            <div class="field">
              <label>Default Parameters (key=value per line)</label>
              <textarea id="lib-params" rows="3">is_amps=1e-20
n_emission=1.85</textarea>
            </div>
          </div>
          <div class="field">
            <label>Attached SPICE Model / .SUBCKT Definition</label>
            <textarea id="lib-model-text" rows="5">.MODEL LED_RED D(IS=1e-20 N=1.85 RS=4.0 CJO=15p)</textarea>
          </div>
          <div style="display:flex;gap:8px;align-items:center">
            <button id="btn-lib-save" class="icon-btn primary">Save Component to Library</button>
            <button id="btn-lib-save-place" class="icon-btn sim-btn">Save &amp; Place on Schematic</button>
            <span id="lib-status" style="font-family:var(--mono);font-size:11.5px;color:var(--muted)"></span>
          </div>
        </div>
      </div>
    </section>

    <!-- ========================================================================= -->
    <!-- TAB 3: FULL-ENGINE SPICE3f5 / SPECTRE / BSIM4 / RF DECK WORKBENCH         -->
    <!-- ========================================================================= -->
    <section id="tab-deck" class="tab-pane">
      <div class="split-workspace">
        <div class="card">
          <h3>SPICE3f5 / Spectre / BSIM4 / RF / LTRA / TRNOISE Netlist Studio</h3>
          <div style="display:flex;flex-wrap:wrap;gap:6px">
            <select id="deck-preset">
              <option value="bsim4">BSIM4 (LEVEL=54) CMOS Inverter (.DC)</option>
              <option value="spectre">Spectre Dialect CMOS Subckt (.DC)</option>
              <option value="rf_hb">Pumped Diode RF Mixer (.HB)</option>
              <option value="rf_pss">Pumped Diode RF Detector (.PSS)</option>
              <option value="ltra">Lossy 50-Ohm LTRA Line (.AC)</option>
              <option value="trnoise">TRNOISE RC Low-Pass Filter (.TRAN)</option>
            </select>
            <select id="deck-analysis">
              <option value="dc">DC Sweep</option>
              <option value="op">DC OP</option>
              <option value="ac">AC Sweep</option>
              <option value="tran">Transient</option>
              <option value="hb">Harmonic Balance (.HB)</option>
              <option value="pss">Periodic Steady-State (.PSS)</option>
              <option value="noise">Noise (.NOISE)</option>
              <option value="sp">S-Parameters (.SP)</option>
            </select>
            <button id="deck-run" class="icon-btn sim-btn">&#9654; Run Native C++20 Engine</button>
          </div>
          <textarea id="deck-text" rows="16"></textarea>
          <div style="display:flex;flex-wrap:wrap;gap:8px;align-items:center;font-size:12px">
            <label>Source: <input id="deck-src" value="Vin" size="8" /></label>
            <label>Start: <input id="deck-start" value="0" size="7" /></label>
            <label>Stop: <input id="deck-stop" value="1.2" size="7" /></label>
            <label>Step/Pts: <input id="deck-step" value="0.05" size="7" /></label>
          </div>
          <div id="deck-status" style="font-family:var(--mono);font-size:11.5px;color:var(--muted)"></div>
        </div>
        <div class="card">
          <div class="wv-toolbar">
            <h3 style="margin:0">SPICE / RF Waveform Viewer</h3>
            <div style="display:flex;gap:4px;flex-wrap:wrap">
              <button id="btn-deck-gpu" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Toggle GPU WebGL2 accelerated trace rendering vs Canvas 2D">GPU: Auto</button>
              <button id="btn-deck-db" class="icon-btn" style="padding:2px 6px;font-size:10.5px">dB: Off</button>
              <button id="btn-deck-phase" class="icon-btn" style="padding:2px 6px;font-size:10.5px">Phase</button>
              <button id="btn-deck-smith" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Toggle Smith Chart for complex S-parameters">Smith</button>
              <button id="btn-deck-fft" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Compute FFT Spectrum &amp; THD%">FFT</button>
              <button id="btn-deck-eye" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Fold transient waveform into GPU Phosphor Eye Diagram">Eye</button>
              <button id="btn-deck-logic" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Show synchronized digital/mixed-signal logic strip">Logic</button>
              <button id="btn-deck-timing" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Automated .MEAS Rise/Fall/Slew/Overshoot/Settling/Period/PropDelay">Timing</button>
              <button id="btn-deck-pin" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Pin current run as Golden Reference for diff overlay">Pin Ref</button>
              <button id="btn-deck-diff" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Compare active waveform against pinned Golden Reference with tolerance mask">Diff</button>
              <button id="btn-deck-live" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Start Live Streaming Oscilloscope from C++26 transient solver">Live</button>
              <button id="btn-deck-add-pane" class="icon-btn" style="padding:2px 6px;font-size:10.5px">+ Pane</button>
              <button id="btn-deck-fit" class="icon-btn" style="padding:2px 6px;font-size:10.5px">Fit</button>
              <button id="btn-deck-clr-cur" class="icon-btn" style="padding:2px 6px;font-size:10.5px">Clr A/B</button>
              <button id="btn-deck-import" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Import external .fst, .vcd, .csv, or SPICE .raw waveform">Import</button>
              <input id="file-deck-import" type="file" accept=".fst,.vcd,.csv,.raw" style="display:none" />
              <button id="btn-deck-save-view" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Save .spicewave.json workspace view">Save</button>
              <button id="btn-deck-load-view" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Load .spicewave.json workspace view">Load</button>
              <input id="file-deck-view" type="file" accept=".json,.spicewave.json" style="display:none" />
              <button id="btn-deck-png" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Export plot snapshot as PNG">PNG</button>
              <button id="btn-deck-fst" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Export compressed FST waveform (Surfer/GTKWave)">FST</button>
              <button id="btn-deck-vcd" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Export IEEE 1364 VCD waveform">VCD</button>
              <button id="btn-deck-h5" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Export scientific HDF5 (.h5) waveform (h5py/MATLAB/Julia)">H5</button>
              <button id="btn-deck-arrow" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Export Apache Arrow IPC (.arrow / Feather v2) waveform (PyArrow/Polars)">Arrow</button>
              <button id="btn-deck-surfer" class="icon-btn" style="padding:2px 6px;font-size:10.5px" title="Export FST and send WCP load command to external Surfer viewer">Surfer</button>
            </div>
          </div>
          <div class="wv-math-bar">
            <input id="deck-math-input" placeholder="Trace math: v(in)-v(out), db(v(out)), ph(v(out)), d(v(out)), integ(v(out))" />
            <button id="btn-deck-math" class="icon-btn primary" style="padding:3px 8px;font-size:10.5px">Add</button>
          </div>
          <div class="chips" id="deck-signals"></div>
          <div id="deck-bode-strip" class="wv-bode-strip"></div>
          <div id="deck-panes" class="wv-panes">
            <div class="wv-pane-wrap">
              <canvas id="deck-canvas" class="plot" style="height:310px" width="700" height="310"></canvas>
            </div>
          </div>
          <div id="deck-readout" style="font-family:var(--mono);font-size:11.5px;color:var(--muted)">Drag to zoom · Wheel to zoom · Shift+Drag to pan · Click=Cursor A · Right-click=Cursor B</div>
          <div id="deck-meas-strip" class="wv-meas-strip" style="display:none"></div>
        </div>
      </div>
    </section>

    <!-- ========================================================================= -->
    <!-- TAB 4: PARALLEL CORNER CAMPAIGN                                           -->
    <!-- ========================================================================= -->
    <section id="tab-campaign" class="tab-pane">
      <div class="split-workspace">
        <div class="card">
          <h3>Parallel Multi-Corner Campaign (CampaignRunner)</h3>
          <div style="display:flex;flex-wrap:wrap;gap:8px;align-items:center;font-size:12px">
            <label>Vdd (V): <input id="camp-vdd" value="10" size="6" /></label>
            <label>R1 (Ohm): <input id="camp-r1" value="1000" size="7" /></label>
            <label>R2 Corners: <input id="camp-r2" value="500,1000,2000,4000,9000" size="24" /></label>
            <button id="camp-run" class="icon-btn sim-btn">&#9654; Run OP Sweep</button>
            <button id="camp-run-env" class="icon-btn primary" title="Run parallel transient RC corners with Min/Max/±3σ shaded envelope">&#9654; Corner Envelope (±3σ)</button>
            <button id="camp-run-mc" class="icon-btn" title="Run parallel Gaussian Monte Carlo campaign with Yield% and Cp/Cpk Histogram">&#9654; MC Histogram &amp; Cpk</button>
          </div>
          <table id="camp-table">
            <thead><tr><th>Case</th><th>R2 (Ohm)</th><th>Status</th><th>V(out) (V)</th></tr></thead>
            <tbody></tbody>
          </table>
        </div>
        <div class="card">
          <div class="wv-toolbar">
            <h3 style="margin:0">Corner Trajectory &amp; Envelope Plot</h3>
            <span id="camp-env-badge" class="badge" style="font-family:var(--mono);font-size:10.5px">Mode: OP Sweep</span>
          </div>
          <canvas id="camp-canvas" class="plot" style="height:320px" width="700" height="320"></canvas>
        </div>
      </div>
    </section>

    <!-- ========================================================================= -->
    <!-- TAB 5: CAMEO SCRIPT STUDIO (HERMETIC .CAMEO + SHARPUNITS + LIVE SIM)      -->
    <!-- ========================================================================= -->
    <section id="tab-cameo" class="tab-pane">
      <div class="split-workspace">
        <div class="card">
          <h3>Cameo Netlist &amp; Simulation Studio (.cameo + SharpUnits)</h3>
          <div style="display:flex;flex-wrap:wrap;gap:6px;align-items:center">
            <select id="cameo-preset" style="flex:1;min-width:200px">
              <option value="rc_units">RC Low-Pass Filter + SharpUnits + Live AC/TRAN</option>
              <option value="velosim_pcb">Mixed-Signal VeloSim + PCB Layout + DRC</option>
              <option value="corner_sweep">4-Corner Parallel Divider Sweep</option>
            </select>
            <button id="cameo-run" class="icon-btn sim-btn">&#9654; Run .cameo Live</button>
            <button id="cameo-load-schem" class="icon-btn primary" disabled>Load into Schematic</button>
          </div>
          <textarea id="cameo-editor" rows="20" style="font-family:var(--mono);font-size:12px;line-height:1.45"></textarea>
          <div id="cameo-status" style="font-family:var(--mono);font-size:11.5px;color:var(--muted)">Ready — edit Cameo script and click Run .cameo Live.</div>
        </div>
        <div class="card">
          <div style="display:flex;justify-content:space-between;align-items:center;gap:8px;flex-wrap:wrap">
            <h3>Assertions, Provenance &amp; Generated Artifacts</h3>
            <span id="cameo-hashes" class="badge" style="font-family:var(--mono);font-size:10.5px">Hashes: —</span>
          </div>
          <table id="cameo-assert-table">
            <thead><tr><th>Assertion</th><th>Status</th><th>Detail</th></tr></thead>
            <tbody><tr><td colspan="3" style="color:var(--muted)">Run a .cameo script to see live simulation assertions.</td></tr></tbody>
          </table>
          <div style="display:flex;gap:6px;align-items:center">
            <select id="cameo-out-view" style="flex:1">
              <option value="spicenet">Generated Flagship Netlist (.spicenet)</option>
              <option value="velosim">VeloSim Ingestion Package (velosim.netlist.v1)</option>
              <option value="circuit_json">tscircuit / FieldworkPCB Circuit JSON</option>
              <option value="stdout">Stdout &amp; Diagnostics</option>
            </select>
            <button id="cameo-copy-out" class="icon-btn">Copy</button>
          </div>
          <textarea id="cameo-output" rows="12" readonly style="font-family:var(--mono);font-size:11.5px"></textarea>
        </div>
      </div>
    </section>
  </main>

  <!-- KEYBOARD SHORTCUTS & IMPORT SPICE MODAL -->
  <div id="modal-backdrop" class="modal-backdrop">
    <div class="modal" id="modal-content"></div>
  </div>

  <script>
    const COLORS = ['#38bdf8', '#f43f5e', '#10b981', '#f59e0b', '#a855f7', '#14b8a6'];

    function fmtEng(v, unit) {
      if (!Number.isFinite(v)) return 'NaN ' + unit;
      const a = Math.abs(v);
      if (a < 1e-15) return '0.00 ' + unit;
      if (a >= 1e9) return (v / 1e9).toFixed(2) + ' G' + unit;
      if (a >= 1e6) return (v / 1e6).toFixed(2) + ' M' + unit;
      if (a >= 1e3) return (v / 1e3).toFixed(2) + ' k' + unit;
      if (a >= 1) return v.toFixed(2) + ' ' + unit;
      if (a >= 1e-3) return (v * 1e3).toFixed(2) + ' m' + unit;
      if (a >= 1e-6) return (v * 1e6).toFixed(2) + ' u' + unit;
      if (a >= 1e-9) return (v * 1e9).toFixed(2) + ' n' + unit;
      if (a >= 1e-12) return (v * 1e12).toFixed(2) + ' p' + unit;
      return (v * 1e15).toFixed(2) + ' f' + unit;
    }

    const PRIMITIVE_SHELF = [
      { kind: 'spice.resistor', prefix: 'R', name: 'Resistor', tag: 'R (Key: R)', params: { ohms: 1000.0 }, svg: '<svg viewBox="-45 -22 90 44"><polyline points="-38,0 -22,0 -18,-9 -10,9 -2,-9 6,9 14,-9 20,0 38,0" fill="none" stroke="#e2e8f0" stroke-width="2.4"/></svg>' },
      { kind: 'spice.capacitor', prefix: 'C', name: 'Capacitor', tag: 'C (Key: C)', params: { farads: 1e-6, ic_volts: 0.0 }, svg: '<svg viewBox="-45 -22 90 44"><line x1="-38" y1="0" x2="-5" y2="0" stroke="#e2e8f0" stroke-width="2.4"/><line x1="-5" y1="-13" x2="-5" y2="13" stroke="#e2e8f0" stroke-width="2.8"/><line x1="5" y1="-13" x2="5" y2="13" stroke="#e2e8f0" stroke-width="2.8"/><line x1="5" y1="0" x2="38" y2="0" stroke="#e2e8f0" stroke-width="2.4"/></svg>' },
      { kind: 'spice.inductor', prefix: 'L', name: 'Inductor', tag: 'L (Key: L)', params: { henries: 1e-3 }, svg: '<svg viewBox="-45 -22 90 44"><path d="M -38 0 L -20 0 A 5 5 0 0 1 -10 0 A 5 5 0 0 1 0 0 A 5 5 0 0 1 10 0 A 5 5 0 0 1 20 0 L 38 0" fill="none" stroke="#e2e8f0" stroke-width="2.4"/></svg>' },
      { kind: 'spice.vsrc', prefix: 'V', name: 'Voltage Src', tag: 'V (Key: V)', params: { dc_volts: 5.0, ac_mag: 1.0 }, svg: '<svg viewBox="-45 -22 90 44"><circle cx="0" cy="0" r="15" fill="none" stroke="#38bdf8" stroke-width="2.2"/><text x="-6" y="4" fill="#f8fafc" font-size="11" font-family="monospace">+</text><text x="4" y="4" fill="#94a3b8" font-size="11" font-family="monospace">-</text></svg>' },
      { kind: 'spice.isrc', prefix: 'I', name: 'Current Src', tag: 'I (Key: I)', params: { dc_amps: 1e-3 }, svg: '<svg viewBox="-45 -22 90 44"><circle cx="0" cy="0" r="15" fill="none" stroke="#a855f7" stroke-width="2.2"/><line x1="-8" y1="0" x2="8" y2="0" stroke="#f8fafc" stroke-width="2"/><polyline points="3,-5 9,0 3,5" fill="none" stroke="#f8fafc" stroke-width="2"/></svg>' },
      { kind: 'spice.diode', prefix: 'D', name: 'Diode', tag: 'D (Key: D)', params: { is_amps: 1e-14, n_emission: 1.0 }, svg: '<svg viewBox="-45 -22 90 44"><line x1="-38" y1="0" x2="-10" y2="0" stroke="#e2e8f0" stroke-width="2.2"/><polygon points="-10,-10 -10,10 10,0" fill="#1e293b" stroke="#f43f5e" stroke-width="2.2"/><line x1="10" y1="-10" x2="10" y2="10" stroke="#f43f5e" stroke-width="2.5"/><line x1="10" y1="0" x2="38" y2="0" stroke="#e2e8f0" stroke-width="2.2"/></svg>' },
      { kind: 'spice.vcvs', prefix: 'E', name: 'VCVS (E)', tag: 'E-source', params: { gain: 10.0 }, svg: '<svg viewBox="-45 -22 90 44"><polygon points="0,-16 20,0 0,16 -20,0" fill="#1e293b" stroke="#38bdf8" stroke-width="2"/><text x="0" y="4" text-anchor="middle" fill="#f8fafc" font-size="11" font-family="monospace">E</text></svg>' },
      { kind: 'spice.vccs', prefix: 'G', name: 'VCCS (G)', tag: 'G-source', params: { siemens: 1e-3 }, svg: '<svg viewBox="-45 -22 90 44"><polygon points="0,-16 20,0 0,16 -20,0" fill="#1e293b" stroke="#38bdf8" stroke-width="2"/><text x="0" y="4" text-anchor="middle" fill="#f8fafc" font-size="11" font-family="monospace">G</text></svg>' },
      { kind: 'spice.toggle', prefix: 'SW', name: 'Toggle Switch', tag: 'Live Click', params: { closed: 1.0, ron_ohms: 1e-3, roff_ohms: 1e12 }, svg: '<svg viewBox="-45 -22 90 44"><line x1="-36" y1="0" x2="-14" y2="0" stroke="#e2e8f0" stroke-width="2.2"/><line x1="14" y1="0" x2="36" y2="0" stroke="#e2e8f0" stroke-width="2.2"/><circle cx="-14" cy="0" r="3" fill="#22c55e"/><circle cx="14" cy="0" r="3" fill="#22c55e"/><line x1="-14" y1="0" x2="13" y2="-11" stroke="#22c55e" stroke-width="2.8" stroke-linecap="round"/></svg>' },
      { kind: 'spice.button', prefix: 'BTN', name: 'Pushbutton', tag: 'Hold Live', params: { pressed: 0.0, ron_ohms: 1e-3, roff_ohms: 1e12 }, svg: '<svg viewBox="-45 -24 90 46"><line x1="-36" y1="0" x2="-14" y2="0" stroke="#e2e8f0" stroke-width="2.2"/><line x1="14" y1="0" x2="36" y2="0" stroke="#e2e8f0" stroke-width="2.2"/><circle cx="-14" cy="0" r="3" fill="#38bdf8"/><circle cx="14" cy="0" r="3" fill="#38bdf8"/><line x1="-15" y1="-10" x2="15" y2="-10" stroke="#38bdf8" stroke-width="2.8"/><line x1="0" y1="-10" x2="0" y2="-18" stroke="#38bdf8" stroke-width="2.2"/><rect x="-10" y="-22" width="20" height="5" rx="2" fill="#38bdf8"/></svg>' },
      { kind: 'spice.spdt', prefix: 'SW', name: 'SPDT Switch', tag: 'A/B Live', params: { throw: 0.0, ron_ohms: 1e-3, roff_ohms: 1e12 }, svg: '<svg viewBox="-45 -26 90 52"><line x1="-38" y1="0" x2="-14" y2="0" stroke="#e2e8f0" stroke-width="2.2"/><line x1="14" y1="-16" x2="38" y2="-16" stroke="#e2e8f0" stroke-width="2.2"/><line x1="14" y1="16" x2="38" y2="16" stroke="#e2e8f0" stroke-width="2.2"/><circle cx="-14" cy="0" r="3" fill="#38bdf8"/><circle cx="14" cy="-16" r="3" fill="#38bdf8"/><circle cx="14" cy="16" r="3" fill="#f59e0b"/><line x1="-14" y1="0" x2="14" y2="-15" stroke="#38bdf8" stroke-width="2.8" stroke-linecap="round"/></svg>' },
      { kind: 'spice.pot', prefix: 'POT', name: 'Potentiometer', tag: 'Live Wheel', params: { ohms: 10000.0, wiper: 0.5 }, svg: '<svg viewBox="-45 -24 90 46"><polyline points="-36,0 -22,0 -18,-8 -10,8 -2,-8 6,8 14,-8 20,0 36,0" fill="none" stroke="#e2e8f0" stroke-width="2.2"/><line x1="0" y1="-22" x2="0" y2="-11" stroke="#38bdf8" stroke-width="2"/><polygon points="0,-6 -4.5,-13 4.5,-13" fill="#38bdf8"/></svg>' },
      { kind: 'spice.relay', prefix: 'K', name: 'Relay SPDT', tag: 'Coil Live', params: { v_pull: 3.5, coil_ohms: 250.0, coil_henries: 10e-3 }, svg: '<svg viewBox="-45 -28 90 56"><rect x="-26" y="-22" width="18" height="44" rx="2" fill="#1e293b" stroke="#f59e0b" stroke-width="1.8"/><line x1="-22" y1="-12" x2="-12" y2="-8" stroke="#f59e0b" stroke-width="1.6"/><line x1="-22" y1="-2" x2="-12" y2="2" stroke="#f59e0b" stroke-width="1.6"/><line x1="-22" y1="8" x2="-12" y2="12" stroke="#f59e0b" stroke-width="1.6"/><line x1="22" y1="0" x2="10" y2="18" stroke="#f59e0b" stroke-width="2.5" stroke-linecap="round"/><circle cx="10" cy="-18" r="2.6" fill="#22c55e"/><circle cx="10" cy="18" r="2.6" fill="#f59e0b"/><circle cx="22" cy="0" r="2.6" fill="#e2e8f0"/></svg>' },
      { kind: 'spice.sevenseg', prefix: 'DISP', name: '7-Seg LED', tag: 'Live 7-Seg', params: { r_seg_ohms: 220.0 }, svg: '<svg viewBox="-45 -32 90 64"><rect x="-20" y="-28" width="40" height="56" rx="4" fill="#0f172a" stroke="#475569" stroke-width="1.8"/><polygon points="-7,-22 9,-22 12,-19 9,-16 -7,-16 -10,-19" fill="#ef4444"/><polygon points="10,-17 14,-14 14,-1 10,2 7,-1 7,-14" fill="#ef4444"/><polygon points="10,4 14,7 14,20 10,23 7,20 7,7" fill="#ef4444"/><polygon points="-7,20 9,20 12,23 9,26 -7,26 -10,23" fill="#ef4444"/><polygon points="-9,4 -6,7 -6,20 -9,23 -13,20 -13,7" fill="#1e293b"/><polygon points="-9,-17 -6,-14 -6,-1 -9,2 -13,-1 -13,-14" fill="#1e293b"/><polygon points="-7,-1 9,-1 12,2 9,5 -7,5 -10,2" fill="#ef4444"/></svg>' },
      { kind: 'spice.fuse', prefix: 'F', name: 'Fuse', tag: 'Trip Live', params: { i_rating_amps: 0.1, r_cold_ohms: 0.2, blown: 0.0 }, svg: '<svg viewBox="-36 -18 72 36"><line x1="-30" y1="0" x2="-14" y2="0" stroke="#e2e8f0" stroke-width="2"/><line x1="14" y1="0" x2="30" y2="0" stroke="#e2e8f0" stroke-width="2"/><rect x="-14" y="-8" width="28" height="16" rx="3" fill="#0f172a" stroke="#94a3b8" stroke-width="1.6"/><path d="M -12 0 C -6 -7, -2 -7, 0 0 C 2 7, 6 7, 12 0" fill="none" stroke="#fbbf24" stroke-width="2"/></svg>' },
      { kind: 'spice.logic_in', prefix: 'IN', name: 'Logic In', tag: '0/1 Click', params: { state: 1.0, v_high: 5.0 }, svg: '<svg viewBox="-30 -20 60 40"><line x1="10" y1="0" x2="26" y2="0" stroke="#e2e8f0" stroke-width="2"/><rect x="-18" y="-13" width="28" height="26" rx="5" fill="#0f172a" stroke="#22c55e" stroke-width="2"/><text x="-4" y="5" text-anchor="middle" fill="#4ade80" font-size="14" font-family="monospace" font-weight="bold">1</text></svg>' },
      { kind: 'spice.logic_probe', prefix: 'P', name: 'Logic Probe', tag: 'H/L Live', params: { v_th: 2.5, r_in_ohms: 1e7 }, svg: '<svg viewBox="-30 -20 60 40"><line x1="-26" y1="0" x2="-10" y2="0" stroke="#e2e8f0" stroke-width="2"/><circle cx="4" cy="0" r="12" fill="#15803d" stroke="#4ade80" stroke-width="2"/><text x="4" y="5" text-anchor="middle" fill="#dcfce7" font-size="13" font-family="monospace" font-weight="bold">H</text></svg>' },
      { kind: 'spice.gate', prefix: 'U', name: 'Logic Gate', tag: 'Cycle Type', params: { gate_type: 0.0, vdd: 5.0, v_th: 2.5 }, svg: '<svg viewBox="-40 -26 80 52"><line x1="-36" y1="-12" x2="-20" y2="-12" stroke="#e2e8f0" stroke-width="1.8"/><line x1="-36" y1="12" x2="-20" y2="12" stroke="#e2e8f0" stroke-width="1.8"/><line x1="20" y1="0" x2="36" y2="0" stroke="#e2e8f0" stroke-width="1.8"/><rect x="-20" y="-18" width="40" height="36" rx="5" fill="#0f172a" stroke="#38bdf8" stroke-width="2"/><text x="0" y="4" text-anchor="middle" fill="#7dd3fc" font-size="10" font-family="monospace" font-weight="bold">AND</text></svg>' },
      { kind: 'spice.tline', prefix: 'T', name: 'T-Line (50Ω)', tag: 'RF Coax', params: { z0_ohms: 50.0, td_s: 250e-12 }, svg: '<svg viewBox="-45 -24 90 48"><line x1="-40" y1="-14" x2="-22" y2="-14" stroke="#e2e8f0" stroke-width="2"/><line x1="-40" y1="14" x2="-22" y2="14" stroke="#e2e8f0" stroke-width="2"/><line x1="22" y1="-14" x2="40" y2="-14" stroke="#e2e8f0" stroke-width="2"/><line x1="22" y1="14" x2="40" y2="14" stroke="#e2e8f0" stroke-width="2"/><rect x="-22" y="-14" width="44" height="28" rx="6" fill="#0f172a" stroke="#38bdf8" stroke-width="2"/><ellipse cx="-22" cy="0" rx="4" ry="14" fill="#1e293b" stroke="#38bdf8" stroke-width="1.6"/><text x="2" y="3" text-anchor="middle" fill="#7dd3fc" font-size="8" font-family="monospace" font-weight="bold">TL</text></svg>' },
      { kind: 'spice.rf_port', prefix: 'P', name: 'RF Port 50Ω', tag: '.SP Port', params: { port_num: 1.0, z0_ohms: 50.0, dc_volts: 0.0, ac_mag: 0.0 }, svg: '<svg viewBox="-40 -22 80 44"><line x1="-34" y1="0" x2="-16" y2="0" stroke="#e2e8f0" stroke-width="2"/><line x1="16" y1="0" x2="34" y2="0" stroke="#e2e8f0" stroke-width="2"/><polygon points="-16,0 0,-16 16,0 0,16" fill="#0f172a" stroke="#f59e0b" stroke-width="2"/><text x="0" y="3" text-anchor="middle" fill="#fbbf24" font-size="8" font-family="monospace" font-weight="bold">P1</text></svg>' }
    ];

    const SCHEM_PRESETS = {
      divider: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'resistive_divider',
        rootSheet: {
          sheetId: 'root', title: 'Resistive Divider', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'V1', deviceKindId: 'spice.vsrc', x: 80, y: 160, rotationDegrees: 90, parameters: { dc_volts: 10.0, ac_mag: 1.0 } },
            { instanceId: 'R1', deviceKindId: 'spice.resistor', x: 220, y: 80, rotationDegrees: 0, parameters: { ohms: 1000.0 } },
            { instanceId: 'R2', deviceKindId: 'spice.resistor', x: 340, y: 160, rotationDegrees: 90, parameters: { ohms: 2000.0 } }
          ],
          nets: [
            { netName: 'in', connectedPins: [{ instanceId: 'V1', pinName: 'p' }, { instanceId: 'R1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'R1', pinName: 'n' }, { instanceId: 'R2', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'V1', pinName: 'n' }, { instanceId: 'R2', pinName: 'n' }], isGlobalGround: true }
          ],
          ports: [{ name: 'in', x: 80, y: 60, direction: 'in' }, { name: 'out', x: 420, y: 80, direction: 'out' }]
        }
      },
      rc: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'rc_lowpass_filter',
        rootSheet: {
          sheetId: 'root', title: 'RC Low-Pass Filter', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'V1', deviceKindId: 'spice.vsrc', x: 80, y: 160, rotationDegrees: 90, parameters: { dc_volts: 5.0, ac_mag: 1.0 } },
            { instanceId: 'R1', deviceKindId: 'spice.resistor', x: 220, y: 80, rotationDegrees: 0, parameters: { ohms: 1000.0 } },
            { instanceId: 'C1', deviceKindId: 'spice.capacitor', x: 340, y: 160, rotationDegrees: 90, parameters: { farads: 1e-6, ic_volts: 0.0 } }
          ],
          nets: [
            { netName: 'in', connectedPins: [{ instanceId: 'V1', pinName: 'p' }, { instanceId: 'R1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'R1', pinName: 'n' }, { instanceId: 'C1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'V1', pinName: 'n' }, { instanceId: 'C1', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      diode: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'diode_1n4148_bias',
        rootSheet: {
          sheetId: 'root', title: '1N4148 Diode Bias', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'V1', deviceKindId: 'spice.vsrc', x: 80, y: 160, rotationDegrees: 90, parameters: { dc_volts: 5.0, ac_mag: 0.1 } },
            { instanceId: 'R1', deviceKindId: 'spice.resistor', x: 220, y: 80, rotationDegrees: 0, parameters: { ohms: 1000.0 } },
            { instanceId: 'D1', deviceKindId: 'spice.diode', x: 340, y: 160, rotationDegrees: 90, parameters: { is_amps: 2.52e-9, n_emission: 1.752 }, modelName: 'D1N4148', libraryPartId: 'foundation.diode.1n4148' }
          ],
          nets: [
            { netName: 'in', connectedPins: [{ instanceId: 'V1', pinName: 'p' }, { instanceId: 'R1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'R1', pinName: 'n' }, { instanceId: 'D1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'V1', pinName: 'n' }, { instanceId: 'D1', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      bsim4_inv: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'bsim4_cmos_inverter',
        rootSheet: {
          sheetId: 'root', title: 'BSIM4 65nm CMOS Inverter', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'Vdd', deviceKindId: 'spice.vsrc', x: 80, y: 100, rotationDegrees: 90, parameters: { dc_volts: 1.2 } },
            { instanceId: 'Vin', deviceKindId: 'spice.vsrc', x: 80, y: 220, rotationDegrees: 90, parameters: { dc_volts: 0.6, ac_mag: 0.01 } },
            { instanceId: 'Mp', deviceKindId: 'spice.mosfet', x: 260, y: 100, rotationDegrees: 0, parameters: { w_m: 2.2e-6, l_m: 65e-9, level: 54, vth0_volts: -0.35 }, modelName: 'PCH65', libraryPartId: 'foundation.mos.bsim4_pch65' },
            { instanceId: 'Mn', deviceKindId: 'spice.mosfet', x: 260, y: 220, rotationDegrees: 0, parameters: { w_m: 1e-6, l_m: 65e-9, level: 54, vth0_volts: 0.35 }, modelName: 'NCH65', libraryPartId: 'foundation.mos.bsim4_nch65' },
            { instanceId: 'Cload', deviceKindId: 'spice.capacitor', x: 400, y: 200, rotationDegrees: 90, parameters: { farads: 10e-15, ic_volts: 0.6 } }
          ],
          nets: [
            { netName: 'vdd', connectedPins: [{ instanceId: 'Vdd', pinName: 'p' }, { instanceId: 'Mp', pinName: 's' }, { instanceId: 'Mp', pinName: 'b' }], isGlobalGround: false },
            { netName: 'in', connectedPins: [{ instanceId: 'Vin', pinName: 'p' }, { instanceId: 'Mp', pinName: 'g' }, { instanceId: 'Mn', pinName: 'g' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'Mp', pinName: 'd' }, { instanceId: 'Mn', pinName: 'd' }, { instanceId: 'Cload', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'Vdd', pinName: 'n' }, { instanceId: 'Vin', pinName: 'n' }, { instanceId: 'Mn', pinName: 's' }, { instanceId: 'Mn', pinName: 'b' }, { instanceId: 'Cload', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      bjt_amp: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'bjt_2n2222_ce_amp',
        rootSheet: {
          sheetId: 'root', title: '2N2222 NPN Common-Emitter Amp', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'Vcc', deviceKindId: 'spice.vsrc', x: 80, y: 100, rotationDegrees: 90, parameters: { dc_volts: 12.0 } },
            { instanceId: 'Vin', deviceKindId: 'spice.vsrc', x: 80, y: 220, rotationDegrees: 90, parameters: { dc_volts: 0.72, ac_mag: 0.01 } },
            { instanceId: 'Rc', deviceKindId: 'spice.resistor', x: 240, y: 80, rotationDegrees: 0, parameters: { ohms: 2200.0 } },
            { instanceId: 'Rb', deviceKindId: 'spice.resistor', x: 180, y: 200, rotationDegrees: 0, parameters: { ohms: 10000.0 } },
            { instanceId: 'Q1', deviceKindId: 'spice.bjt', x: 340, y: 180, rotationDegrees: 0, parameters: { area: 1.0, bf: 255.9, is_amps: 1.434e-14 }, modelName: 'Q2N2222', libraryPartId: 'foundation.bjt.2n2222' }
          ],
          nets: [
            { netName: 'vcc', connectedPins: [{ instanceId: 'Vcc', pinName: 'p' }, { instanceId: 'Rc', pinName: 'p' }], isGlobalGround: false },
            { netName: 'in', connectedPins: [{ instanceId: 'Vin', pinName: 'p' }, { instanceId: 'Rb', pinName: 'p' }], isGlobalGround: false },
            { netName: 'base', connectedPins: [{ instanceId: 'Rb', pinName: 'n' }, { instanceId: 'Q1', pinName: 'b' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'Rc', pinName: 'n' }, { instanceId: 'Q1', pinName: 'c' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'Vcc', pinName: 'n' }, { instanceId: 'Vin', pinName: 'n' }, { instanceId: 'Q1', pinName: 'e' }], isGlobalGround: true }
          ]
        }
      },
      opamp_buf: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'opamp_noninv_amp',
        rootSheet: {
          sheetId: 'root', title: 'Ideal Op-Amp Non-Inverting (Gain = 3)', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'Vin', deviceKindId: 'spice.vsrc', x: 80, y: 140, rotationDegrees: 90, parameters: { dc_volts: 1.5, ac_mag: 1.0 } },
            { instanceId: 'X1', deviceKindId: 'spice.subckt', x: 240, y: 140, rotationDegrees: 0, parameters: {}, modelName: 'IDEAL_OPAMP', libraryPartId: 'foundation.subckt.ideal_opamp' },
            { instanceId: 'Rf', deviceKindId: 'spice.resistor', x: 340, y: 220, rotationDegrees: 0, parameters: { ohms: 20000.0 } },
            { instanceId: 'Rg', deviceKindId: 'spice.resistor', x: 180, y: 240, rotationDegrees: 90, parameters: { ohms: 10000.0 } }
          ],
          nets: [
            { netName: 'in', connectedPins: [{ instanceId: 'Vin', pinName: 'p' }, { instanceId: 'X1', pinName: 'inp' }], isGlobalGround: false },
            { netName: 'fb', connectedPins: [{ instanceId: 'X1', pinName: 'inn' }, { instanceId: 'Rf', pinName: 'p' }, { instanceId: 'Rg', pinName: 'p' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'X1', pinName: 'out' }, { instanceId: 'Rf', pinName: 'n' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'Vin', pinName: 'n' }, { instanceId: 'Rg', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      multisheet_rc: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'multisheet_2stage_rc',
        rootSheet: {
          sheetId: 'root', title: 'Stage 1: Input RC', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'V1', deviceKindId: 'spice.vsrc', x: 80, y: 160, rotationDegrees: 90, parameters: { dc_volts: 10.0, ac_mag: 1.0 } },
            { instanceId: 'R1', deviceKindId: 'spice.resistor', x: 220, y: 80, rotationDegrees: 0, parameters: { ohms: 1000.0 } },
            { instanceId: 'C1', deviceKindId: 'spice.capacitor', x: 340, y: 160, rotationDegrees: 90, parameters: { farads: 1e-6, ic_volts: 0.0 } }
          ],
          nets: [
            { netName: 'in', connectedPins: [{ instanceId: 'V1', pinName: 'p' }, { instanceId: 'R1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'mid', connectedPins: [{ instanceId: 'R1', pinName: 'n' }, { instanceId: 'C1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'V1', pinName: 'n' }, { instanceId: 'C1', pinName: 'n' }], isGlobalGround: true }
          ],
          ports: [{ name: 'mid', x: 420, y: 80, direction: 'out' }]
        },
        subSheets: [
          {
            sheetId: 'stage2', title: 'Stage 2: Output RC + Load', gridPitch: 20, gridStyle: 'lines',
            components: [
              { instanceId: 'R1', deviceKindId: 'spice.resistor', x: 180, y: 80, rotationDegrees: 0, parameters: { ohms: 1000.0 } },
              { instanceId: 'C1', deviceKindId: 'spice.capacitor', x: 300, y: 160, rotationDegrees: 90, parameters: { farads: 1e-6, ic_volts: 0.0 } },
              { instanceId: 'Rload', deviceKindId: 'spice.resistor', x: 400, y: 160, rotationDegrees: 90, parameters: { ohms: 2000.0 } }
            ],
            nets: [
              { netName: 'mid', connectedPins: [{ instanceId: 'R1', pinName: 'p' }], isGlobalGround: false },
              { netName: 'out', connectedPins: [{ instanceId: 'R1', pinName: 'n' }, { instanceId: 'C1', pinName: 'p' }, { instanceId: 'Rload', pinName: 'p' }], isGlobalGround: false },
              { netName: 'GND', connectedPins: [{ instanceId: 'C1', pinName: 'n' }, { instanceId: 'Rload', pinName: 'n' }], isGlobalGround: true }
            ],
            ports: [
              { name: 'mid', x: 80, y: 80, direction: 'in' },
              { name: 'out', x: 480, y: 80, direction: 'out' }
            ]
          }
        ]
      },
      rlc_ring: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'rlc_ringing_tank',
        rootSheet: {
          sheetId: 'root', title: 'Underdamped RLC Ringing Tank', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'V1', deviceKindId: 'spice.vsrc', x: 80, y: 180, rotationDegrees: 90, parameters: { dc_volts: 0.0, pulse_v1: 0.0, pulse_v2: 5.0, pulse_td: 0.0, pulse_tr: 1e-6, pulse_tf: 1e-6, pulse_pw: 1.5e-3, pulse_per: 3e-3 } },
            { instanceId: 'R1', deviceKindId: 'spice.resistor', x: 200, y: 100, rotationDegrees: 0, parameters: { ohms: 22.0 } },
            { instanceId: 'L1', deviceKindId: 'spice.inductor', x: 320, y: 100, rotationDegrees: 0, parameters: { henries: 2.2e-3 } },
            { instanceId: 'C1', deviceKindId: 'spice.capacitor', x: 420, y: 180, rotationDegrees: 90, parameters: { farads: 1e-6, ic_volts: 0.0 } }
          ],
          nets: [
            { netName: 'in', connectedPins: [{ instanceId: 'V1', pinName: 'p' }, { instanceId: 'R1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'mid', connectedPins: [{ instanceId: 'R1', pinName: 'n' }, { instanceId: 'L1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'L1', pinName: 'n' }, { instanceId: 'C1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'V1', pinName: 'n' }, { instanceId: 'C1', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      led_pwm: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'led_pwm_blinker',
        rootSheet: {
          sheetId: 'root', title: 'PWM Blinking LED + RC Filter', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'V1', deviceKindId: 'spice.vsrc', x: 80, y: 180, rotationDegrees: 90, parameters: { dc_volts: 5.0, pulse_v1: 0.0, pulse_v2: 5.0, pulse_td: 0.0, pulse_tr: 1e-6, pulse_tf: 1e-6, pulse_pw: 0.4e-3, pulse_per: 1e-3 } },
            { instanceId: 'R1', deviceKindId: 'spice.resistor', x: 220, y: 100, rotationDegrees: 0, parameters: { ohms: 120.0 } },
            { instanceId: 'C1', deviceKindId: 'spice.capacitor', x: 320, y: 180, rotationDegrees: 90, parameters: { farads: 2.2e-6, ic_volts: 0.0 } },
            { instanceId: 'D1', deviceKindId: 'spice.diode', x: 420, y: 180, rotationDegrees: 90, parameters: { is_amps: 1e-18, n_emission: 2.0 }, modelName: 'LED_RED', libraryPartId: 'foundation.diode.led_red' }
          ],
          nets: [
            { netName: 'in', connectedPins: [{ instanceId: 'V1', pinName: 'p' }, { instanceId: 'R1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'R1', pinName: 'n' }, { instanceId: 'C1', pinName: 'p' }, { instanceId: 'D1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'V1', pinName: 'n' }, { instanceId: 'C1', pinName: 'n' }, { instanceId: 'D1', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      switch_dimmer: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'interactive_switch_pot_dimmer',
        rootSheet: {
          sheetId: 'root', title: 'Interactive Toggle Switch + Potentiometer LED Dimmer', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'V1', deviceKindId: 'spice.vsrc', x: 80, y: 180, rotationDegrees: 90, parameters: { dc_volts: 6.0, ac_mag: 1.0 } },
            { instanceId: 'SW1', deviceKindId: 'spice.toggle', x: 180, y: 100, rotationDegrees: 0, parameters: { closed: 1.0, ron_ohms: 1e-3, roff_ohms: 1e12 } },
            { instanceId: 'POT1', deviceKindId: 'spice.pot', x: 300, y: 100, rotationDegrees: 0, parameters: { ohms: 1000.0, wiper: 0.75 } },
            { instanceId: 'R1', deviceKindId: 'spice.resistor', x: 420, y: 100, rotationDegrees: 0, parameters: { ohms: 120.0 } },
            { instanceId: 'C1', deviceKindId: 'spice.capacitor', x: 480, y: 180, rotationDegrees: 90, parameters: { farads: 4.7e-6, ic_volts: 0.0 } },
            { instanceId: 'D1', deviceKindId: 'spice.diode', x: 560, y: 180, rotationDegrees: 90, parameters: { is_amps: 1e-18, n_emission: 2.0 }, modelName: 'LED_RED', libraryPartId: 'foundation.diode.led_red' }
          ],
          nets: [
            { netName: 'vin', connectedPins: [{ instanceId: 'V1', pinName: 'p' }, { instanceId: 'SW1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'sw_out', connectedPins: [{ instanceId: 'SW1', pinName: 'n' }, { instanceId: 'POT1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'wiper', connectedPins: [{ instanceId: 'POT1', pinName: 'w' }, { instanceId: 'R1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'R1', pinName: 'n' }, { instanceId: 'C1', pinName: 'p' }, { instanceId: 'D1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'V1', pinName: 'n' }, { instanceId: 'POT1', pinName: 'n' }, { instanceId: 'C1', pinName: 'n' }, { instanceId: 'D1', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      lc_tank_sw: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'switched_rlc_ringing_tank',
        rootSheet: {
          sheetId: 'root', title: 'Switched RLC Impulse Ringing Tank (Click SW1 Live!)', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'V1', deviceKindId: 'spice.vsrc', x: 80, y: 180, rotationDegrees: 90, parameters: { dc_volts: 9.0, ac_mag: 1.0 } },
            { instanceId: 'SW1', deviceKindId: 'spice.toggle', x: 180, y: 100, rotationDegrees: 0, parameters: { closed: 1.0, ron_ohms: 1e-3, roff_ohms: 1e12 } },
            { instanceId: 'R1', deviceKindId: 'spice.resistor', x: 280, y: 100, rotationDegrees: 0, parameters: { ohms: 15.0 } },
            { instanceId: 'L1', deviceKindId: 'spice.inductor', x: 380, y: 100, rotationDegrees: 0, parameters: { henries: 4.7e-3 } },
            { instanceId: 'C1', deviceKindId: 'spice.capacitor', x: 480, y: 180, rotationDegrees: 90, parameters: { farads: 2.2e-6, ic_volts: 0.0 } }
          ],
          nets: [
            { netName: 'vin', connectedPins: [{ instanceId: 'V1', pinName: 'p' }, { instanceId: 'SW1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'sw_out', connectedPins: [{ instanceId: 'SW1', pinName: 'n' }, { instanceId: 'R1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'mid', connectedPins: [{ instanceId: 'R1', pinName: 'n' }, { instanceId: 'L1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'L1', pinName: 'n' }, { instanceId: 'C1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'V1', pinName: 'n' }, { instanceId: 'C1', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      button_rc_pulse: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'momentary_button_rc_led',
        rootSheet: {
          sheetId: 'root', title: 'Momentary Pushbutton + RC Debouncer + LED (Hold BTN1 Live!)', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'V1', deviceKindId: 'spice.vsrc', x: 80, y: 180, rotationDegrees: 90, parameters: { dc_volts: 5.0, ac_mag: 1.0 } },
            { instanceId: 'BTN1', deviceKindId: 'spice.button', x: 180, y: 100, rotationDegrees: 0, parameters: { pressed: 0.0, ron_ohms: 1e-3, roff_ohms: 1e12 } },
            { instanceId: 'R1', deviceKindId: 'spice.resistor', x: 300, y: 100, rotationDegrees: 0, parameters: { ohms: 220.0 } },
            { instanceId: 'C1', deviceKindId: 'spice.capacitor', x: 380, y: 180, rotationDegrees: 90, parameters: { farads: 10e-6, ic_volts: 0.0 } },
            { instanceId: 'R2', deviceKindId: 'spice.resistor', x: 460, y: 180, rotationDegrees: 90, parameters: { ohms: 1000.0 } },
            { instanceId: 'D1', deviceKindId: 'spice.diode', x: 540, y: 180, rotationDegrees: 90, parameters: { is_amps: 1e-18, n_emission: 2.0 }, modelName: 'LED_RED', libraryPartId: 'foundation.diode.led_red' }
          ],
          nets: [
            { netName: 'vin', connectedPins: [{ instanceId: 'V1', pinName: 'p' }, { instanceId: 'BTN1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'btn_out', connectedPins: [{ instanceId: 'BTN1', pinName: 'n' }, { instanceId: 'R1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'R1', pinName: 'n' }, { instanceId: 'C1', pinName: 'p' }, { instanceId: 'R2', pinName: 'p' }, { instanceId: 'D1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'V1', pinName: 'n' }, { instanceId: 'C1', pinName: 'n' }, { instanceId: 'R2', pinName: 'n' }, { instanceId: 'D1', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      buck_pot_lc: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'buck_pot_lc_filter',
        rootSheet: {
          sheetId: 'root', title: 'Switched Buck LC Filter + Live Potentiometer Load', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'V1', deviceKindId: 'spice.vsrc', x: 80, y: 180, rotationDegrees: 90, parameters: { dc_volts: 0.0, pulse_v1: 0.0, pulse_v2: 12.0, pulse_td: 0.0, pulse_tr: 1e-7, pulse_tf: 1e-7, pulse_pw: 25e-6, pulse_per: 50e-6 } },
            { instanceId: 'L1', deviceKindId: 'spice.inductor', x: 200, y: 100, rotationDegrees: 0, parameters: { henries: 470e-6 } },
            { instanceId: 'C1', deviceKindId: 'spice.capacitor', x: 300, y: 180, rotationDegrees: 90, parameters: { farads: 22e-6, ic_volts: 0.0 } },
            { instanceId: 'POT1', deviceKindId: 'spice.pot', x: 400, y: 100, rotationDegrees: 0, parameters: { ohms: 100.0, wiper: 0.65 } },
            { instanceId: 'D1', deviceKindId: 'spice.diode', x: 500, y: 180, rotationDegrees: 90, parameters: { is_amps: 1e-18, n_emission: 2.0 }, modelName: 'LED_RED', libraryPartId: 'foundation.diode.led_red' }
          ],
          nets: [
            { netName: 'sw', connectedPins: [{ instanceId: 'V1', pinName: 'p' }, { instanceId: 'L1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'L1', pinName: 'n' }, { instanceId: 'C1', pinName: 'p' }, { instanceId: 'POT1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'led_a', connectedPins: [{ instanceId: 'POT1', pinName: 'w' }, { instanceId: 'D1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'V1', pinName: 'n' }, { instanceId: 'C1', pinName: 'n' }, { instanceId: 'POT1', pinName: 'n' }, { instanceId: 'D1', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      spdt_charge_pump: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'spdt_charge_discharge_tank',
        rootSheet: {
          sheetId: 'root', title: 'SPDT Charge/Discharge Tank (Click SW1 Live to Pump LED!)', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'V1', deviceKindId: 'spice.vsrc', x: 80, y: 180, rotationDegrees: 90, parameters: { dc_volts: 9.0, ac_mag: 1.0 } },
            { instanceId: 'R1', deviceKindId: 'spice.resistor', x: 180, y: 100, rotationDegrees: 0, parameters: { ohms: 100.0 } },
            { instanceId: 'SW1', deviceKindId: 'spice.spdt', x: 300, y: 140, rotationDegrees: 0, parameters: { throw: 0.0, ron_ohms: 1e-3, roff_ohms: 1e12 } },
            { instanceId: 'C1', deviceKindId: 'spice.capacitor', x: 240, y: 220, rotationDegrees: 90, parameters: { farads: 22e-6, ic_volts: 0.0 } },
            { instanceId: 'R2', deviceKindId: 'spice.resistor', x: 420, y: 160, rotationDegrees: 0, parameters: { ohms: 220.0 } },
            { instanceId: 'D1', deviceKindId: 'spice.diode', x: 520, y: 220, rotationDegrees: 90, parameters: { is_amps: 1e-18, n_emission: 2.0 }, modelName: 'LED_RED', libraryPartId: 'foundation.diode.led_red' }
          ],
          nets: [
            { netName: 'vin', connectedPins: [{ instanceId: 'V1', pinName: 'p' }, { instanceId: 'R1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'chg', connectedPins: [{ instanceId: 'R1', pinName: 'n' }, { instanceId: 'SW1', pinName: 'a' }], isGlobalGround: false },
            { netName: 'tank', connectedPins: [{ instanceId: 'SW1', pinName: 'c' }, { instanceId: 'C1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'led_a', connectedPins: [{ instanceId: 'SW1', pinName: 'b' }, { instanceId: 'R2', pinName: 'p' }], isGlobalGround: false },
            { netName: 'led_d', connectedPins: [{ instanceId: 'R2', pinName: 'n' }, { instanceId: 'D1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'V1', pinName: 'n' }, { instanceId: 'C1', pinName: 'n' }, { instanceId: 'D1', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      active_bode_rlc: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'tunable_rlc_bode_filter',
        rootSheet: {
          sheetId: 'root', title: 'Tunable RLC Resonant Filter (Click Bode + Ctrl+Drag L1/C1/R1!)', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'V1', deviceKindId: 'spice.vsrc', x: 80, y: 180, rotationDegrees: 90, parameters: { dc_volts: 0.0, ac_mag: 1.0 } },
            { instanceId: 'R1', deviceKindId: 'spice.resistor', x: 180, y: 100, rotationDegrees: 0, parameters: { ohms: 25.0 } },
            { instanceId: 'L1', deviceKindId: 'spice.inductor', x: 300, y: 100, rotationDegrees: 0, parameters: { henries: 10e-3 } },
            { instanceId: 'C1', deviceKindId: 'spice.capacitor', x: 400, y: 180, rotationDegrees: 90, parameters: { farads: 1e-6, ic_volts: 0.0 } },
            { instanceId: 'R2', deviceKindId: 'spice.resistor', x: 500, y: 180, rotationDegrees: 90, parameters: { ohms: 1000.0 } }
          ],
          nets: [
            { netName: 'in', connectedPins: [{ instanceId: 'V1', pinName: 'p' }, { instanceId: 'R1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'n1', connectedPins: [{ instanceId: 'R1', pinName: 'n' }, { instanceId: 'L1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'L1', pinName: 'n' }, { instanceId: 'C1', pinName: 'p' }, { instanceId: 'R2', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'V1', pinName: 'n' }, { instanceId: 'C1', pinName: 'n' }, { instanceId: 'R2', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      bridge_rect: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'bridge_rectifier_60hz',
        rootSheet: {
          sheetId: 'root', title: 'Full-Wave Bridge Rectifier + Ripple Filter', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'V1', deviceKindId: 'spice.vsrc', x: 80, y: 180, rotationDegrees: 90, parameters: { dc_volts: 0.0, sin_offset: 0.0, sin_amp: 12.0, sin_freq_hz: 60.0 } },
            { instanceId: 'D1', deviceKindId: 'spice.diode', x: 220, y: 100, rotationDegrees: 0, parameters: { is_amps: 2.52e-9, n_emission: 1.752 }, modelName: 'D1N4148', libraryPartId: 'foundation.diode.1n4148' },
            { instanceId: 'D2', deviceKindId: 'spice.diode', x: 220, y: 200, rotationDegrees: 0, parameters: { is_amps: 2.52e-9, n_emission: 1.752 }, modelName: 'D1N4148', libraryPartId: 'foundation.diode.1n4148' },
            { instanceId: 'D3', deviceKindId: 'spice.diode', x: 220, y: 280, rotationDegrees: 0, parameters: { is_amps: 2.52e-9, n_emission: 1.752 }, modelName: 'D1N4148', libraryPartId: 'foundation.diode.1n4148' },
            { instanceId: 'D4', deviceKindId: 'spice.diode', x: 340, y: 280, rotationDegrees: 0, parameters: { is_amps: 2.52e-9, n_emission: 1.752 }, modelName: 'D1N4148', libraryPartId: 'foundation.diode.1n4148' },
            { instanceId: 'C1', deviceKindId: 'spice.capacitor', x: 400, y: 180, rotationDegrees: 90, parameters: { farads: 47e-6, ic_volts: 0.0 } },
            { instanceId: 'Rload', deviceKindId: 'spice.resistor', x: 500, y: 180, rotationDegrees: 90, parameters: { ohms: 470.0 } }
          ],
          nets: [
            { netName: 'ac_p', connectedPins: [{ instanceId: 'V1', pinName: 'p' }, { instanceId: 'D1', pinName: 'p' }, { instanceId: 'D3', pinName: 'n' }], isGlobalGround: false },
            { netName: 'ac_n', connectedPins: [{ instanceId: 'V1', pinName: 'n' }, { instanceId: 'D2', pinName: 'p' }, { instanceId: 'D4', pinName: 'n' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'D1', pinName: 'n' }, { instanceId: 'D2', pinName: 'n' }, { instanceId: 'C1', pinName: 'p' }, { instanceId: 'Rload', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'D3', pinName: 'p' }, { instanceId: 'D4', pinName: 'p' }, { instanceId: 'C1', pinName: 'n' }, { instanceId: 'Rload', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      sallen_key: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'sallen_key_lpf',
        rootSheet: {
          sheetId: 'root', title: 'Sallen-Key 2nd-Order Active LPF', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'Vin', deviceKindId: 'spice.vsrc', x: 80, y: 180, rotationDegrees: 90, parameters: { dc_volts: 0.0, ac_mag: 1.0, sin_offset: 0.0, sin_amp: 2.0, sin_freq_hz: 1000.0 } },
            { instanceId: 'R1', deviceKindId: 'spice.resistor', x: 180, y: 100, rotationDegrees: 0, parameters: { ohms: 1600.0 } },
            { instanceId: 'R2', deviceKindId: 'spice.resistor', x: 300, y: 100, rotationDegrees: 0, parameters: { ohms: 1600.0 } },
            { instanceId: 'C1', deviceKindId: 'spice.capacitor', x: 240, y: 200, rotationDegrees: 0, parameters: { farads: 100e-9 } },
            { instanceId: 'C2', deviceKindId: 'spice.capacitor', x: 360, y: 200, rotationDegrees: 90, parameters: { farads: 100e-9 } },
            { instanceId: 'X1', deviceKindId: 'spice.subckt', x: 460, y: 140, rotationDegrees: 0, parameters: {}, modelName: 'IDEAL_OPAMP', libraryPartId: 'foundation.subckt.ideal_opamp' }
          ],
          nets: [
            { netName: 'in', connectedPins: [{ instanceId: 'Vin', pinName: 'p' }, { instanceId: 'R1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'n1', connectedPins: [{ instanceId: 'R1', pinName: 'n' }, { instanceId: 'R2', pinName: 'p' }, { instanceId: 'C1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'n2', connectedPins: [{ instanceId: 'R2', pinName: 'n' }, { instanceId: 'C2', pinName: 'p' }, { instanceId: 'X1', pinName: 'inp' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'X1', pinName: 'out' }, { instanceId: 'X1', pinName: 'inn' }, { instanceId: 'C1', pinName: 'n' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'Vin', pinName: 'n' }, { instanceId: 'C2', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      relay_driver_flyback: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'relay_driver_flyback',
        rootSheet: {
          sheetId: 'root', title: 'SPDT Relay Driver + Flyback Diode + LEDs', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'V1', deviceKindId: 'spice.vsrc', x: 80, y: 180, rotationDegrees: 90, parameters: { dc_volts: 12.0 } },
            { instanceId: 'SW1', deviceKindId: 'spice.toggle', x: 180, y: 120, rotationDegrees: 0, parameters: { closed: 0.0, ron_ohms: 1e-3, roff_ohms: 1e12 } },
            { instanceId: 'D_fly', deviceKindId: 'spice.diode', x: 240, y: 200, rotationDegrees: 270, parameters: { is_amps: 2.52e-9, n_emission: 1.752 }, modelName: 'D1N4148', libraryPartId: 'foundation.diode.1n4148' },
            { instanceId: 'K1', deviceKindId: 'spice.relay', x: 340, y: 160, rotationDegrees: 0, parameters: { v_pull: 5.0, coil_ohms: 250.0, coil_henries: 20e-3 } },
            { instanceId: 'R_no', deviceKindId: 'spice.resistor', x: 460, y: 100, rotationDegrees: 0, parameters: { ohms: 330.0 } },
            { instanceId: 'D_no', deviceKindId: 'spice.diode', x: 560, y: 140, rotationDegrees: 90, displayValue: 'LED_GREEN', parameters: { is_amps: 1e-18, n_emission: 2.0 }, modelName: 'LED_RED', libraryPartId: 'foundation.diode.led_red' },
            { instanceId: 'R_nc', deviceKindId: 'spice.resistor', x: 460, y: 220, rotationDegrees: 0, parameters: { ohms: 330.0 } },
            { instanceId: 'D_nc', deviceKindId: 'spice.diode', x: 560, y: 260, rotationDegrees: 90, parameters: { is_amps: 1e-18, n_emission: 2.0 }, modelName: 'LED_RED', libraryPartId: 'foundation.diode.led_red' }
          ],
          nets: [
            { netName: 'vcc', connectedPins: [{ instanceId: 'V1', pinName: 'p' }, { instanceId: 'SW1', pinName: 'p' }, { instanceId: 'K1', pinName: 'c' }], isGlobalGround: false },
            { netName: 'coil_hi', connectedPins: [{ instanceId: 'SW1', pinName: 'n' }, { instanceId: 'K1', pinName: 'cp' }, { instanceId: 'D_fly', pinName: 'n' }], isGlobalGround: false },
            { netName: 'no_out', connectedPins: [{ instanceId: 'K1', pinName: 'no' }, { instanceId: 'R_no', pinName: 'p' }], isGlobalGround: false },
            { netName: 'no_led', connectedPins: [{ instanceId: 'R_no', pinName: 'n' }, { instanceId: 'D_no', pinName: 'p' }], isGlobalGround: false },
            { netName: 'nc_out', connectedPins: [{ instanceId: 'K1', pinName: 'nc' }, { instanceId: 'R_nc', pinName: 'p' }], isGlobalGround: false },
            { netName: 'nc_led', connectedPins: [{ instanceId: 'R_nc', pinName: 'n' }, { instanceId: 'D_nc', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'V1', pinName: 'n' }, { instanceId: 'K1', pinName: 'cn' }, { instanceId: 'D_fly', pinName: 'p' }, { instanceId: 'D_no', pinName: 'n' }, { instanceId: 'D_nc', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      sevenseg_led_demo: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'sevenseg_led_demo',
        rootSheet: {
          sheetId: 'root', title: 'Live 7-Segment LED Display (Digit 3)', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'V1', deviceKindId: 'spice.vsrc', x: 80, y: 180, rotationDegrees: 90, parameters: { dc_volts: 5.0 } },
            { instanceId: 'SWA', deviceKindId: 'spice.toggle', x: 200, y: 60, rotationDegrees: 0, parameters: { closed: 1.0, ron_ohms: 1e-3, roff_ohms: 1e12 } },
            { instanceId: 'SWB', deviceKindId: 'spice.toggle', x: 200, y: 100, rotationDegrees: 0, parameters: { closed: 1.0, ron_ohms: 1e-3, roff_ohms: 1e12 } },
            { instanceId: 'SWC', deviceKindId: 'spice.toggle', x: 200, y: 140, rotationDegrees: 0, parameters: { closed: 1.0, ron_ohms: 1e-3, roff_ohms: 1e12 } },
            { instanceId: 'SWD', deviceKindId: 'spice.toggle', x: 200, y: 180, rotationDegrees: 0, parameters: { closed: 1.0, ron_ohms: 1e-3, roff_ohms: 1e12 } },
            { instanceId: 'SWE', deviceKindId: 'spice.toggle', x: 200, y: 220, rotationDegrees: 0, parameters: { closed: 0.0, ron_ohms: 1e-3, roff_ohms: 1e12 } },
            { instanceId: 'SWF', deviceKindId: 'spice.toggle', x: 200, y: 260, rotationDegrees: 0, parameters: { closed: 0.0, ron_ohms: 1e-3, roff_ohms: 1e12 } },
            { instanceId: 'SWG', deviceKindId: 'spice.toggle', x: 200, y: 300, rotationDegrees: 0, parameters: { closed: 1.0, ron_ohms: 1e-3, roff_ohms: 1e12 } },
            { instanceId: 'DISP1', deviceKindId: 'spice.sevenseg', x: 380, y: 180, rotationDegrees: 0, parameters: { r_seg_ohms: 220.0 } }
          ],
          nets: [
            { netName: 'vcc', connectedPins: [{ instanceId: 'V1', pinName: 'p' }, { instanceId: 'SWA', pinName: 'p' }, { instanceId: 'SWB', pinName: 'p' }, { instanceId: 'SWC', pinName: 'p' }, { instanceId: 'SWD', pinName: 'p' }, { instanceId: 'SWE', pinName: 'p' }, { instanceId: 'SWF', pinName: 'p' }, { instanceId: 'SWG', pinName: 'p' }], isGlobalGround: false },
            { netName: 'seg_a', connectedPins: [{ instanceId: 'SWA', pinName: 'n' }, { instanceId: 'DISP1', pinName: 'a' }], isGlobalGround: false },
            { netName: 'seg_b', connectedPins: [{ instanceId: 'SWB', pinName: 'n' }, { instanceId: 'DISP1', pinName: 'b' }], isGlobalGround: false },
            { netName: 'seg_c', connectedPins: [{ instanceId: 'SWC', pinName: 'n' }, { instanceId: 'DISP1', pinName: 'c' }], isGlobalGround: false },
            { netName: 'seg_d', connectedPins: [{ instanceId: 'SWD', pinName: 'n' }, { instanceId: 'DISP1', pinName: 'd' }], isGlobalGround: false },
            { netName: 'seg_e', connectedPins: [{ instanceId: 'SWE', pinName: 'n' }, { instanceId: 'DISP1', pinName: 'e' }], isGlobalGround: false },
            { netName: 'seg_f', connectedPins: [{ instanceId: 'SWF', pinName: 'n' }, { instanceId: 'DISP1', pinName: 'f' }], isGlobalGround: false },
            { netName: 'seg_g', connectedPins: [{ instanceId: 'SWG', pinName: 'n' }, { instanceId: 'DISP1', pinName: 'g' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'V1', pinName: 'n' }, { instanceId: 'DISP1', pinName: 'com' }], isGlobalGround: true }
          ]
        }
      },
      fuse_overcurrent_lab: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'fuse_overcurrent_lab',
        rootSheet: {
          sheetId: 'root', title: 'Overcurrent Fuse Protection Lab', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'V1', deviceKindId: 'spice.vsrc', x: 80, y: 160, rotationDegrees: 90, parameters: { dc_volts: 12.0 } },
            { instanceId: 'F1', deviceKindId: 'spice.fuse', x: 200, y: 80, rotationDegrees: 0, parameters: { i_rating_amps: 0.1, r_cold_ohms: 0.2, blown: 0.0 } },
            { instanceId: 'R1', deviceKindId: 'spice.resistor', x: 300, y: 160, rotationDegrees: 90, parameters: { ohms: 200.0 } },
            { instanceId: 'SW1', deviceKindId: 'spice.toggle', x: 380, y: 80, rotationDegrees: 0, parameters: { closed: 0.0, ron_ohms: 1e-3, roff_ohms: 1e12 } },
            { instanceId: 'R2', deviceKindId: 'spice.resistor', x: 440, y: 160, rotationDegrees: 90, parameters: { ohms: 50.0 } }
          ],
          nets: [
            { netName: 'vin', connectedPins: [{ instanceId: 'V1', pinName: 'p' }, { instanceId: 'F1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'F1', pinName: 'n' }, { instanceId: 'R1', pinName: 'p' }, { instanceId: 'SW1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'fault', connectedPins: [{ instanceId: 'SW1', pinName: 'n' }, { instanceId: 'R2', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'V1', pinName: 'n' }, { instanceId: 'R1', pinName: 'n' }, { instanceId: 'R2', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      digital_logic_bench: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'digital_logic_bench',
        rootSheet: {
          sheetId: 'root', title: 'CMOS Digital Logic Gate Bench', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'INA', deviceKindId: 'spice.logic_in', x: 100, y: 120, rotationDegrees: 0, parameters: { state: 1.0, v_high: 5.0 } },
            { instanceId: 'INB', deviceKindId: 'spice.logic_in', x: 100, y: 200, rotationDegrees: 0, parameters: { state: 1.0, v_high: 5.0 } },
            { instanceId: 'U1', deviceKindId: 'spice.gate', x: 260, y: 160, rotationDegrees: 0, parameters: { gate_type: 0.0, vdd: 5.0, v_th: 2.5 } },
            { instanceId: 'P1', deviceKindId: 'spice.logic_probe', x: 400, y: 160, rotationDegrees: 0, parameters: { v_th: 2.5, r_in_ohms: 1e7 } },
            { instanceId: 'Rref', deviceKindId: 'spice.resistor', x: 180, y: 260, rotationDegrees: 90, parameters: { ohms: 1e7 } }
          ],
          nets: [
            { netName: 'a', connectedPins: [{ instanceId: 'INA', pinName: 'out' }, { instanceId: 'U1', pinName: 'a' }, { instanceId: 'Rref', pinName: 'p' }], isGlobalGround: false },
            { netName: 'b', connectedPins: [{ instanceId: 'INB', pinName: 'out' }, { instanceId: 'U1', pinName: 'b' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'U1', pinName: 'y' }, { instanceId: 'P1', pinName: 'in' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'Rref', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      pz_rlc_stability: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'pz_rlc_stability',
        rootSheet: {
          sheetId: 'root', title: 's-Plane RLC Pole-Zero Stability Map', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'V1', deviceKindId: 'spice.vsrc', x: 80, y: 160, rotationDegrees: 90, parameters: { dc_volts: 0.0, ac_mag: 1.0 } },
            { instanceId: 'R1', deviceKindId: 'spice.resistor', x: 180, y: 80, rotationDegrees: 0, parameters: { ohms: 100.0 } },
            { instanceId: 'L1', deviceKindId: 'spice.inductor', x: 300, y: 80, rotationDegrees: 0, parameters: { henries: 1e-3 } },
            { instanceId: 'C1', deviceKindId: 'spice.capacitor', x: 400, y: 160, rotationDegrees: 90, parameters: { farads: 1e-6 } },
            { instanceId: 'RL', deviceKindId: 'spice.resistor', x: 500, y: 160, rotationDegrees: 90, parameters: { ohms: 1000.0 } }
          ],
          nets: [
            { netName: 'in', connectedPins: [{ instanceId: 'V1', pinName: 'p' }, { instanceId: 'R1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'mid', connectedPins: [{ instanceId: 'R1', pinName: 'n' }, { instanceId: 'L1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'L1', pinName: 'n' }, { instanceId: 'C1', pinName: 'p' }, { instanceId: 'RL', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'V1', pinName: 'n' }, { instanceId: 'C1', pinName: 'n' }, { instanceId: 'RL', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      curve_tracer_mos: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'curve_tracer_mos',
        rootSheet: {
          sheetId: 'root', title: 'BSIM4 65nm NMOS Curve Tracer Bench', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'Vgs', deviceKindId: 'spice.vsrc', x: 100, y: 180, rotationDegrees: 90, parameters: { dc_volts: 0.9 } },
            { instanceId: 'M1', deviceKindId: 'spice.mosfet', x: 260, y: 180, rotationDegrees: 0, parameters: { w_m: 1e-6, l_m: 65e-9, level: 54, vth0_volts: 0.35 }, modelName: 'NCH65', libraryPartId: 'foundation.mos.bsim4_nch65' },
            { instanceId: 'Vds', deviceKindId: 'spice.vsrc', x: 420, y: 180, rotationDegrees: 90, parameters: { dc_volts: 1.2 } }
          ],
          nets: [
            { netName: 'gate', connectedPins: [{ instanceId: 'Vgs', pinName: 'p' }, { instanceId: 'M1', pinName: 'g' }], isGlobalGround: false },
            { netName: 'drain', connectedPins: [{ instanceId: 'Vds', pinName: 'p' }, { instanceId: 'M1', pinName: 'd' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'Vgs', pinName: 'n' }, { instanceId: 'Vds', pinName: 'n' }, { instanceId: 'M1', pinName: 's' }, { instanceId: 'M1', pinName: 'b' }], isGlobalGround: true }
          ]
        }
      },
      rf_pi_matching_50ohm: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'rf_pi_matching_50ohm',
        rootSheet: {
          sheetId: 'root', title: '50Ω Pi Matching / Low-Pass Network (100 MHz)', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'P1', deviceKindId: 'spice.rf_port', x: 80, y: 140, rotationDegrees: 0, parameters: { port_num: 1.0, z0_ohms: 50.0, dc_volts: 0.0, ac_mag: 1.0 } },
            { instanceId: 'C1', deviceKindId: 'spice.capacitor', x: 180, y: 200, rotationDegrees: 90, parameters: { farads: 31.831e-12 } },
            { instanceId: 'L1', deviceKindId: 'spice.inductor', x: 280, y: 140, rotationDegrees: 0, parameters: { henries: 159.155e-9 } },
            { instanceId: 'C2', deviceKindId: 'spice.capacitor', x: 380, y: 200, rotationDegrees: 90, parameters: { farads: 31.831e-12 } },
            { instanceId: 'P2', deviceKindId: 'spice.rf_port', x: 480, y: 140, rotationDegrees: 180, parameters: { port_num: 2.0, z0_ohms: 50.0, dc_volts: 0.0, ac_mag: 0.0 } }
          ],
          nets: [
            { netName: 'in', connectedPins: [{ instanceId: 'P1', pinName: 'p' }, { instanceId: 'C1', pinName: 'p' }, { instanceId: 'L1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'L1', pinName: 'n' }, { instanceId: 'C2', pinName: 'p' }, { instanceId: 'P2', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'P1', pinName: 'n' }, { instanceId: 'C1', pinName: 'n' }, { instanceId: 'C2', pinName: 'n' }, { instanceId: 'P2', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      rf_tline_stub_filter: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'rf_tline_stub_filter',
        rootSheet: {
          sheetId: 'root', title: 'Quarter-Wave Open T-Line Stub Notch (1 GHz)', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'P1', deviceKindId: 'spice.rf_port', x: 80, y: 120, rotationDegrees: 0, parameters: { port_num: 1.0, z0_ohms: 50.0, dc_volts: 0.0, ac_mag: 1.0 } },
            { instanceId: 'Rthru', deviceKindId: 'spice.resistor', x: 200, y: 120, rotationDegrees: 0, parameters: { ohms: 0.1 } },
            { instanceId: 'T1', deviceKindId: 'spice.tline', x: 300, y: 220, rotationDegrees: 90, parameters: { z0_ohms: 50.0, td_s: 250e-12 } },
            { instanceId: 'Ropen', deviceKindId: 'spice.resistor', x: 400, y: 260, rotationDegrees: 90, parameters: { ohms: 1e9 } },
            { instanceId: 'P2', deviceKindId: 'spice.rf_port', x: 440, y: 120, rotationDegrees: 180, parameters: { port_num: 2.0, z0_ohms: 50.0, dc_volts: 0.0, ac_mag: 0.0 } }
          ],
          nets: [
            { netName: 'in', connectedPins: [{ instanceId: 'P1', pinName: 'p' }, { instanceId: 'Rthru', pinName: 'p' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'Rthru', pinName: 'n' }, { instanceId: 'T1', pinName: 'p1' }, { instanceId: 'P2', pinName: 'p' }], isGlobalGround: false },
            { netName: 'stub_open', connectedPins: [{ instanceId: 'T1', pinName: 'p2' }, { instanceId: 'Ropen', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'P1', pinName: 'n' }, { instanceId: 'T1', pinName: 'n1' }, { instanceId: 'T1', pinName: 'n2' }, { instanceId: 'Ropen', pinName: 'n' }, { instanceId: 'P2', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      },
      rf_diode_mixer_hb: {
        schemaVersion: '2.1', formatId: 'spice.schematic.v2', name: 'rf_diode_mixer_hb',
        rootSheet: {
          sheetId: 'root', title: 'Pumped Diode RF Mixer (.HB Spectrum)', gridPitch: 20, gridStyle: 'lines',
          components: [
            { instanceId: 'Vlo', deviceKindId: 'spice.vsrc', x: 100, y: 160, rotationDegrees: 90, parameters: { dc_volts: 0.4, ac_mag: 1.0, sin_offset: 0.4, sin_amp: 0.8, sin_freq_hz: 1e6 } },
            { instanceId: 'R1', deviceKindId: 'spice.resistor', x: 220, y: 100, rotationDegrees: 0, parameters: { ohms: 500.0 } },
            { instanceId: 'C1', deviceKindId: 'spice.capacitor', x: 340, y: 160, rotationDegrees: 90, parameters: { farads: 200e-12 } },
            { instanceId: 'D1', deviceKindId: 'spice.diode', x: 440, y: 160, rotationDegrees: 90, parameters: { is_amps: 1e-14, n_emission: 1.0, cjo_farads: 5e-12 } }
          ],
          nets: [
            { netName: 'in', connectedPins: [{ instanceId: 'Vlo', pinName: 'p' }, { instanceId: 'R1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'out', connectedPins: [{ instanceId: 'R1', pinName: 'n' }, { instanceId: 'C1', pinName: 'p' }, { instanceId: 'D1', pinName: 'p' }], isGlobalGround: false },
            { netName: 'GND', connectedPins: [{ instanceId: 'Vlo', pinName: 'n' }, { instanceId: 'C1', pinName: 'n' }, { instanceId: 'D1', pinName: 'n' }], isGlobalGround: true }
          ]
        }
      }
    };

    const DECK_PRESETS = {
      bsim4: { analysis: 'dc', src: 'Vin', start: '0', stop: '1.2', step: '0.05', text: `BSIM4 CMOS Inverter\n.MODEL nch4 NMOS(LEVEL=54 VTH0=0.35 TOXE=2.2n U0=420 VSAT=1.1e5)\n.MODEL pch4 PMOS(LEVEL=54 VTH0=-0.35 TOXE=2.2n U0=160 VSAT=0.9e5)\nVdd vdd 0 DC 1.2\nVin in 0 DC 0.0\nMn out in 0 0 nch4 W=1u L=65n\nMp out in vdd vdd pch4 W=2.2u L=65n\n.END` },
      spectre: { analysis: 'dc', src: 'Vin', start: '0', stop: '1.2', step: '0.05', text: `// Spectre Dialect BSIM4 CMOS Inverter\nsimulator lang=spectre\nparameters vdd_v=1.2 rload=20k\nmodel nch bsim4 type=n vth0=0.35 toxe=2.2n u0=420 vsat=1.1e5\nmodel pch bsim4 type=p vth0=-0.35 toxe=2.2n u0=160 vsat=0.9e5\nsubckt inv (in out vdd gnd)\n  Mn (out in gnd gnd) nch w=1u l=65n\n  Mp (out in vdd vdd) pch w=2.2u l=65n\nends inv\nVdd (vdd 0) vsource dc=vdd_v\nVin (in 0) vsource dc=0\nX1 (in out vdd 0) inv\nR1 (out 0) resistor r=rload` },
      rf_hb: { analysis: 'hb', src: 'Vlo', start: '1e6', stop: '7', step: '1', text: `Pumped Diode RF Mixer (.HB)\n.MODEL D1 D(IS=1e-14 CJO=5p)\nVlo in 0 DC 0.4 SIN(0.4 0.8 1Meg)\nR1 in out 500\nC1 out 0 200p\nD1 out 0 D1\n.END` },
      rf_pss: { analysis: 'pss', src: 'Vlo', start: '1e6', stop: '64', step: '1', text: `Pumped Diode RF Detector (.PSS)\n.MODEL D1 D(IS=1e-14 CJO=5p)\nVlo in 0 DC 0.4 SIN(0.4 0.8 1Meg)\nR1 in out 500\nC1 out 0 200p\nD1 out 0 D1\n.END` },
      ltra: { analysis: 'ac', src: 'V1', start: '1e6', stop: '1e8', step: '15', text: `Lossy 50-Ohm LTRA Transmission Line\n.MODEL lossy50 LTRA(R=20 L=250n G=0 C=100p LEN=1.0 NSEGS=32)\nV1 in 0 DC 5 AC 1\nO1 in 0 out 0 lossy50\nRload out 0 50\n.END` },
      trnoise: { analysis: 'tran', src: 'Vn', start: '0', stop: '2e-4', step: '1e-6', text: `TRNOISE Deterministic Gaussian Noise RC Filter\nVn in 0 DC 0 TRNOISE(0.5 1u 0 0 42)\nR1 in out 1k\nC1 out 0 10n\n.END` }
    };

    let currentSchem = structuredClone(SCHEM_PRESETS.divider);
    let activeSheetId = 'root';
    let undoStack = [];
    let redoStack = [];
    let libraryEntries = [];
    let lastSchemResult = null;
    let schemProbed = new Set(['v(out)']);
    let editMode = 'move';
    let selectedInstance = null;
    let wireStartPin = null;
    let bodeDb = false;
    let lastDeckResult = null;
    let deckSelected = new Set();
    let zoomState = { scale: 1.0, vb: null, baseVb: null };

    function allSheets() {
      currentSchem.subSheets = currentSchem.subSheets || [];
      return [currentSchem.rootSheet, ...currentSchem.subSheets];
    }
    function activeSheet() {
      const sheets = allSheets();
      const found = sheets.find(s => s.sheetId === activeSheetId);
      if (found) return found;
      activeSheetId = currentSchem.rootSheet.sheetId;
      return currentSchem.rootSheet;
    }
    function resolvedNetSignal(sheet, net) {
      if (net.isGlobalGround) return '';
      if (sheet === currentSchem.rootSheet) return `v(${net.netName.toLowerCase()})`;
      const nameLower = net.netName.toLowerCase();
      const isPort = (sheet.ports || []).some(p => p.name.toLowerCase() === nameLower) ||
        (currentSchem.rootSheet.ports || []).some(p => p.name.toLowerCase() === nameLower) ||
        (currentSchem.rootSheet.nets || []).some(n => !n.isGlobalGround && n.netName.toLowerCase() === nameLower);
      return isPort ? `v(${nameLower})` : `v(${sheet.sheetId.toLowerCase()}_${nameLower})`;
    }
    function setActiveSheet(sheetId) {
      const sheets = allSheets();
      const target = sheets.find(s => s.sheetId === sheetId) || currentSchem.rootSheet;
      activeSheetId = target.sheetId;
      selectedInstance = null;
      wireStartPin = null;
      zoomState = { scale: 1.0, vb: null, baseVb: null };
      refreshAllSchematicViews();
      runSchematicSim();
    }
    function addSubSheet() {
      const existing = allSheets();
      const defaultTitle = `Subsheet ${existing.length}`;
      const title = prompt('New subsheet title (share net names via Off-Sheet Ports):', defaultTitle);
      if (!title || !title.trim()) return;
      pushUndo();
      let idx = existing.length + 1;
      let sid = 'sheet' + idx;
      while (existing.some(s => s.sheetId.toLowerCase() === sid.toLowerCase())) {
        ++idx; sid = 'sheet' + idx;
      }
      currentSchem.subSheets = currentSchem.subSheets || [];
      currentSchem.subSheets.push({
        sheetId: sid,
        title: title.trim(),
        gridPitch: gridPitch(),
        gridStyle: gridStyle(),
        components: [],
        nets: [{ netName: 'GND', connectedPins: [], isGlobalGround: true }],
        ports: []
      });
      setActiveSheet(sid);
    }
    function renameActiveSheet() {
      const sheet = activeSheet();
      const next = prompt('Rename sheet:', sheet.title || sheet.sheetId);
      if (!next || !next.trim()) return;
      pushUndo();
      sheet.title = next.trim();
      refreshAllSchematicViews();
      runSchematicSim();
    }
    function deleteActiveSheet() {
      const sheet = activeSheet();
      if (sheet === currentSchem.rootSheet) return;
      pushUndo();
      currentSchem.subSheets = (currentSchem.subSheets || []).filter(s => s.sheetId !== sheet.sheetId);
      setActiveSheet(currentSchem.rootSheet.sheetId);
    }
    function renderSheetBar() {
      const tabsEl = document.getElementById('sheet-tabs');
      if (!tabsEl) return;
      const cur = activeSheet();
      tabsEl.innerHTML = '';
      allSheets().forEach((s, idx) => {
        const btn = document.createElement('button');
        btn.className = 'sheet-tab' + (s.sheetId === cur.sheetId ? ' active' : '');
        const label = idx === 0 ? `Root: ${s.title || s.sheetId}` : `${s.title || s.sheetId}`;
        btn.innerHTML = `${escapeHtmlAttr(label)} <span class="sheet-badge">${(s.components || []).length}</span>`;
        btn.title = `Sheet ID: ${s.sheetId} (${(s.components || []).length} components, ${(s.ports || []).length} off-sheet ports)`;
        btn.onclick = () => setActiveSheet(s.sheetId);
        tabsEl.appendChild(btn);
      });
      const isRoot = cur === currentSchem.rootSheet;
      const parentBtn = document.getElementById('btn-sheet-parent');
      const delBtn = document.getElementById('btn-sheet-del');
      if (parentBtn) parentBtn.disabled = isRoot;
      if (delBtn) delBtn.disabled = isRoot;
    }
    document.getElementById('btn-sheet-parent').addEventListener('click', () => setActiveSheet(currentSchem.rootSheet.sheetId));
    document.getElementById('btn-sheet-add').addEventListener('click', addSubSheet);
    document.getElementById('btn-sheet-rename').addEventListener('click', renameActiveSheet);
    document.getElementById('btn-sheet-del').addEventListener('click', deleteActiveSheet);

    function gridPitch() { return Number(document.getElementById('grid-pitch').value) || 20; }
    function gridStyle() { return document.getElementById('grid-style').value || 'lines'; }

    function pushUndo() {
      undoStack.push(JSON.stringify(currentSchem));
      if (undoStack.length > 40) undoStack.shift();
      redoStack = [];
    }
    function doUndo() {
      if (undoStack.length === 0) return;
      redoStack.push(JSON.stringify(currentSchem));
      currentSchem = JSON.parse(undoStack.pop());
      selectedInstance = null;
      activeSheet();
      refreshAllSchematicViews();
      runSchematicSim();
    }
    function doRedo() {
      if (redoStack.length === 0) return;
      undoStack.push(JSON.stringify(currentSchem));
      currentSchem = JSON.parse(redoStack.pop());
      selectedInstance = null;
      activeSheet();
      refreshAllSchematicViews();
      runSchematicSim();
    }

    // ---- TOP WORKSPACE & DOCK TABS ----
    function activateWorkspace(tabName) {
      document.querySelectorAll('.tab-btn').forEach(b => b.classList.toggle('active', b.dataset.tab === tabName));
      document.querySelectorAll('.tab-pane').forEach(p => p.classList.toggle('active', p.id === 'tab-' + tabName));
    }
    document.querySelectorAll('.tab-btn').forEach(btn => btn.addEventListener('click', () => activateWorkspace(btn.dataset.tab)));

    function activateDockTab(dock, pane) {
      document.querySelectorAll(`.dock-tab[data-dock="${dock}"]`).forEach(b => b.classList.toggle('active', b.dataset.pane === pane));
      document.querySelectorAll(`#${dock}-shelf, #${dock}-navigator, #${dock}-results, #${dock}-inspector, #${dock}-export`).forEach(sec => {
        if (sec.id.startsWith(dock + '-')) sec.classList.toggle('active', sec.id === dock + '-' + pane);
      });
    }
    document.querySelectorAll('.dock-tab').forEach(btn => btn.addEventListener('click', () => activateDockTab(btn.dataset.dock, btn.dataset.pane)));

    // ---- MODAL HELPERS ----
    function openModal(html) {
      document.getElementById('modal-content').innerHTML = html;
      document.getElementById('modal-backdrop').classList.add('open');
    }
    function closeModal() { document.getElementById('modal-backdrop').classList.remove('open'); }
    document.getElementById('modal-backdrop').addEventListener('click', e => { if (e.target.id === 'modal-backdrop') closeModal(); });

    document.getElementById('btn-shortcuts').addEventListener('click', () => openModal(`
      <div style="display:flex;justify-content:space-between;align-items:center">
        <h3 style="margin:0">Spice V2 Schematic Shortcuts (RSpice Parity)</h3>
        <button class="icon-btn" onclick="closeModal()">Close</button>
      </div>
      <table>
        <thead><tr><th>Key</th><th>Action</th><th>Key</th><th>Action</th></tr></thead>
        <tbody>
          <tr><td><span class="kbd">R / C / L</span></td><td>Place Resistor / Cap / Inductor</td><td><span class="kbd">W</span></td><td>Orthogonal Wire mode</td></tr>
          <tr><td><span class="kbd">V / I / D</span></td><td>Place V-Src / I-Src / Diode</td><td><span class="kbd">Esc</span></td><td>Return to Select/Probe</td></tr>
          <tr><td><span class="kbd">Ctrl+R</span></td><td>Rotate selected 90°</td><td><span class="kbd">Ctrl+M</span></td><td>Mirror selected horizontally</td></tr>
          <tr><td><span class="kbd">Ctrl+Z / Y</span></td><td>Undo / Redo</td><td><span class="kbd">Del</span></td><td>Delete selected component</td></tr>
          <tr><td><span class="kbd">+ / − / F</span></td><td>Zoom In / Out / Fit Sheet</td><td><span class="kbd">Ctrl+S</span></td><td>Save versioned .spice.json</td></tr>
          <tr><td><span class="kbd">PgUp / PgDn</span></td><td>Cycle Schematic Sheets</td><td><span class="kbd">Shift+H</span></td><td>Return to Root Sheet</td></tr>
          <tr><td><span class="kbd">F5</span></td><td>Run Native C++20 Simulation</td><td><span class="kbd">Alt+1..4</span></td><td>Switch Workbench Tabs</td></tr>
        </tbody>
      </table>
    `));

    // ---- DOWNLOAD HELPER ----
    function downloadText(filename, text, mime = 'text/plain;charset=utf-8') {
      const blob = new Blob([text], { type: mime });
      const url = URL.createObjectURL(blob);
      const a = document.createElement('a');
      a.href = url; a.download = filename; a.click();
      setTimeout(() => URL.revokeObjectURL(url), 1000);
    }

    // ---- LIBRARY LOADING & SHELF RENDERING ----
    async function loadLibrary() {
      const data = await (await fetch('/api/library')).json();
      libraryEntries = data.components || [];
      const pathBadge = document.getElementById('lib-path-badge');
      if (data.storage_path) pathBadge.textContent = data.storage_path.split(/[\\/]/).pop();
      renderShelves();
      renderLibraryStudio();
    }

    function renderShelves() {
      const q = (document.getElementById('shelf-filter').value || '').trim().toLowerCase();
      const primHost = document.getElementById('shelf-primitives');
      primHost.innerHTML = '';
      PRIMITIVE_SHELF.filter(p => !q || p.name.toLowerCase().includes(q) || p.kind.includes(q)).forEach(p => {
        const el = document.createElement('div');
        el.className = 'shelf-item';
        el.innerHTML = `${p.svg}<div class="sname">${p.name}</div><div class="stag">${p.tag}</div>`;
        el.onclick = () => placePrimitive(p.kind, p.prefix, structuredClone(p.params));
        primHost.appendChild(el);
      });

      const libHost = document.getElementById('shelf-library');
      libHost.innerHTML = '';
      libraryEntries.filter(item => {
        const p = item.part;
        return !q || p.name.toLowerCase().includes(q) || p.category.toLowerCase().includes(q) ||
          (p.attachedModel?.modelName || '').toLowerCase().includes(q);
      }).forEach(item => {
        const p = item.part;
        const el = document.createElement('div');
        el.className = 'shelf-item' + (p.isBuiltIn ? '' : ' custom-part');
        el.title = `${p.description}\nModel: ${p.attachedModel?.modelName || 'none'}`;
        el.innerHTML = `${item.preview_svg}<div class="sname">${p.name}</div><div class="stag">${p.attachedModel?.modelName || p.spicePrefix}</div>`;
        el.onclick = () => placeLibraryPart(p);
        libHost.appendChild(el);
      });
    }
    document.getElementById('shelf-filter').addEventListener('input', renderShelves);
    document.getElementById('btn-jump-lib').addEventListener('click', () => activateWorkspace('library'));

    function nextInstanceId(prefix) {
      let n = 1;
      const comps = activeSheet().components || [];
      while (comps.some(c => c.instanceId.toLowerCase() === (prefix + n).toLowerCase())) ++n;
      return prefix + n;
    }

    function autoConnectNewPart(id, pins) {
      const sheet = activeSheet();
      const outNet = sheet.nets.find(nt => nt.netName.toLowerCase() === 'out') || sheet.nets.find(nt => !nt.isGlobalGround);
      const gndNet = sheet.nets.find(nt => nt.isGlobalGround);
      if (pins.length === 2 && outNet && gndNet) {
        outNet.connectedPins.push({ instanceId: id, pinName: pins[0] });
        gndNet.connectedPins.push({ instanceId: id, pinName: pins[1] });
      }
    }

    function placePrimitive(kindId, prefix, defaultParams) {
      pushUndo();
      const sheet = activeSheet();
      const G = gridPitch();
      const id = nextInstanceId(prefix);
      const count = sheet.components.length;
      const x = Math.round((160 + (count * 60) % 240) / G) * G;
      const y = Math.round((240) / G) * G;
      sheet.components.push({
        instanceId: id, deviceKindId: kindId, x, y, rotationDegrees: 0, parameters: defaultParams,
        mirrorX: false, mirrorY: false
      });
      if (['spice.resistor','spice.capacitor','spice.inductor','spice.diode'].includes(kindId)) {
        autoConnectNewPart(id, ['p', 'n']);
      }
      selectedInstance = id;
      refreshAllSchematicViews();
      runSchematicSim();
    }

    function placeLibraryPart(part) {
      pushUndo();
      const sheet = activeSheet();
      const G = gridPitch();
      const id = nextInstanceId(part.spicePrefix || 'U');
      const count = sheet.components.length;
      const x = Math.round((160 + (count * 60) % 240) / G) * G;
      const y = Math.round((240) / G) * G;
      sheet.components.push({
        instanceId: id,
        deviceKindId: part.baseDeviceKindId,
        x, y, rotationDegrees: 0,
        parameters: structuredClone(part.defaultParameters || {}),
        mirrorX: false, mirrorY: false,
        modelName: part.attachedModel?.modelName || null,
        libraryPartId: part.id,
        displayValue: part.attachedModel?.modelName || part.name
      });
      if (part.pins && part.pins.length === 2) {
        autoConnectNewPart(id, [part.pins[0].name, part.pins[1].name]);
      }
      selectedInstance = id;
      activateWorkspace('schematic');
      refreshAllSchematicViews();
      runSchematicSim();
    }

    // ---- MODE, EDIT & ARRANGEMENT COMMANDS ----
    let wireBendMode = 'hv'; // 'hv' (L horizontal-first), 'vh' (L vertical-first), 'z' (centered Z)
    function setMode(m) {
      editMode = m;
      wireStartPin = null;
      document.getElementById('mode-move').classList.toggle('mode-on', m === 'move');
      document.getElementById('mode-wire').classList.toggle('mode-on', m === 'wire');
      document.getElementById('erc-status').textContent = m === 'wire'
        ? 'WIRE MODE: Click source pin then destination pin (Space flips L/Z bend).'
        : 'SELECT / PROBE MODE: Drag parts to auto-connect touching pins or inline-split wires; press A to Auto-Connect or G to Gloss.';
    }
    document.getElementById('mode-move').addEventListener('click', () => setMode('move'));
    document.getElementById('mode-wire').addEventListener('click', () => setMode('wire'));

    async function runAutoConnect(droppedInstanceId = null, silentIfNoChange = false) {
      try {
        const res = await fetch('/api/schematic/auto-connect', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({
            document: currentSchem,
            activeSheetId,
            droppedInstanceId,
            gridStyle: gridStyle()
          })
        });
        if (!res.ok) return;
        const data = await res.json();
        const totalEdits = (data.pins_connected || 0) + (data.nets_merged || 0) + (data.wires_split || 0);
        if (totalEdits > 0 && data.document) {
          if (!droppedInstanceId) pushUndo();
          currentSchem = data.document;
          refreshAllSchematicViews();
          const m = data.metrics || {};
          const parts = [];
          if (data.pins_connected > 0) parts.push(`+${data.pins_connected} pin${data.pins_connected === 1 ? '' : 's'}`);
          if (data.nets_merged > 0) parts.push(`${data.nets_merged} net merge${data.nets_merged === 1 ? '' : 's'}`);
          if (data.wires_split > 0) parts.push(`${data.wires_split} inline wire split${data.wires_split === 1 ? '' : 's'}`);
          document.getElementById('erc-status').textContent =
            `Auto-Connect: ${parts.join(', ')} | Glossed ${m.segmentsBeforeGloss ?? 0}→${m.segmentsAfterGloss ?? 0} segs (${m.crossingCount ?? 0} crossings, ${m.obstacleViolations ?? 0} collisions).`;
          runSchematicSim();
        } else if (!silentIfNoChange) {
          document.getElementById('erc-status').textContent =
            'Auto-Connect: No unconnected touching pins, wire taps, or aligned floating pins found.';
        }
      } catch (err) {
        console.warn('Auto-connect failed:', err);
      }
    }

    async function runGlossWires() {
      try {
        pushUndo();
        const res = await fetch('/api/schematic/gloss', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({
            document: currentSchem,
            activeSheetId,
            gridStyle: gridStyle()
          })
        });
        if (!res.ok) return;
        const data = await res.json();
        if (data.document) {
          currentSchem = data.document;
        }
        if (data.svg) {
          document.getElementById('svg-host').innerHTML = data.svg;
          bindSvgInteractions();
        } else {
          refreshAllSchematicViews();
        }
        const m = data.metrics || {};
        document.getElementById('erc-status').textContent =
          `Gloss Wires: ${m.segmentsBeforeGloss ?? 0}→${m.segmentsAfterGloss ?? 0} segs, ${m.bendCountBeforeGloss ?? 0}→${m.bendCountAfterGloss ?? 0} bends, ${m.crossingCount ?? 0} hop crossings, ${m.junctionCount ?? 0} junctions, ${m.obstacleViolations ?? 0} collisions.`;
      } catch (err) {
        console.warn('Gloss wires failed:', err);
      }
    }

    document.getElementById('btn-auto-connect').addEventListener('click', () => runAutoConnect(null, false));
    document.getElementById('btn-gloss-wires').addEventListener('click', runGlossWires);
    document.getElementById('btn-undo').addEventListener('click', doUndo);
    document.getElementById('btn-redo').addEventListener('click', doRedo);

    function rotateSelected() {
      const sheet = activeSheet();
      const target = sheet.components.find(c => c.instanceId === selectedInstance) || sheet.components[0];
      if (!target) return;
      pushUndo();
      target.rotationDegrees = (target.rotationDegrees + 90) % 360;
      refreshAllSchematicViews();
      runSchematicSim();
    }
    function mirrorSelected() {
      const sheet = activeSheet();
      const target = sheet.components.find(c => c.instanceId === selectedInstance) || sheet.components[0];
      if (!target) return;
      pushUndo();
      target.mirrorX = !target.mirrorX;
      refreshAllSchematicViews();
      runSchematicSim();
    }
    function deleteSelected() {
      if (!selectedInstance) return;
      pushUndo();
      const sheet = activeSheet();
      sheet.components = sheet.components.filter(c => c.instanceId !== selectedInstance);
      sheet.nets.forEach(n => {
        n.connectedPins = n.connectedPins.filter(p => p.instanceId !== selectedInstance);
      });
      sheet.nets = sheet.nets.filter(n => n.connectedPins.length > 0 || n.isGlobalGround);
      selectedInstance = null;
      refreshAllSchematicViews();
      runSchematicSim();
    }
    document.getElementById('btn-rotate').addEventListener('click', rotateSelected);
    document.getElementById('btn-mirror').addEventListener('click', mirrorSelected);
    document.getElementById('btn-delete').addEventListener('click', deleteSelected);
    document.getElementById('btn-align-x').addEventListener('click', () => {
      const comps = activeSheet().components;
      if (comps.length < 2) return;
      pushUndo();
      const G = gridPitch();
      const avgY = Math.round((comps.reduce((s, c) => s + c.y, 0) / comps.length) / G) * G;
      comps.forEach(c => { c.y = avgY; });
      refreshAllSchematicViews();
      runSchematicSim();
    });
    document.getElementById('btn-snap-all').addEventListener('click', () => {
      pushUndo();
      const G = gridPitch();
      activeSheet().components.forEach(c => {
        c.x = Math.round(c.x / G) * G;
        c.y = Math.round(c.y / G) * G;
      });
      refreshAllSchematicViews();
      runSchematicSim();
    });

    document.getElementById('btn-add-directive').addEventListener('click', () => {
      const text = prompt('Enter SPICE directive or sheet note (e.g. .PARAM Rload=2k or .TEMP 27):', '.TEMP 27');
      if (!text) return;
      pushUndo();
      const sheet = activeSheet();
      sheet.annotations = sheet.annotations || [];
      const idx = sheet.annotations.length;
      sheet.annotations.push({
        id: 'ann_' + (idx + 1), x: 80, y: 260 + idx * 24, text: text.trim(),
        isSpiceDirective: text.trim().startsWith('.')
      });
      runSchematicSim();
    });

    document.getElementById('btn-add-port').addEventListener('click', () => {
      const name = prompt('Enter off-sheet / hierarchical port name (shared net name across sheets, e.g. mid or out):', 'mid');
      if (!name) return;
      pushUndo();
      const sheet = activeSheet();
      sheet.ports = sheet.ports || [];
      const idx = sheet.ports.length;
      sheet.ports.push({ name: name.trim(), x: 420, y: 80 + idx * 32, direction: 'inout' });
      refreshAllSchematicViews();
      runSchematicSim();
    });

    // ---- SAVE / OPEN / IMPORT SPICE / SAVE SHEET AS SUBCKT ----
    document.getElementById('btn-save-schem').addEventListener('click', async () => {
      const resp = await fetch('/api/schematic/save', {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ document: currentSchem, author: 'Spice V2 Studio' })
      });
      const data = await resp.json();
      if (data.content) {
        downloadText(data.filename, data.content, 'application/json;charset=utf-8');
        document.getElementById('erc-status').textContent = `Saved ${data.filename} (schema v${data.schema_version}, sha256=${(data.sha256||'').slice(0,12)}...)`;
      }
    });

    document.getElementById('btn-open-schem').addEventListener('click', () => document.getElementById('file-open-schem').click());
    document.getElementById('file-open-schem').addEventListener('change', async (e) => {
      const file = e.target.files?.[0];
      if (!file) return;
      const content = await file.text();
      const resp = await fetch('/api/schematic/load', {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ content, verifyChecksum: true })
      });
      const data = await resp.json();
      if (!data.loaded) {
        alert('Failed to load schematic (fail-closed): ' + data.error);
        return;
      }
      pushUndo();
      currentSchem = data.document;
      activeSheetId = currentSchem.rootSheet?.sheetId || 'root';
      selectedInstance = null;
      refreshAllSchematicViews();
      runSchematicSim();
      e.target.value = '';
    });

    document.getElementById('btn-import-spice').addEventListener('click', () => {
      openModal(`
        <div style="display:flex;justify-content:space-between;align-items:center">
          <h3 style="margin:0">Import SPICE Netlist to Schematic</h3>
          <button class="icon-btn" onclick="closeModal()">Close</button>
        </div>
        <textarea id="import-spice-box" rows="10">* Paste any SPICE deck (R/C/L/V/I/D/M/Q/J + .MODEL)
V1 in 0 DC 12 AC 1
R1 in mid 1k
R2 mid out 2k
C1 out 0 100n
.END</textarea>
        <div style="display:flex;justify-content:flex-end;gap:8px">
          <button class="icon-btn" onclick="closeModal()">Cancel</button>
          <button class="icon-btn primary" id="btn-do-import">Import &amp; Layout</button>
        </div>
      `);
      document.getElementById('btn-do-import').onclick = async () => {
        const spiceText = document.getElementById('import-spice-box').value;
        const resp = await fetch('/api/schematic/import-spice', {
          method: 'POST', headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ spiceText })
        });
        const data = await resp.json();
        if (data.imported) {
          pushUndo();
          currentSchem = data.document;
          activeSheetId = currentSchem.rootSheet?.sheetId || 'root';
          selectedInstance = null;
          closeModal();
          refreshAllSchematicViews();
          runSchematicSim();
        }
      };
    });

    document.getElementById('btn-import-spicenet').addEventListener('click', () => {
      openModal(`
        <div style="display:flex;justify-content:space-between;align-items:center">
          <h3 style="margin:0">Import Flagship Netlist (.spicenet / .spice.svg / VeloSim JSON)</h3>
          <button class="icon-btn" onclick="closeModal()">Close</button>
        </div>
        <div style="display:flex;gap:8px;align-items:center">
          <button class="icon-btn" id="btn-spicenet-file">Load File (.spicenet / .spice.svg / .velosim.json)</button>
          <input id="file-spicenet-in" type="file" accept=".spicenet,.svg,.json,.txt" style="display:none" />
          <span style="font-size:11px;color:var(--muted)">Omit layout{} to auto-place left-to-right!</span>
        </div>
        <textarea id="import-spicenet-box" rows="13">// Hierarchical .spicenet example (zero coordinates required!)
netlist "two_stage_rc" format="spice.netlist.v3" {
  module RcStage(r=1k, c=1uF) {
    ports { in:in, out:out, gnd:power }
    part R1 "spice.resistor" ohms=$r footprint="0603"
    part C1 "spice.capacitor" farads=$c footprint="0603"
    chain in -> R1 -> out -> C1 -> gnd
  }
  circuit {
    part V1 "spice.vsrc" dc_volts=5V ac_mag=1V
    use s1 = RcStage(r=1k, c=1uF)
    use s2 = RcStage(r=2.2k, c=470nF)
    net in  { V1.p; s1.in }
    net mid { s1.out; s2.in }
    net out { s2.out }
    net GND ground=true { V1.n; s1.gnd; s2.gnd }
  }
}</textarea>
        <div id="spicenet-import-err" class="err" style="font-family:var(--mono);font-size:11px"></div>
        <div style="display:flex;justify-content:flex-end;gap:8px">
          <button class="icon-btn" onclick="closeModal()">Cancel</button>
          <button class="icon-btn sim-btn" id="btn-do-spicenet">Elaborate, Auto-Layout &amp; Simulate</button>
        </div>
      `);
      document.getElementById('btn-spicenet-file').onclick = () => document.getElementById('file-spicenet-in').click();
      document.getElementById('file-spicenet-in').onchange = async (e) => {
        const f = e.target.files?.[0];
        if (f) document.getElementById('import-spicenet-box').value = await f.text();
      };
      document.getElementById('btn-do-spicenet').onclick = async () => {
        const content = document.getElementById('import-spicenet-box').value;
        const resp = await fetch('/api/schematic/import-netlist', {
          method: 'POST', headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ content })
        });
        const data = await resp.json();
        if (!resp.ok || !data.imported) {
          document.getElementById('spicenet-import-err').textContent =
            (data.diagnostics || []).map(d => `${d.code}: ${d.message}`).join('; ') || data.error || 'Import failed';
          return;
        }
        pushUndo();
        currentSchem = data.document;
        activeSheetId = currentSchem.rootSheet?.sheetId || 'root';
        selectedInstance = null;
        closeModal();
        refreshAllSchematicViews();
        runSchematicSim();
      };
    });

    document.getElementById('btn-sheet-to-part').addEventListener('click', async () => {
      const name = prompt('Create reusable .SUBCKT component in library from this schematic.\nComponent Name:', currentSchem.name + '_block');
      if (!name) return;
      const resp = await fetch('/api/library/from-schematic', {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ document: currentSchem, name, category: 'Custom Subcircuits' })
      });
      const data = await resp.json();
      if (!data.saved) {
        alert('Failed: ' + (data.error || 'unknown error'));
        return;
      }
      await loadLibrary();
      document.getElementById('erc-status').textContent = `Saved '${data.part.name}' (${data.part.attachedModel.modelName}) to persistent library!`;
    });

    // ---- INSPECTOR & NAVIGATOR ----
    function renderInspector() {
      const host = document.getElementById('inspector-host');
      const sheet = activeSheet();
      const comp = sheet.components.find(c => c.instanceId === selectedInstance);
      if (!comp) {
        host.innerHTML = `<div style="font-size:12px;color:var(--dim)">Active sheet: <b>${escapeHtmlAttr(sheet.title || sheet.sheetId)}</b>. Click any component on the schematic to inspect/edit its refdes, attached model, position, rotation, and parameters.</div>`;
      } else {
        const compatModels = libraryEntries.filter(e => e.part.baseDeviceKindId === comp.deviceKindId && e.part.attachedModel);
        const modelOpts = ['<option value="">(Default / Inline Parameters)</option>']
          .concat(compatModels.map(e => {
            const m = e.part.attachedModel.modelName;
            const sel = (comp.modelName === m || comp.libraryPartId === e.part.id) ? 'selected' : '';
            return `<option value="${e.part.id}" ${sel}>${e.part.name} [${m}]</option>`;
          })).join('');
        const paramEntries = Object.entries(comp.parameters || {});
        const paramRows = paramEntries.map(([k, v]) => `
          <div class="field"><label>${k}</label><input data-insp-param="${k}" value="${v}" /></div>
        `).join('');
        const primaryTweakKeys = ['ohms', 'farads', 'henries', 'resistance_ohms', 'capacitance_f', 'inductance_h', 'dc_volts', 'dc_amps', 'gain', 'bf', 'vth0_volts'];
        const tweakKey = primaryTweakKeys.find(k => typeof comp.parameters?.[k] === 'number')
          || paramEntries.find(([, v]) => typeof v === 'number' && Number.isFinite(v))?.[0] || null;
        const tweakVal = tweakKey ? Number(comp.parameters[tweakKey]) : null;
        const tweakHtml = (tweakKey && Number.isFinite(tweakVal)) ? `
          <div style="margin:6px 0 8px;padding:7px 8px;border:1px solid var(--border);border-radius:7px;background:rgba(14,165,233,0.06)">
            <div style="display:flex;justify-content:space-between;align-items:center;font-size:11px;margin-bottom:4px">
              <span style="color:var(--accent);font-weight:600">Live Tweak: ${tweakKey}</span>
              <span id="insp-tweak-readout" style="font-family:var(--mono);color:var(--fg)">${tweakVal.toPrecision(4)}</span>
            </div>
            <input id="insp-tweak-slider" type="range" min="-1" max="1" step="0.01" value="0" style="width:100%;accent-color:var(--accent)" title="Logarithmic 0.1x to 10x live component tweak (hot-swaps live solver)" />
            <div style="display:flex;gap:5px;margin-top:4px;align-items:center">
              <button id="insp-tweak-half" class="icon-btn" style="padding:2px 7px;font-size:10.5px">&divide;2</button>
              <button id="insp-tweak-reset" class="icon-btn" style="padding:2px 7px;font-size:10.5px">1&times; Base</button>
              <button id="insp-tweak-dbl" class="icon-btn" style="padding:2px 7px;font-size:10.5px">&times;2</button>
              <span style="margin-left:auto;font-size:10px;color:var(--dim)">0.1&times;&ndash;10&times;</span>
            </div>
          </div>` : '';
        host.innerHTML = `
          <div class="form-grid">
            <div class="field"><label>RefDes (ID)</label><input id="insp-id" value="${comp.instanceId}" /></div>
            <div class="field"><label>Device Kind</label><input value="${comp.deviceKindId}" disabled /></div>
            <div class="field"><label>X (snapped)</label><input id="insp-x" type="number" step="20" value="${comp.x}" /></div>
            <div class="field"><label>Y (snapped)</label><input id="insp-y" type="number" step="20" value="${comp.y}" /></div>
          </div>
          ${compatModels.length > 0 ? `<div class="field"><label>Attached Library Model</label><select id="insp-model">${modelOpts}</select></div>` : ''}
          ${tweakHtml}
          <div class="form-grid">${paramRows}</div>
          <div style="display:flex;gap:6px">
            <button id="insp-rot" class="icon-btn">Rotate 90°</button>
            <button id="insp-mir" class="icon-btn">Mirror X</button>
            <button id="insp-del" class="icon-btn danger">Delete</button>
          </div>
        `;
        if (tweakKey && Number.isFinite(tweakVal)) {
          const baseVal = tweakVal !== 0 ? tweakVal : 1.0;
          const slider = document.getElementById('insp-tweak-slider');
          const readoutEl = document.getElementById('insp-tweak-readout');
          let tweakTimer = null;
          const applyTweakedValue = (nextVal) => {
            if (!Number.isFinite(nextVal)) return;
            comp.parameters[tweakKey] = nextVal;
            const paramInp = host.querySelector(`input[data-insp-param="${tweakKey}"]`);
            if (paramInp) paramInp.value = String(Number(nextVal.toPrecision(5)));
            if (readoutEl) readoutEl.textContent = nextVal.toPrecision(4);
            if (typeof liveCtrl !== 'undefined' && liveCtrl.running) {
              hotSwapLiveIfRunning();
            } else {
              clearTimeout(tweakTimer);
              tweakTimer = setTimeout(() => runSchematicSim(), 90);
            }
          };
          slider.oninput = () => {
            const mult = Math.pow(10, Number(slider.value));
            applyTweakedValue(baseVal * mult);
          };
          document.getElementById('insp-tweak-half').onclick = () => {
            pushUndo();
            const v = (comp.parameters[tweakKey] || baseVal) * 0.5;
            slider.value = String(Math.max(-1, Math.min(1, Math.log10(Math.abs(v / baseVal) || 1))));
            applyTweakedValue(v);
          };
          document.getElementById('insp-tweak-dbl').onclick = () => {
            pushUndo();
            const v = (comp.parameters[tweakKey] || baseVal) * 2.0;
            slider.value = String(Math.max(-1, Math.min(1, Math.log10(Math.abs(v / baseVal) || 1))));
            applyTweakedValue(v);
          };
          document.getElementById('insp-tweak-reset').onclick = () => {
            pushUndo();
            slider.value = '0';
            applyTweakedValue(baseVal);
          };
        }
        document.getElementById('insp-id').onchange = (e) => {
          const newId = e.target.value.trim();
          if (!newId || newId === comp.instanceId) return;
          pushUndo();
          const oldId = comp.instanceId;
          comp.instanceId = newId;
          sheet.nets.forEach(n => n.connectedPins.forEach(p => { if (p.instanceId === oldId) p.instanceId = newId; }));
          selectedInstance = newId;
          refreshAllSchematicViews();
          runSchematicSim();
        };
        document.getElementById('insp-x').onchange = (e) => { pushUndo(); comp.x = Number(e.target.value) || comp.x; runSchematicSim(); };
        document.getElementById('insp-y').onchange = (e) => { pushUndo(); comp.y = Number(e.target.value) || comp.y; runSchematicSim(); };
        const msel = document.getElementById('insp-model');
        if (msel) {
          msel.onchange = () => {
            pushUndo();
            const found = libraryEntries.find(x => x.part.id === msel.value)?.part;
            if (found) {
              comp.libraryPartId = found.id;
              comp.modelName = found.attachedModel?.modelName || null;
              comp.displayValue = found.attachedModel?.modelName || found.name;
              comp.parameters = structuredClone(found.defaultParameters || comp.parameters);
            } else {
              comp.libraryPartId = null;
              comp.modelName = null;
              comp.displayValue = null;
            }
            refreshAllSchematicViews();
            runSchematicSim();
          };
        }
        host.querySelectorAll('input[data-insp-param]').forEach(inp => {
          inp.onchange = () => {
            const v = Number(inp.value);
            if (Number.isFinite(v)) {
              pushUndo();
              comp.parameters[inp.dataset.inspParam] = v;
              runSchematicSim();
            }
          };
        });
        document.getElementById('insp-rot').onclick = rotateSelected;
        document.getElementById('insp-mir').onclick = mirrorSelected;
        document.getElementById('insp-del').onclick = deleteSelected;
      }

      // Compact live table of all components on active sheet
      const tblHost = document.getElementById('comp-editor');
      tblHost.innerHTML = '';
      const tbl = document.createElement('table');
      tbl.innerHTML = '<thead><tr><th>Part</th><th>Model / Value</th><th>Pos</th></tr></thead>';
      const tb = document.createElement('tbody');
      sheet.components.forEach(c => {
        const tr = document.createElement('tr');
        tr.style.cursor = 'pointer';
        const summary = c.modelName || Object.entries(c.parameters || {}).map(([k,v]) => `${k}=${v}`).slice(0,1).join('');
        tr.innerHTML = `<td><b>${c.instanceId}</b></td><td>${summary}</td><td>(${c.x},${c.y}) ${c.rotationDegrees}°</td>`;
        tr.onclick = () => { selectedInstance = c.instanceId; renderInspector(); };
        tb.appendChild(tr);
      });
      tbl.appendChild(tb);
      tblHost.appendChild(tbl);
    }

    function renderNavigator(diagnostics = []) {
      const sheet = activeSheet();
      const sheetsEl = document.getElementById('nav-sheets');
      sheetsEl.innerHTML = '';
      allSheets().forEach((s, idx) => {
        const row = document.createElement('div');
        row.className = 'nav-row' + (s.sheetId === sheet.sheetId ? ' active' : '');
        row.innerHTML = `<span>${idx === 0 ? 'Root: ' : ''}${escapeHtmlAttr(s.title || s.sheetId)}</span><span style="color:var(--dim)">${s.sheetId} (${(s.components || []).length})</span>`;
        row.onclick = () => setActiveSheet(s.sheetId);
        sheetsEl.appendChild(row);
      });

      const instEl = document.getElementById('nav-instances');
      instEl.innerHTML = '';
      document.getElementById('nav-inst-count').textContent = sheet.components.length;
      sheet.components.forEach(c => {
        const row = document.createElement('div');
        row.className = 'nav-row' + (c.instanceId === selectedInstance ? ' active' : '');
        row.innerHTML = `<span><b>${c.instanceId}</b> ${c.modelName || c.deviceKindId.replace('spice.','')}</span><span style="color:var(--dim)">(${c.x},${c.y})</span>`;
        row.onclick = () => { selectedInstance = c.instanceId; activateDockTab('right', 'inspector'); renderInspector(); renderNavigator(diagnostics); };
        instEl.appendChild(row);
      });

      const netEl = document.getElementById('nav-nets');
      netEl.innerHTML = '';
      document.getElementById('nav-net-count').textContent = sheet.nets.length;
      sheet.nets.forEach(n => {
        const sig = resolvedNetSignal(sheet, n);
        const row = document.createElement('div');
        row.className = 'nav-row' + (sig && schemProbed.has(sig) ? ' active' : '');
        row.innerHTML = `<span>${n.netName}${n.isGlobalGround ? ' (0)' : ''}</span><span style="color:var(--dim)">${n.connectedPins.length} pins</span>`;
        if (sig) {
          row.onclick = () => { if (schemProbed.has(sig)) schemProbed.delete(sig); else schemProbed.add(sig); renderSchemPlot(); renderNavigator(diagnostics); };
        }
        netEl.appendChild(row);
      });

      const ercEl = document.getElementById('nav-erc');
      ercEl.innerHTML = '';
      document.getElementById('nav-erc-count').textContent = diagnostics.length;
      if (diagnostics.length === 0) {
        ercEl.innerHTML = '<div class="nav-row"><span class="ok">0 ERC violations</span></div>';
      } else {
        diagnostics.forEach(d => {
          const row = document.createElement('div');
          row.className = 'nav-row';
          row.innerHTML = `<span class="${d.severity === 'error' ? 'err' : 'amber'}">[${d.code}] ${d.message}</span>`;
          ercEl.appendChild(row);
        });
      }
    }

    function refreshAllSchematicViews() {
      renderSheetBar();
      renderInspector();
      renderNavigator(lastSchemResult?.diagnostics || []);
    }

    // ---- PAN / ZOOM & SVG INTERACTIONS ----
    function applyViewBox(svg) {
      if (!svg || !zoomState.vb) return;
      const v = zoomState.vb;
      svg.setAttribute('viewBox', `${v.x.toFixed(1)} ${v.y.toFixed(1)} ${v.w.toFixed(1)} ${v.h.toFixed(1)}`);
      document.getElementById('zoom-reset').textContent = Math.round(zoomState.scale * 100) + '%';
    }
    function zoomBy(factor) {
      const svg = document.querySelector('#svg-host svg');
      if (!svg || !zoomState.vb) return;
      const cx = zoomState.vb.x + zoomState.vb.w * 0.5;
      const cy = zoomState.vb.y + zoomState.vb.h * 0.5;
      zoomState.scale = Math.min(4.0, Math.max(0.35, zoomState.scale * factor));
      zoomState.vb.w = zoomState.baseVb.w / zoomState.scale;
      zoomState.vb.h = zoomState.baseVb.h / zoomState.scale;
      zoomState.vb.x = cx - zoomState.vb.w * 0.5;
      zoomState.vb.y = cy - zoomState.vb.h * 0.5;
      applyViewBox(svg);
    }
    function fitCanvas() {
      const svg = document.querySelector('#svg-host svg');
      if (!svg || !zoomState.baseVb) return;
      zoomState.scale = 1.0;
      zoomState.vb = { ...zoomState.baseVb };
      applyViewBox(svg);
    }
    document.getElementById('zoom-in').addEventListener('click', () => zoomBy(1.2));
    document.getElementById('zoom-out').addEventListener('click', () => zoomBy(1 / 1.2));
    document.getElementById('zoom-reset').addEventListener('click', fitCanvas);
    document.getElementById('zoom-fit').addEventListener('click', fitCanvas);

    function svgPoint(svg, clientX, clientY) {
      const pt = svg.createSVGPoint();
      pt.x = clientX; pt.y = clientY;
      return pt.matrixTransform(svg.getScreenCTM().inverse());
    }

    function connectPins(pinA, pinB) {
      if (pinA.instanceId === pinB.instanceId && pinA.pinName === pinB.pinName) return;
      pushUndo();
      const nets = activeSheet().nets;
      const findNet = (p) => nets.find(n => n.connectedPins.some(cp => cp.instanceId === p.instanceId && cp.pinName === p.pinName));
      const netA = findNet(pinA), netB = findNet(pinB);
      if (netA && netB && netA === netB) return;
      if (netA && netB) {
        const keep = netA.isGlobalGround ? netA : (netB.isGlobalGround ? netB : netA);
        const drop = (keep === netA) ? netB : netA;
        for (const cp of drop.connectedPins) {
          if (!keep.connectedPins.some(x => x.instanceId === cp.instanceId && x.pinName === cp.pinName)) {
            keep.connectedPins.push(cp);
          }
        }
        nets.splice(nets.indexOf(drop), 1);
      } else if (netA) {
        netA.connectedPins.push(pinB);
      } else if (netB) {
        netB.connectedPins.push(pinA);
      } else {
        nets.push({ netName: 'n' + (nets.length + 1), connectedPins: [pinA, pinB], isGlobalGround: false });
      }
      refreshAllSchematicViews();
      runSchematicSim();
    }

    function bindSvgInteractions() {
      const host = document.getElementById('svg-host');
      const svg = host.querySelector('svg');
      if (!svg) return;
      const vbParts = (svg.getAttribute('viewBox') || '0 0 520 320').split(/\s+/).map(Number);
      zoomState.baseVb = { x: vbParts[0], y: vbParts[1], w: vbParts[2], h: vbParts[3] };
      if (!zoomState.vb || Math.abs(zoomState.scale - 1.0) < 0.01) {
        zoomState.vb = { ...zoomState.baseVb };
      } else {
        applyViewBox(svg);
      }

      const snapV = svg.getElementById('snap-v');
      const snapH = svg.getElementById('snap-h');
      const wirePrev = svg.getElementById('wire-preview');
      const acHalo = svg.getElementById('autoconnect-halo');
      const G = gridPitch();

      // Collect existing SVG pin world coordinates for live drag auto-connect magnetic halo
      const allSvgPins = Array.from(svg.querySelectorAll('.spice-pin')).map(el => ({
        instanceId: el.getAttribute('data-instance'),
        pinName: el.getAttribute('data-pin'),
        cx: parseFloat(el.getAttribute('data-wx') || el.getAttribute('cx') || '0'),
        cy: parseFloat(el.getAttribute('data-wy') || el.getAttribute('cy') || '0')
      }));

      // Mouse wheel zoom + background drag pan
      svg.addEventListener('wheel', (e) => {
        e.preventDefault();
        zoomBy(e.deltaY < 0 ? 1.12 : 1 / 1.12);
      }, { passive: false });

      let panning = false, panStart = null, panVb = null;
      svg.addEventListener('pointerdown', (e) => {
        if (e.target.closest('.spice-component') || e.target.closest('.spice-pin') || e.target.closest('.spice-net')) return;
        panning = true;
        panStart = { x: e.clientX, y: e.clientY };
        panVb = { ...zoomState.vb };
        svg.style.cursor = 'grabbing';
      });
      svg.addEventListener('pointermove', (e) => {
        const pt = svgPoint(svg, e.clientX, e.clientY);
        const sx = Math.round(pt.x / G) * G, sy = Math.round(pt.y / G) * G;
        document.getElementById('cursor-coords').textContent = `X: ${sx}  Y: ${sy}  |  Grid: ${G}px (${gridStyle()})`;
        if (panning && panStart && panVb) {
          const rect = svg.getBoundingClientRect();
          const dx = (e.clientX - panStart.x) * (panVb.w / Math.max(1, rect.width));
          const dy = (e.clientY - panStart.y) * (panVb.h / Math.max(1, rect.height));
          zoomState.vb = { x: panVb.x - dx, y: panVb.y - dy, w: panVb.w, h: panVb.h };
          applyViewBox(svg);
          return;
        }
        if (editMode === 'wire' && wireStartPin && wirePrev) {
          let pts;
          if (wireBendMode === 'hv') {
            pts = `${wireStartPin.sx},${wireStartPin.sy} ${sx},${wireStartPin.sy} ${sx},${sy}`;
          } else if (wireBendMode === 'vh') {
            pts = `${wireStartPin.sx},${wireStartPin.sy} ${wireStartPin.sx},${sy} ${sx},${sy}`;
          } else {
            const midX = Math.round((0.5 * (wireStartPin.sx + sx)) / G) * G;
            pts = `${wireStartPin.sx},${wireStartPin.sy} ${midX},${wireStartPin.sy} ${midX},${sy} ${sx},${sy}`;
          }
          wirePrev.setAttribute('points', pts);
          wirePrev.setAttribute('visibility', 'visible');
        }
      });
      window.addEventListener('pointerup', () => { if (panning) { panning = false; svg.style.cursor = 'default'; } });

      // Net click -> toggle waveform cross-probe (Shift+Click -> differential probe v(a)-v(b), Alt+Click -> pin mini-scope)
      svg.querySelectorAll('.spice-net').forEach(el => {
        const sig = el.getAttribute('data-signal');
        if (!sig) return;
        if (schemProbed.has(sig)) el.classList.add('probed');
        el.addEventListener('click', (e) => {
          if (editMode !== 'move') return;
          e.stopPropagation();
          const netName = el.getAttribute('data-effective-net') || el.getAttribute('data-net') || sig.replace(/^v\((.*)\)$/i, '$1');
          if (typeof liveCtrl !== 'undefined' && liveCtrl.dmmPick) {
            if (liveCtrl.dmmPick === 'pos') liveCtrl.dmmPosNet = netName;
            else liveCtrl.dmmNegNet = netName;
            liveCtrl.dmmPick = null;
            if (typeof updateFloatingDmm === 'function') updateFloatingDmm(liveCtrl.lastSignals, liveCtrl.rollSeries || lastSchemResult?.series || {}, liveCtrl.rollAxis || lastSchemResult?.axis || []);
            return;
          }
          if (e.altKey) {
            if (typeof spawnOrTogglePinnedScope === 'function') spawnOrTogglePinnedScope(netName, false);
            return;
          }
          if (e.shiftKey && schemWaveViewer && schemProbed.size > 0) {
            const refSig = [...schemProbed].find(s => s !== sig);
            if (refSig) {
              schemWaveViewer.addMathExpression(`${sig} - ${refSig}`);
              return;
            }
          }
          if (schemProbed.has(sig)) schemProbed.delete(sig); else schemProbed.add(sig);
          renderSchemPlot();
          renderNavigator(lastSchemResult?.diagnostics || []);
        });
      });

      // Pin click -> orthogonal snap wire drawing
      svg.querySelectorAll('.spice-pin').forEach(pinEl => {
        pinEl.addEventListener('click', (e) => {
          e.stopPropagation();
          const pin = { instanceId: pinEl.getAttribute('data-instance'), pinName: pinEl.getAttribute('data-pin') };
          if (!wireStartPin) {
            setMode('wire');
            const pt = svgPoint(svg, e.clientX, e.clientY);
            wireStartPin = { ...pin, sx: Math.round(pt.x / G) * G, sy: Math.round(pt.y / G) * G };
            pinEl.classList.add('wire-start');
          } else {
            const start = wireStartPin;
            wireStartPin = null;
            if (wirePrev) wirePrev.setAttribute('visibility', 'hidden');
            connectPins({ instanceId: start.instanceId, pinName: start.pinName }, pin);
            setMode('move');
          }
        });
      });

      // Component drag with snap grid + cyan alignment guides + live emerald auto-connect halo (Shift+Click -> cycle Bypass)
      svg.querySelectorAll('.spice-component').forEach(compEl => {
        const instId = compEl.getAttribute('data-instance');
        if (instId === selectedInstance) compEl.classList.add('selected');
        let dragging = false, moved = false, startPt = null, origX = 0, origY = 0;
        let tuning = false, tuneKey = null, tuneUnit = '', tuneOrig = 0, tuneStartY = 0;
        const ownPins = allSvgPins.filter(p => p.instanceId === instId);
        const otherPins = allSvgPins.filter(p => p.instanceId !== instId);

        const pickTunableParam = (comp) => {
          const p = comp?.parameters || {};
          if (p.wiper !== undefined) return { key: 'wiper', unit: '' };
          if (p.ohms !== undefined) return { key: 'ohms', unit: 'Ω' };
          if (p.farads !== undefined) return { key: 'farads', unit: 'F' };
          if (p.henries !== undefined) return { key: 'henries', unit: 'H' };
          if (p.sin_amp !== undefined) return { key: 'sin_amp', unit: 'V' };
          if (p.pulse_v2 !== undefined) return { key: 'pulse_v2', unit: 'V' };
          if (p.dc_volts !== undefined) return { key: 'dc_volts', unit: 'V' };
          return null;
        };

        compEl.addEventListener('pointerdown', (e) => {
          if (editMode !== 'move' || e.target.classList.contains('spice-pin')) return;
          if (e.shiftKey) {
            e.stopPropagation();
            selectedInstance = instId;
            if (typeof cycleBypassSelected === 'function') cycleBypassSelected();
            return;
          }
          const comp = activeSheet().components.find(c => c.instanceId === instId);
          if (!comp) return;
          selectedInstance = instId;
          svg.querySelectorAll('.spice-component').forEach(el => el.classList.toggle('selected', el === compEl));
          renderInspector();
          renderNavigator(lastSchemResult?.diagnostics || []);

          if (e.ctrlKey || e.altKey) {
            const tp = pickTunableParam(comp);
            if (tp) {
              tuning = true;
              tuneKey = tp.key;
              tuneUnit = tp.unit;
              tuneOrig = Number(comp.parameters[tuneKey]);
              tuneStartY = e.clientY;
              const hud = document.getElementById('live-tune-hud');
              if (hud) {
                hud.style.display = 'block';
                hud.style.left = `${e.clientX + 14}px`;
                hud.style.top = `${e.clientY - 14}px`;
                hud.textContent = `${instId}.${tuneKey} = ${fmtSiAxis(tuneOrig, tuneUnit)}`;
              }
              compEl.setPointerCapture(e.pointerId);
              e.stopPropagation();
              e.preventDefault();
              return;
            }
          }

          if (typeof liveCtrl !== 'undefined' && liveCtrl.dmmPickComp) {
            liveCtrl.dmmTargetComp = instId;
            liveCtrl.dmmPickComp = false;
            updateFloatingDmm(liveCtrl.lastSignals, liveCtrl.rollSeries || lastSchemResult?.series || {}, liveCtrl.rollAxis || lastSchemResult?.axis || []);
            e.stopPropagation();
            e.preventDefault();
            return;
          }

          if (comp.deviceKindId === 'spice.spdt') {
            comp.parameters = comp.parameters || {};
            const nextThrow = (Number(comp.parameters.throw || 0) >= 0.5) ? 0.0 : 1.0;
            comp.parameters.throw = nextThrow;
            updateNotesChip([`${instId} switched to Throw ${nextThrow >= 0.5 ? 'B' : 'A'}`]);
            refreshAllSchematicViews();
            if (typeof hotSwapLiveIfRunning === 'function' && liveCtrl?.sessionId) hotSwapLiveIfRunning();
            else runSchematicSim();
            if (typeof scheduleLiveBodeRefresh === 'function') scheduleLiveBodeRefresh();
            e.stopPropagation();
            e.preventDefault();
            return;
          }

          if (comp.deviceKindId === 'spice.logic_in') {
            comp.parameters = comp.parameters || {};
            const nextState = (Number(comp.parameters.state || 0) >= 0.5) ? 0.0 : 1.0;
            comp.parameters.state = nextState;
            updateNotesChip([`${instId} Logic Input -> ${nextState >= 0.5 ? '1 (HIGH)' : '0 (LOW)'}`]);
            refreshAllSchematicViews();
            if (typeof hotSwapLiveIfRunning === 'function' && liveCtrl?.sessionId) hotSwapLiveIfRunning();
            else runSchematicSim();
            e.stopPropagation();
            e.preventDefault();
            return;
          }

          if (comp.deviceKindId === 'spice.fuse') {
            comp.parameters = comp.parameters || {};
            const nextBlown = (Number(comp.parameters.blown || 0) >= 0.5) ? 0.0 : 1.0;
            comp.parameters.blown = nextBlown;
            updateNotesChip([`${instId} Fuse -> ${nextBlown >= 0.5 ? 'BLOWN (Open)' : 'RESET (OK)'}`]);
            refreshAllSchematicViews();
            if (typeof hotSwapLiveIfRunning === 'function' && liveCtrl?.sessionId) hotSwapLiveIfRunning();
            else runSchematicSim();
            e.stopPropagation();
            e.preventDefault();
            return;
          }

          if (comp.deviceKindId === 'spice.gate') {
            comp.parameters = comp.parameters || {};
            const nextType = (Math.round(Number(comp.parameters.gate_type || 0)) + 1) % 7;
            comp.parameters.gate_type = nextType;
            const names = ['AND', 'OR', 'NAND', 'NOR', 'XOR', 'XNOR', 'NOT'];
            updateNotesChip([`${instId} Gate -> ${names[nextType]}`]);
            refreshAllSchematicViews();
            if (typeof hotSwapLiveIfRunning === 'function' && liveCtrl?.sessionId) hotSwapLiveIfRunning();
            else runSchematicSim();
            e.stopPropagation();
            e.preventDefault();
            return;
          }

          if (comp.deviceKindId === 'spice.button') {
            comp.parameters = comp.parameters || {};
            comp.parameters.pressed = 1.0;
            updateNotesChip([`${instId} PRESSED (holding closed)`]);
            refreshAllSchematicViews();
            if (typeof hotSwapLiveIfRunning === 'function' && liveCtrl?.sessionId) hotSwapLiveIfRunning();
            else runSchematicSim();
            const releaseBtn = () => {
              window.removeEventListener('pointerup', releaseBtn);
              window.removeEventListener('pointercancel', releaseBtn);
              const curComp = activeSheet().components.find(c => c.instanceId === instId);
              if (curComp && curComp.deviceKindId === 'spice.button') {
                curComp.parameters = curComp.parameters || {};
                curComp.parameters.pressed = 0.0;
                updateNotesChip([`${instId} released (open)`]);
                refreshAllSchematicViews();
                if (typeof hotSwapLiveIfRunning === 'function' && liveCtrl?.sessionId) hotSwapLiveIfRunning();
                else runSchematicSim();
              }
            };
            window.addEventListener('pointerup', releaseBtn, { once: true });
            window.addEventListener('pointercancel', releaseBtn, { once: true });
            e.stopPropagation();
            e.preventDefault();
            return;
          }

          dragging = true; moved = false;
          startPt = svgPoint(svg, e.clientX, e.clientY);
          origX = comp.x; origY = comp.y;
          compEl.classList.add('dragging');
          compEl.setPointerCapture(e.pointerId);
          e.stopPropagation();
        });

        compEl.addEventListener('pointermove', (e) => {
          if (tuning && tuneKey) {
            const comp = activeSheet().components.find(c => c.instanceId === instId);
            if (!comp) return;
            const dy = tuneStartY - e.clientY;
            let nextVal = tuneOrig;
            if (tuneKey === 'wiper') {
              nextVal = Math.max(0.02, Math.min(0.98, Math.round((tuneOrig + dy * 0.004) * 100) / 100));
            } else if (tuneUnit === 'V') {
              nextVal = Math.max(-100, Math.min(100, Number((tuneOrig + dy * 0.05).toFixed(3))));
            } else {
              const base = Math.max(1e-12, tuneOrig);
              nextVal = Math.max(1e-12, Number((base * Math.pow(10, dy / 140.0)).toPrecision(3)));
            }
            comp.parameters[tuneKey] = nextVal;
            const hud = document.getElementById('live-tune-hud');
            if (hud) {
              hud.style.left = `${e.clientX + 14}px`;
              hud.style.top = `${e.clientY - 14}px`;
              hud.textContent = tuneKey === 'wiper'
                ? `${instId}.wiper = ${(nextVal * 100).toFixed(0)}%`
                : `${instId}.${tuneKey} = ${fmtSiAxis(nextVal, tuneUnit)}`;
            }
            const now = performance.now();
            if (typeof liveCtrl !== 'undefined' && now - (liveCtrl.tuneLastMs || 0) >= 70) {
              liveCtrl.tuneLastMs = now;
              if (typeof hotSwapLiveIfRunning === 'function' && liveCtrl?.sessionId) hotSwapLiveIfRunning();
              if (typeof scheduleLiveBodeRefresh === 'function') scheduleLiveBodeRefresh();
            }
            return;
          }
          if (!dragging) return;
          const pt = svgPoint(svg, e.clientX, e.clientY);
          const dx = pt.x - startPt.x, dy = pt.y - startPt.y;
          if (Math.hypot(dx, dy) > 3) moved = true;
          const useGrid = gridStyle() !== 'off';
          let nx = useGrid ? Math.round((origX + dx) / G) * G : (origX + dx);
          let ny = useGrid ? Math.round((origY + dy) / G) * G : (origY + dy);

          let alignedX = false, alignedY = false;
          for (const other of activeSheet().components) {
            if (other.instanceId === instId) continue;
            if (Math.abs(nx - other.x) <= G * 0.6) { nx = other.x; alignedX = true; }
            if (Math.abs(ny - other.y) <= G * 0.6) { ny = other.y; alignedY = true; }
          }
          if (snapV) { snapV.setAttribute('x1', nx); snapV.setAttribute('x2', nx); snapV.setAttribute('visibility', alignedX ? 'visible' : 'hidden'); }
          if (snapH) { snapH.setAttribute('y1', ny); snapH.setAttribute('y2', ny); snapH.setAttribute('visibility', alignedY ? 'visible' : 'hidden'); }

          // Show live emerald auto-connect halo whenever a dragged pin approaches another pin
          if (acHalo) {
            const ddx = nx - origX, ddy = ny - origY;
            let hitTarget = null;
            for (const op of ownPins) {
              const px = op.cx + ddx, py = op.cy + ddy;
              for (const tp of otherPins) {
                if (Math.hypot(px - tp.cx, py - tp.cy) <= 15) { hitTarget = tp; break; }
              }
              if (hitTarget) break;
            }
            if (hitTarget) {
              acHalo.setAttribute('cx', hitTarget.cx.toFixed(1));
              acHalo.setAttribute('cy', hitTarget.cy.toFixed(1));
              acHalo.setAttribute('visibility', 'visible');
            } else {
              acHalo.setAttribute('visibility', 'hidden');
            }
          }

          compEl.setAttribute('transform', `translate(${nx.toFixed(1)},${ny.toFixed(1)})`);
          compEl.dataset.nx = nx; compEl.dataset.ny = ny;
        });

        compEl.addEventListener('pointerup', (e) => {
          if (tuning) {
            tuning = false;
            const hud = document.getElementById('live-tune-hud');
            if (hud) hud.style.display = 'none';
            try { compEl.releasePointerCapture(e.pointerId); } catch {}
            pushUndo();
            refreshAllSchematicViews();
            if (typeof hotSwapLiveIfRunning === 'function' && liveCtrl?.sessionId) hotSwapLiveIfRunning();
            else runSchematicSim();
            tuneKey = null;
            return;
          }
          if (!dragging) return;
          dragging = false;
          compEl.classList.remove('dragging');
          if (snapV) snapV.setAttribute('visibility', 'hidden');
          if (snapH) snapH.setAttribute('visibility', 'hidden');
          if (acHalo) acHalo.setAttribute('visibility', 'hidden');
          try { compEl.releasePointerCapture(e.pointerId); } catch {}
          if (moved && compEl.dataset.nx !== undefined) {
            const comp = activeSheet().components.find(c => c.instanceId === instId);
            if (comp) {
              pushUndo();
              comp.x = Number(compEl.dataset.nx);
              comp.y = Number(compEl.dataset.ny);
              // Clear cached routed segments so moved parts re-route & auto-connect cleanly
              for (const nt of activeSheet().nets || []) nt.routedSegments = null;
              refreshAllSchematicViews();
              runAutoConnect(instId, true).then(() => runSchematicSim());
            }
          } else {
            const comp = activeSheet().components.find(c => c.instanceId === instId);
            if (comp && comp.deviceKindId === 'spice.toggle') {
              pushUndo();
              comp.parameters = comp.parameters || {};
              const nextClosed = (comp.parameters.closed ?? 1.0) >= 0.5 ? 0.0 : 1.0;
              comp.parameters.closed = nextClosed;
              updateNotesChip([`${instId} toggled ${nextClosed >= 0.5 ? 'CLOSED (ON)' : 'OPEN (OFF)'}`]);
              refreshAllSchematicViews();
              if (typeof hotSwapLiveIfRunning === 'function' && liveCtrl?.sessionId) hotSwapLiveIfRunning();
              else runSchematicSim();
              return;
            }
            const sig = compEl.getAttribute('data-signal');
            if (sig) {
              if (schemProbed.has(sig)) schemProbed.delete(sig); else schemProbed.add(sig);
              renderSchemPlot();
            }
          }
        });

        // Live mousewheel wiper sweep directly over Potentiometer components
        if (compEl.getAttribute('data-kind') === 'spice.pot') {
          compEl.addEventListener('wheel', (e) => {
            e.preventDefault();
            e.stopPropagation();
            const comp = activeSheet().components.find(c => c.instanceId === instId);
            if (!comp) return;
            comp.parameters = comp.parameters || {};
            const cur = Number(comp.parameters.wiper ?? 0.5);
            const delta = e.deltaY < 0 ? 0.05 : -0.05;
            const next = Math.max(0.02, Math.min(0.98, Math.round((cur + delta) * 100) / 100));
            comp.parameters.wiper = next;
            updateNotesChip([`${instId} wiper -> ${(next * 100).toFixed(0)}%`]);
            refreshAllSchematicViews();
            if (typeof hotSwapLiveIfRunning === 'function' && liveCtrl?.sessionId) hotSwapLiveIfRunning();
            else runSchematicSim();
          }, { passive: false });
        }
      });
    }

    // ---- SPICE-NATIVE MULTI-PANE WAVEFORM VIEWER (SIMD-BACKED) ----
    function fmtSiAxis(v, unit = '') {
      if (!Number.isFinite(v)) return '—';
      const userDig = Number(window.__spiceWaveDigits);
      const hasCustomDig = Number.isInteger(userDig) && userDig >= 3 && userDig <= 9;
      if (unit === 'dB') return `${v.toFixed(hasCustomDig ? Math.max(1, userDig - 2) : 1)} dB`;
      if (unit === '°' || unit === 'deg') return `${v.toFixed(hasCustomDig ? Math.max(1, userDig - 2) : 1)}°`;
      if (Math.abs(v) < 1e-18) return `0${unit ? ' ' + unit : ''}`;
      const abs = Math.abs(v);
      const prefixes = [
        [1e12, 'T'], [1e9, 'G'], [1e6, 'M'], [1e3, 'k'],
        [1, ''], [1e-3, 'm'], [1e-6, 'µ'], [1e-9, 'n'], [1e-12, 'p'], [1e-15, 'f']
      ];
      for (const [scale, p] of prefixes) {
        if (abs >= scale * 0.999) {
          const s = (v / scale);
          const txt = hasCustomDig
            ? s.toPrecision(userDig)
            : (Math.abs(s) >= 100 ? s.toFixed(1) : (Math.abs(s) >= 10 ? s.toFixed(2) : s.toFixed(3)));
          return `${txt.includes('e') ? txt : txt.replace(/\.?0+$/, '')}${p}${unit}`;
        }
      }
      return v.toExponential(hasCustomDig ? Math.max(1, userDig - 1) : 2) + (unit ? ' ' + unit : '');
    }

    function inferSignalUnit(sig, dbMode, mode) {
      if (mode === 'phase') return '°';
      if (dbMode) return 'dB';
      const s = (sig || '').toLowerCase();
      if (s.startsWith('i(')) return 'A';
      if (s.startsWith('v(')) return 'V';
      if (s.startsWith('s1') || s.startsWith('s2')) return '';
      return '';
    }

    // Shared offscreen GPU WebGL2 trace rasterizer (single context across all panes, zero npm deps, automatic 2D fallback)
    class WebGl2TraceEngine {
      constructor() {
        this.canvas = document.createElement('canvas');
        this.gl = null;
        this.program = null;
        this.vbo = null;
        this.available = false;
        this.rendererLabel = '2D';
        this.init();
      }
      init() {
        try {
          const gl = this.canvas.getContext('webgl2', { antialias: true, alpha: true, premultipliedAlpha: true });
          if (!gl) return;
          const vsSrc = `#version 300 es
            precision highp float;
            in vec2 a_pos;
            uniform vec2 u_min;
            uniform vec2 u_max;
            uniform vec4 u_plot; // left, top, pw, ph (in canvas pixels)
            uniform vec2 u_size; // canvas W, H
            void main() {
              vec2 span = max(u_max - u_min, vec2(1e-30));
              vec2 norm = (a_pos - u_min) / span;
              float px = u_plot.x + norm.x * u_plot.z;
              float py = u_plot.y + u_plot.w - norm.y * u_plot.w;
              float ndcX = (px / u_size.x) * 2.0 - 1.0;
              float ndcY = 1.0 - (py / u_size.y) * 2.0;
              gl_Position = vec4(ndcX, ndcY, 0.0, 1.0);
            }`;
          const fsSrc = `#version 300 es
            precision mediump float;
            uniform vec4 u_color;
            out vec4 outColor;
            void main() { outColor = u_color; }`;
          const compile = (type, src) => {
            const sh = gl.createShader(type);
            gl.shaderSource(sh, src);
            gl.compileShader(sh);
            if (!gl.getShaderParameter(sh, gl.COMPILE_STATUS)) { gl.deleteShader(sh); return null; }
            return sh;
          };
          const vs = compile(gl.VERTEX_SHADER, vsSrc);
          const fs = compile(gl.FRAGMENT_SHADER, fsSrc);
          if (!vs || !fs) return;
          const prog = gl.createProgram();
          gl.attachShader(prog, vs);
          gl.attachShader(prog, fs);
          gl.linkProgram(prog);
          gl.deleteShader(vs);
          gl.deleteShader(fs);
          if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) { gl.deleteProgram(prog); return; }
          this.gl = gl;
          this.program = prog;
          this.vbo = gl.createBuffer();
          this.locPos = gl.getAttribLocation(prog, 'a_pos');
          this.locMin = gl.getUniformLocation(prog, 'u_min');
          this.locMax = gl.getUniformLocation(prog, 'u_max');
          this.locPlot = gl.getUniformLocation(prog, 'u_plot');
          this.locSize = gl.getUniformLocation(prog, 'u_size');
          this.locColor = gl.getUniformLocation(prog, 'u_color');
          this.available = true;
          this.rendererLabel = 'WebGL2';
        } catch (_) {
          this.available = false;
          this.rendererLabel = '2D';
        }
      }
      static parseHexRgba(hex, alpha = 1.0) {
        const h = (hex || '#38bdf8').replace('#', '');
        const r = parseInt(h.slice(0, 2), 16) / 255.0;
        const g = parseInt(h.slice(2, 4), 16) / 255.0;
        const b = parseInt(h.slice(4, 6), 16) / 255.0;
        return [r * alpha, g * alpha, b * alpha, alpha];
      }
      renderTracesTo2d(ctx2d, W, H, pad, pw, ph, minX, maxX, minY, maxY, traces) {
        if (!this.available || !this.gl || !traces || traces.length === 0) return false;
        const gl = this.gl;
        if (this.canvas.width !== W || this.canvas.height !== H) {
          this.canvas.width = W;
          this.canvas.height = H;
        }
        gl.viewport(0, 0, W, H);
        gl.disable(gl.SCISSOR_TEST);
        gl.clearColor(0, 0, 0, 0);
        gl.clear(gl.COLOR_BUFFER_BIT);
        gl.enable(gl.BLEND);
        gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
        gl.enable(gl.SCISSOR_TEST);
        gl.scissor(Math.floor(pad.l), Math.floor(H - pad.t - ph), Math.ceil(pw), Math.ceil(ph));
        gl.useProgram(this.program);
        gl.uniform2f(this.locMin, minX, minY);
        gl.uniform2f(this.locMax, maxX, maxY);
        gl.uniform4f(this.locPlot, pad.l, pad.t, pw, ph);
        gl.uniform2f(this.locSize, W, H);
        gl.bindBuffer(gl.ARRAY_BUFFER, this.vbo);
        gl.enableVertexAttribArray(this.locPos);
        gl.vertexAttribPointer(this.locPos, 2, gl.FLOAT, false, 0, 0);

        for (const tr of traces) {
          if (!tr.verts || tr.verts.length < 4) continue;
          const rgba = WebGl2TraceEngine.parseHexRgba(tr.color, tr.alpha ?? 1.0);
          gl.uniform4f(this.locColor, rgba[0], rgba[1], rgba[2], rgba[3]);
          gl.bufferData(gl.ARRAY_BUFFER, tr.verts, gl.STREAM_DRAW);
          gl.drawArrays(gl.LINE_STRIP, 0, tr.verts.length >> 1);
        }
        gl.disable(gl.SCISSOR_TEST);
        ctx2d.drawImage(this.canvas, 0, 0, W, H);
        return true;
      }
      renderBandsTo2d(ctx2d, W, H, pad, pw, ph, minX, maxX, minY, maxY, bands) {
        if (!this.available || !this.gl || !bands || bands.length === 0) return false;
        const gl = this.gl;
        if (this.canvas.width !== W || this.canvas.height !== H) {
          this.canvas.width = W;
          this.canvas.height = H;
        }
        gl.viewport(0, 0, W, H);
        gl.disable(gl.SCISSOR_TEST);
        gl.clearColor(0, 0, 0, 0);
        gl.clear(gl.COLOR_BUFFER_BIT);
        gl.enable(gl.BLEND);
        gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
        gl.enable(gl.SCISSOR_TEST);
        gl.scissor(Math.floor(pad.l), Math.floor(H - pad.t - ph), Math.ceil(pw), Math.ceil(ph));
        gl.useProgram(this.program);
        gl.uniform2f(this.locMin, minX, minY);
        gl.uniform2f(this.locMax, maxX, maxY);
        gl.uniform4f(this.locPlot, pad.l, pad.t, pw, ph);
        gl.uniform2f(this.locSize, W, H);
        gl.bindBuffer(gl.ARRAY_BUFFER, this.vbo);
        gl.enableVertexAttribArray(this.locPos);
        gl.vertexAttribPointer(this.locPos, 2, gl.FLOAT, false, 0, 0);

        for (const band of bands) {
          if (!band.verts || band.verts.length < 8) continue;
          const rgba = WebGl2TraceEngine.parseHexRgba(band.color, band.alpha ?? 0.16);
          gl.uniform4f(this.locColor, rgba[0], rgba[1], rgba[2], rgba[3]);
          gl.bufferData(gl.ARRAY_BUFFER, band.verts, gl.STREAM_DRAW);
          gl.drawArrays(gl.TRIANGLE_STRIP, 0, band.verts.length >> 1);
        }
        gl.disable(gl.SCISSOR_TEST);
        ctx2d.drawImage(this.canvas, 0, 0, W, H);
        return true;
      }
      renderEyePersistenceTo2d(ctx2d, W, H, pad, pw, ph, minX, maxX, minY, maxY, traces) {
        if (!this.available || !this.gl || !traces || traces.length === 0) return false;
        const gl = this.gl;
        if (this.canvas.width !== W || this.canvas.height !== H) {
          this.canvas.width = W;
          this.canvas.height = H;
        }
        gl.viewport(0, 0, W, H);
        gl.disable(gl.SCISSOR_TEST);
        gl.clearColor(0, 0, 0, 0);
        gl.clear(gl.COLOR_BUFFER_BIT);
        gl.enable(gl.BLEND);
        // Additive phosphor persistence accumulation: overlapping eye crossings glow brighter like a DPO scope.
        gl.blendFunc(gl.SRC_ALPHA, gl.ONE);
        gl.enable(gl.SCISSOR_TEST);
        gl.scissor(Math.floor(pad.l), Math.floor(H - pad.t - ph), Math.ceil(pw), Math.ceil(ph));
        gl.useProgram(this.program);
        gl.uniform2f(this.locMin, minX, minY);
        gl.uniform2f(this.locMax, maxX, maxY);
        gl.uniform4f(this.locPlot, pad.l, pad.t, pw, ph);
        gl.uniform2f(this.locSize, W, H);
        gl.bindBuffer(gl.ARRAY_BUFFER, this.vbo);
        gl.enableVertexAttribArray(this.locPos);
        gl.vertexAttribPointer(this.locPos, 2, gl.FLOAT, false, 0, 0);

        const glowAlpha = Math.max(0.08, Math.min(0.32, 2.2 / Math.max(4, traces.length)));
        for (const tr of traces) {
          if (!tr.verts || tr.verts.length < 4) continue;
          gl.uniform4f(this.locColor, 0.22, 0.85, 0.98, glowAlpha);
          gl.bufferData(gl.ARRAY_BUFFER, tr.verts, gl.STREAM_DRAW);
          gl.drawArrays(gl.LINE_STRIP, 0, tr.verts.length >> 1);
        }
        gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
        gl.disable(gl.SCISSOR_TEST);
        ctx2d.drawImage(this.canvas, 0, 0, W, H);
        return true;
      }
    }
    const sharedGpuEngine = new WebGl2TraceEngine();

    class SpiceWaveViewer {
      constructor(cfg) {
        this.panesEl = document.getElementById(cfg.panesId);
        this.primaryCanvas = document.getElementById(cfg.primaryCanvasId);
        this.chipsEl = document.getElementById(cfg.chipsId);
        this.readoutEl = document.getElementById(cfg.readoutId);
        this.measEl = document.getElementById(cfg.measId);
        this.bodeEl = document.getElementById(cfg.bodeId);
        this.mathInput = document.getElementById(cfg.mathInputId);
        this.onProbedChange = cfg.onProbedChange || null;
        this.defaultHeight = cfg.height || 230;

        this.dataset = null;
        this.datasetId = null;
        this.axis = [];
        this.series = {};
        this.phaseDeg = {};
        this.complexRe = {};
        this.complexIm = {};
        this.bodeMetrics = {};
        this.mathExprs = new Set();
        this.activeSignals = new Set();
        this.logX = false;
        this.barMode = false;
        this.dbMode = false;
        this.showPhase = false;
        this.smithMode = false;
        this.gpuEnabled = sharedGpuEngine.available;
        this.fftMode = false;
        this.fftData = null;
        this.eyeMode = false;
        this.eyeData = null;
        this.eyePersistence = true;
        this.digitalMode = false;
        this.digitalData = null;
        this.timingData = null;
        this.pinnedRefDatasetId = null;
        this.diffData = null;
        this.liveStreamId = null;
        this.liveTimer = null;
        this.envelope = null;
        this.extraPanes = [];

        this.viewMinX = null;
        this.viewMaxX = null;
        this.fullMinX = null;
        this.fullMaxX = null;
        this.cursorAX = null;
        this.cursorBX = null;
        this.hoverX = null;
        this.dragState = null;
        this.paneMetas = new Map();
        this.sliceReqToken = 0;
        this.measReqToken = 0;

        this.bindCanvasEvents(this.primaryCanvas, 'main');
      }

      setDataset(data, opts = {}) {
        if (!opts.keepLive && this.liveTimer) this.stopLiveScope();
        this.dataset = data;
        this.datasetId = data?.dataset_id || null;
        this.axis = data?.axis || [];
        this.series = { ...(data?.series || {}) };
        this.phaseDeg = { ...(data?.phase_deg || {}) };
        this.complexRe = { ...(data?.complex_re || {}) };
        this.complexIm = { ...(data?.complex_im || {}) };
        this.bodeMetrics = data?.bode_metrics || {};
        this.logX = !!opts.logX;
        this.barMode = !!opts.barMode;
        if (typeof opts.dbMode === 'boolean') this.dbMode = opts.dbMode;
        this.showPhase = !!opts.autoPhase && !!data?.is_complex && Object.keys(this.phaseDeg).length > 0;
        this.smithMode = !!opts.smithMode && !!data?.is_complex && Object.keys(this.complexRe).length > 0;
        this.fftMode = false; this.fftData = null;
        this.eyeMode = false; this.eyeData = null;
        this.digitalMode = false; this.digitalData = null;
        this.timingData = null;
        this.diffData = null;
        this.envelope = opts.envelope || null;
        this.mathExprs.clear();
        this.extraPanes = [];
        this.cursorAX = null;
        this.cursorBX = null;
        this.hoverX = null;

        if (opts.activeSignals) {
          this.activeSignals = opts.activeSignals;
        } else {
          const keys = Object.keys(this.series);
          this.activeSignals = new Set(keys.includes('v(out)') ? ['v(out)'] : keys.slice(0, 2));
        }

        const xs = this.mappedAxis(this.axis);
        if (xs.length > 0) {
          this.fullMinX = Math.min(...xs);
          this.fullMaxX = Math.max(...xs);
          if (this.fullMaxX === this.fullMinX) { this.fullMinX -= 1; this.fullMaxX += 1; }
          this.viewMinX = this.fullMinX;
          this.viewMaxX = this.fullMaxX;
        } else {
          this.fullMinX = this.fullMaxX = this.viewMinX = this.viewMaxX = null;
        }

        this.rebuildPanesDom();
        this.renderAll();
        this.requestMeasurements();
      }

      mappedAxis(rawAxis) {
        return this.logX ? rawAxis.map(v => Math.log10(Math.max(v, 1e-30))) : rawAxis;
      }

      unmapX(mx) {
        return this.logX ? Math.pow(10.0, mx) : mx;
      }

      toggleGpu() {
        if (!sharedGpuEngine.available) {
          this.gpuEnabled = false;
          this.renderAll();
          return '2D (No WebGL2)';
        }
        this.gpuEnabled = !this.gpuEnabled;
        this.renderAll();
        return this.gpuEnabled ? 'WebGL2' : '2D';
      }

      toggleDb() {
        this.dbMode = !this.dbMode;
        this.renderAll();
        return this.dbMode;
      }

      togglePhase() {
        if (!this.dataset?.is_complex || Object.keys(this.phaseDeg).length === 0) return false;
        this.showPhase = !this.showPhase;
        this.rebuildPanesDom();
        this.renderAll();
        return this.showPhase;
      }

      toggleSmith() {
        if (!this.dataset?.is_complex || Object.keys(this.complexRe).length === 0) return false;
        this.smithMode = !this.smithMode;
        this.rebuildPanesDom();
        this.renderAll();
        return this.smithMode;
      }

      async toggleFft() {
        if (this.fftMode) {
          this.fftMode = false;
          this.rebuildPanesDom();
          this.renderAll();
          return false;
        }
        if (!this.datasetId) return false;
        const sig = [...this.activeSignals].find(s => this.series[s]) || Object.keys(this.series)[0];
        if (!sig) return false;
        try {
          const resp = await fetch('/api/waveform/fft', {
            method: 'POST', headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ datasetId: this.datasetId, signal: sig, window: 'hann' })
          });
          const data = await resp.json();
          if (!resp.ok) {
            if (this.readoutEl) this.readoutEl.textContent = `FFT error: ${data.error || resp.statusText}`;
            return false;
          }
          this.fftData = data;
          this.fftMode = true;
          this.rebuildPanesDom();
          this.renderAll();
          return true;
        } catch (err) {
          if (this.readoutEl) this.readoutEl.textContent = `FFT error: ${err.message}`;
          return false;
        }
      }

      async toggleEye() {
        if (this.eyeMode) {
          this.eyeMode = false;
          this.rebuildPanesDom();
          this.renderAll();
          return false;
        }
        if (!this.datasetId) return false;
        const sig = [...this.activeSignals].find(s => this.series[s]) || Object.keys(this.series)[0];
        if (!sig) return false;
        try {
          const resp = await fetch('/api/waveform/eye', {
            method: 'POST', headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ datasetId: this.datasetId, signal: sig, uiSpan: 2, samplesPerTrace: 128 })
          });
          const data = await resp.json();
          if (!resp.ok) {
            if (this.readoutEl) this.readoutEl.textContent = `Eye error: ${data.error || resp.statusText}`;
            return false;
          }
          this.eyeData = data;
          this.eyeMode = true;
          this.rebuildPanesDom();
          this.renderAll();
          return true;
        } catch (err) {
          if (this.readoutEl) this.readoutEl.textContent = `Eye error: ${err.message}`;
          return false;
        }
      }

      async toggleDigital() {
        if (this.digitalMode) {
          this.digitalMode = false;
          this.rebuildPanesDom();
          this.renderAll();
          return false;
        }
        if (!this.datasetId) return false;
        const sigs = [...this.activeSignals].filter(s => this.series[s]);
        try {
          const resp = await fetch('/api/waveform/digital', {
            method: 'POST', headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ datasetId: this.datasetId, signals: sigs.length ? sigs : null })
          });
          const data = await resp.json();
          if (!resp.ok) {
            if (this.readoutEl) this.readoutEl.textContent = `Logic error: ${data.error || resp.statusText}`;
            return false;
          }
          this.digitalData = data;
          this.digitalMode = true;
          this.rebuildPanesDom();
          this.renderAll();
          return true;
        } catch (err) {
          if (this.readoutEl) this.readoutEl.textContent = `Logic error: ${err.message}`;
          return false;
        }
      }

      async exportWaveform(format) {
        if (!this.datasetId) return;
        const resp = await fetch('/api/waveform/export', {
          method: 'POST', headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ datasetId: this.datasetId, format, includeDigital: true })
        });
        if (!resp.ok) return;
        const blob = await resp.blob();
        const url = URL.createObjectURL(blob);
        const a = document.createElement('a');
        a.href = url;
        const extMap = { hdf5: 'h5', h5: 'h5', arrow: 'arrow', fst: 'fst', vcd: 'vcd', csv: 'csv' };
        a.download = `spice_${this.datasetId}.${extMap[format] || format}`;
        a.click();
        setTimeout(() => URL.revokeObjectURL(url), 1000);
      }

      async sendToSurfer() {
        if (!this.datasetId) return;
        try {
          const resp = await fetch('/api/waveform/surfer-wcp', {
            method: 'POST', headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ datasetId: this.datasetId, command: 'load', host: '127.0.0.1', port: 54321 })
          });
          const data = await resp.json();
          if (this.readoutEl) {
            this.readoutEl.textContent = data.connected
              ? `Surfer WCP loaded ${data.fst_path} via ${data.host}:${data.port}`
              : `Exported FST to ${data.fst_path} (Surfer WCP offline at ${data.host}:${data.port} — open file in Surfer or start Surfer with WCP enabled)`;
          }
        } catch (err) {
          if (this.readoutEl) this.readoutEl.textContent = `Surfer WCP error: ${err.message}`;
        }
      }

      async computeTiming() {
        if (!this.datasetId) return false;
        const active = [...this.activeSignals].filter(s => this.series[s]);
        const sig = active[0] || Object.keys(this.series)[0];
        if (!sig) return false;
        const refSig = active.length >= 2 ? active[1] : null;
        try {
          const resp = await fetch('/api/waveform/timing', {
            method: 'POST', headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ datasetId: this.datasetId, signal: sig, referenceSignal: refSig, settlingBandPercent: 2.0 })
          });
          const data = await resp.json();
          if (!resp.ok) {
            if (this.readoutEl) this.readoutEl.textContent = `Timing error: ${data.error || resp.statusText}`;
            return false;
          }
          this.timingData = data;
          this.renderChipsAndBode();
          return true;
        } catch (err) {
          if (this.readoutEl) this.readoutEl.textContent = `Timing error: ${err.message}`;
          return false;
        }
      }

      pinReference() {
        if (!this.datasetId) return false;
        this.pinnedRefDatasetId = this.datasetId;
        if (this.readoutEl) {
          this.readoutEl.textContent = `Pinned Golden Reference: ${this.pinnedRefDatasetId} — run another simulation and click Diff to compare.`;
        }
        return true;
      }

      async toggleDiff() {
        if (this.diffData) {
          this.diffData = null;
          this.rebuildPanesDom();
          this.renderAll();
          return false;
        }
        if (!this.datasetId) return false;
        const refId = this.pinnedRefDatasetId || this.datasetId;
        const sig = [...this.activeSignals].find(s => this.series[s]) || Object.keys(this.series)[0];
        if (!sig) return false;
        try {
          const resp = await fetch('/api/waveform/diff', {
            method: 'POST', headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ referenceDatasetId: refId, currentDatasetId: this.datasetId, signal: sig, absTolerance: 1e-2, relTolerance: 0.02, maxPoints: 1024 })
          });
          const data = await resp.json();
          if (!resp.ok) {
            if (this.readoutEl) this.readoutEl.textContent = `Diff error: ${data.error || resp.statusText}`;
            return false;
          }
          this.diffData = data;
          this.rebuildPanesDom();
          this.renderAll();
          return true;
        } catch (err) {
          if (this.readoutEl) this.readoutEl.textContent = `Diff error: ${err.message}`;
          return false;
        }
      }

      async importWaveformFile(file) {
        if (!file) return false;
        const ext = (file.name.split('.').pop() || '').toLowerCase();
        const fmt = ['fst', 'vcd', 'csv', 'raw'].includes(ext) ? ext : 'csv';
        try {
          let payload = { format: fmt, name: file.name };
          if (fmt === 'fst') {
            const buf = await file.arrayBuffer();
            const bytes = new Uint8Array(buf);
            let bin = '';
            for (let i = 0; i < bytes.length; ++i) bin += String.fromCharCode(bytes[i]);
            payload.base64Bytes = btoa(bin);
          } else {
            payload.content = await file.text();
          }
          const resp = await fetch('/api/waveform/import', {
            method: 'POST', headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify(payload)
          });
          const data = await resp.json();
          if (!resp.ok) {
            if (this.readoutEl) this.readoutEl.textContent = `Import error: ${data.error || resp.statusText}`;
            return false;
          }
          this.setDataset(data, { logX: false, barMode: false, dbMode: false });
          if (this.readoutEl) {
            this.readoutEl.textContent = `Imported ${file.name} (${fmt.toUpperCase()}): ${Object.keys(data.series || {}).length} channels, ${data.sample_count} samples.`;
          }
          return true;
        } catch (err) {
          if (this.readoutEl) this.readoutEl.textContent = `Import error: ${err.message}`;
          return false;
        }
      }

      saveWorkspaceView() {
        const session = {
          version: 1,
          datasetId: this.datasetId,
          activeSignals: [...this.activeSignals],
          mathExpressions: [...this.mathExprs],
          logX: this.logX,
          dbMode: this.dbMode,
          showPhase: this.showPhase,
          smithMode: this.smithMode,
          viewMinX: this.viewMinX,
          viewMaxX: this.viewMaxX,
          cursorAX: this.cursorAX,
          cursorBX: this.cursorBX,
          pinnedReferenceDatasetId: this.pinnedRefDatasetId
        };
        downloadText(`waveform_${this.datasetId || 'session'}.spicewave.json`, JSON.stringify(session, null, 2), 'application/json;charset=utf-8');
      }

      async loadWorkspaceView(file) {
        if (!file) return;
        try {
          const s = JSON.parse(await file.text());
          if (Array.isArray(s.activeSignals)) this.activeSignals = new Set(s.activeSignals.filter(k => this.series[k]));
          if (typeof s.logX === 'boolean') this.logX = s.logX;
          if (typeof s.dbMode === 'boolean') this.dbMode = s.dbMode;
          if (typeof s.showPhase === 'boolean') this.showPhase = s.showPhase;
          if (typeof s.smithMode === 'boolean') this.smithMode = s.smithMode;
          if (s.viewMinX != null && s.viewMaxX != null) { this.viewMinX = s.viewMinX; this.viewMaxX = s.viewMaxX; }
          this.cursorAX = s.cursorAX ?? null;
          this.cursorBX = s.cursorBX ?? null;
          if (s.pinnedReferenceDatasetId) this.pinnedRefDatasetId = s.pinnedReferenceDatasetId;
          this.rebuildPanesDom();
          this.renderAll();
          if (this.readoutEl) this.readoutEl.textContent = `Restored workspace view from ${file.name}.`;
        } catch (err) {
          if (this.readoutEl) this.readoutEl.textContent = `Load view error: ${err.message}`;
        }
      }

      exportPng() {
        if (!this.primaryCanvas) return;
        const a = document.createElement('a');
        a.href = this.primaryCanvas.toDataURL('image/png');
        a.download = `spice_wave_${this.datasetId || 'plot'}.png`;
        a.click();
      }

      stopLiveScope() {
        if (this.liveTimer) { clearInterval(this.liveTimer); this.liveTimer = null; }
      }

      async toggleLiveScope() {
        if (this.liveTimer) {
          this.stopLiveScope();
          if (this.readoutEl) this.readoutEl.textContent = 'Live Scope paused.';
          return false;
        }
        try {
          const resp = await fetch('/api/waveform/stream/start', {
            method: 'POST', headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ name: 'live_rlc_scope', signals: ['v(in)', 'v(out)'], axisName: 'time', axisUnit: 's', demo: 'rlc' })
          });
          const started = await resp.json();
          if (!resp.ok || !started.stream_id) return false;
          this.liveStreamId = started.stream_id;
          let lastSeq = -1;
          const poll = async () => {
            if (!this.liveStreamId) return;
            try {
              const r = await fetch(`/api/waveform/stream/snapshot?id=${encodeURIComponent(this.liveStreamId)}`);
              if (!r.ok) return;
              const snap = await r.json();
              if (snap.sequence !== lastSeq && snap.axis?.length >= 2) {
                lastSeq = snap.sequence;
                this.setDataset({
                  dataset_id: snap.dataset_id,
                  axis_name: snap.axis_name,
                  axis_unit: snap.axis_unit,
                  is_complex: false,
                  sample_count: snap.total_samples,
                  decimated: snap.decimated,
                  axis: snap.axis,
                  series: snap.series
                }, { keepLive: true, logX: false, barMode: false, dbMode: false, activeSignals: new Set(Object.keys(snap.series || {})) });
                if (this.readoutEl) {
                  this.readoutEl.textContent = `LIVE SCOPE (${snap.stream_id}): seq=${snap.sequence} · ${snap.total_samples} samples ${snap.completed ? '· DONE' : '· STREAMING...'}`;
                }
              }
              if (snap.completed) this.stopLiveScope();
            } catch (_) { this.stopLiveScope(); }
          };
          this.liveTimer = setInterval(poll, 55);
          await poll();
          return true;
        } catch (err) {
          if (this.readoutEl) this.readoutEl.textContent = `Live Scope error: ${err.message}`;
          return false;
        }
      }

      addSplitPane() {
        const allKeys = Object.keys(this.series);
        const pick = allKeys.find(k => !this.activeSignals.has(k)) || allKeys[0];
        this.extraPanes.push({ id: 'pane_' + (this.extraPanes.length + 1), traces: new Set(pick ? [pick] : []) });
        this.rebuildPanesDom();
        this.renderAll();
      }

      fitZoom() {
        this.viewMinX = this.fullMinX;
        this.viewMaxX = this.fullMaxX;
        if (this.dataset?.decimated && this.datasetId) {
          this.fetchViewportSlice(null, null);
        } else {
          this.renderAll();
        }
      }

      clearCursors() {
        this.cursorAX = null;
        this.cursorBX = null;
        this.renderAll();
        this.requestMeasurements();
      }

      async addMathExpression(exprText) {
        const expr = (exprText || '').trim();
        if (!expr || !this.datasetId) return;
        try {
          const resp = await fetch('/api/waveform/math', {
            method: 'POST', headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({
              datasetId: this.datasetId,
              expression: expr,
              xMin: this.viewMinX !== null && this.viewMinX > this.fullMinX ? this.unmapX(this.viewMinX) : null,
              xMax: this.viewMaxX !== null && this.viewMaxX < this.fullMaxX ? this.unmapX(this.viewMaxX) : null,
              maxBuckets: 2048
            })
          });
          const data = await resp.json();
          if (!resp.ok) {
            if (this.readoutEl) this.readoutEl.textContent = `Math error: ${data.error || resp.statusText}`;
            return;
          }
          if (data.axis && data.axis.length === this.axis.length) {
            this.series[data.expression] = data.values;
          } else if (data.axis && data.values) {
            this.axis = data.axis;
            this.series[data.expression] = data.values;
          }
          this.mathExprs.add(data.expression);
          this.activeSignals.add(data.expression);
          if (this.mathInput) this.mathInput.value = '';
          this.renderAll();
          if (data.measurement) this.renderMeasurementStrip(data.measurement);
        } catch (err) {
          if (this.readoutEl) this.readoutEl.textContent = `Math error: ${err.message}`;
        }
      }

      async fetchViewportSlice(xMinRaw, xMaxRaw) {
        if (!this.datasetId) return;
        const token = ++this.sliceReqToken;
        try {
          const resp = await fetch('/api/waveform/slice', {
            method: 'POST', headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({
              datasetId: this.datasetId,
              xMin: xMinRaw,
              xMax: xMaxRaw,
              maxBuckets: 1024,
              signals: Object.keys(this.dataset.series || {}),
              expressions: [...this.mathExprs]
            })
          });
          if (!resp.ok || token !== this.sliceReqToken) return;
          const sl = await resp.json();
          this.axis = sl.axis || [];
          this.series = { ...(sl.series || {}) };
          if (sl.phase_deg) this.phaseDeg = { ...sl.phase_deg };
          if (sl.complex_re) this.complexRe = { ...sl.complex_re };
          if (sl.complex_im) this.complexIm = { ...sl.complex_im };
          this.renderAll();
        } catch (_) { /* keep existing slice */ }
      }

      async requestMeasurements() {
        if (!this.datasetId || !this.measEl) return;
        const target = [...this.activeSignals].find(s => this.series[s]);
        if (!target) { this.measEl.style.display = 'none'; return; }
        const token = ++this.measReqToken;
        try {
          const resp = await fetch('/api/waveform/measure', {
            method: 'POST', headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({
              datasetId: this.datasetId,
              signal: target,
              cursorAX: this.cursorAX !== null ? this.unmapX(this.cursorAX) : null,
              cursorBX: this.cursorBX !== null ? this.unmapX(this.cursorBX) : null
            })
          });
          if (!resp.ok || token !== this.measReqToken) return;
          const m = await resp.json();
          this.renderMeasurementStrip(m);
        } catch (_) { /* ignore transient network cancellation */ }
      }

      renderMeasurementStrip(m) {
        if (!this.measEl || !m) return;
        const unit = inferSignalUnit(m.expression, false, 'xy');
        const xUnit = this.dataset?.axis_unit || '';
        const cells = [
          `<span>Sig: <b>${m.expression}</b> (N=${m.sample_count})</span>`,
          `<span>Min: <b>${fmtSiAxis(m.min, unit)}</b></span>`,
          `<span>Max: <b>${fmtSiAxis(m.max, unit)}</b></span>`,
          `<span>PP: <b>${fmtSiAxis(m.peak_to_peak, unit)}</b></span>`,
          `<span>Avg: <b>${fmtSiAxis(m.mean, unit)}</b></span>`,
          `<span>RMS: <b>${fmtSiAxis(m.rms, unit)}</b></span>`,
          `<span>Std: <b>${fmtSiAxis(m.stddev, unit)}</b></span>`,
          `<span>∫dt: <b>${fmtSiAxis(m.integral, unit ? unit + '·' + xUnit : '')}</b></span>`
        ];
        if (m.cursor_a_x != null) cells.push(`<span style="color:#fbbf24">A: <b>${fmtSiAxis(m.cursor_a_x, xUnit)}</b>, ${fmtSiAxis(m.cursor_a_y, unit)}</span>`);
        if (m.cursor_b_x != null) cells.push(`<span style="color:#34d399">B: <b>${fmtSiAxis(m.cursor_b_x, xUnit)}</b>, ${fmtSiAxis(m.cursor_b_y, unit)}</span>`);
        if (m.delta_x != null) cells.push(`<span>ΔX: <b>${fmtSiAxis(m.delta_x, xUnit)}</b>${m.inverse_delta_x != null && xUnit === 's' ? ' (' + fmtSiAxis(m.inverse_delta_x, 'Hz') + ')' : ''}</span>`);
        if (m.delta_y != null) cells.push(`<span>ΔY: <b>${fmtSiAxis(m.delta_y, unit)}</b>${m.slope != null ? ' | dY/dX=' + fmtSiAxis(m.slope, '') : ''}</span>`);
        this.measEl.innerHTML = cells.map(c => `<div class="wv-meas-cell">${c}</div>`).join('');
        this.measEl.style.display = 'grid';
      }

      rebuildPanesDom() {
        if (!this.panesEl) return;
        // Remove all secondary panes while keeping primary canvas wrap intact
        while (this.panesEl.children.length > 1) {
          this.panesEl.removeChild(this.panesEl.lastChild);
        }
        const addCanvasPane = (id, label, heightPx, removable) => {
          const wrap = document.createElement('div');
          wrap.className = 'wv-pane-wrap';
          const hdr = document.createElement('div');
          hdr.className = 'wv-pane-hdr';
          const badge = document.createElement('span');
          badge.className = 'wv-pane-badge';
          badge.textContent = label;
          hdr.appendChild(badge);
          if (removable) {
            const xBtn = document.createElement('button');
            xBtn.className = 'icon-btn';
            xBtn.style.cssText = 'padding:1px 5px;font-size:10px';
            xBtn.textContent = '×';
            xBtn.onclick = () => {
              this.extraPanes = this.extraPanes.filter(p => p.id !== id);
              this.rebuildPanesDom();
              this.renderAll();
            };
            hdr.appendChild(xBtn);
          }
          const c = document.createElement('canvas');
          c.className = 'plot';
          c.dataset.paneId = id;
          c.style.height = heightPx + 'px';
          c.width = 700;
          c.height = heightPx;
          this.bindCanvasEvents(c, id);
          wrap.appendChild(hdr);
          wrap.appendChild(c);
          this.panesEl.appendChild(wrap);
        };

        if (this.showPhase && !this.smithMode) {
          addCanvasPane('phase', 'Bode Phase (°)', 145, false);
        }
        if (this.digitalMode && this.digitalData?.lanes?.length) {
          const h = Math.min(220, Math.max(76, 26 + this.digitalData.lanes.length * 30));
          addCanvasPane('digital', `Digital Logic Strip (${this.digitalData.lanes.length} lanes)`, h, false);
        }
        if (this.fftMode && this.fftData) {
          addCanvasPane('fft', `FFT Spectrum (${this.fftData.expression}, ${this.fftData.window}, N=${this.fftData.fft_size})`, 175, false);
        }
        if (this.eyeMode && this.eyeData) {
          addCanvasPane('eye', `Eye Diagram (${this.eyeData.expression}, UI=${fmtSiAxis(this.eyeData.unit_interval_s, 's')})`, 185, false);
        }
        if (this.diffData && this.diffData.axis?.length >= 2) {
          addCanvasPane('diff', `Golden Diff Δ (${this.diffData.expression}: ${this.diffData.passed ? 'PASS' : 'FAIL'})`, 145, false);
        }
        this.extraPanes.forEach((p, idx) => {
          addCanvasPane(p.id, `Pane ${idx + 2}: ${[...p.traces].join(', ') || 'empty'}`, 160, true);
        });
      }

      bindCanvasEvents(canvas, paneId) {
        if (canvas.dataset.wvBound) return;
        canvas.dataset.wvBound = '1';
        canvas.addEventListener('contextmenu', (e) => {
          e.preventDefault();
          const meta = this.paneMetas.get(paneId);
          if (!meta || meta.mode === 'smith' || meta.mode === 'fft' || meta.mode === 'eye') return;
          const mx = this.clientToMappedX(canvas, e.clientX, meta);
          if (mx !== null) {
            this.cursorBX = mx;
            this.renderAll();
            this.requestMeasurements();
          }
        });
        canvas.addEventListener('pointerdown', (e) => {
          if (e.button !== 0) return;
          const meta = this.paneMetas.get(paneId);
          if (!meta || meta.mode === 'smith' || meta.mode === 'fft' || meta.mode === 'eye') return;
          canvas.setPointerCapture(e.pointerId);
          const rect = canvas.getBoundingClientRect();
          const px = (e.clientX - rect.left) * (canvas.width / Math.max(1, rect.width));
          this.dragState = {
            paneId,
            startPx: px,
            curPx: px,
            panning: e.shiftKey,
            origMinX: this.viewMinX,
            origMaxX: this.viewMaxX,
            moved: false
          };
        });
        canvas.addEventListener('pointermove', (e) => {
          const meta = this.paneMetas.get(paneId);
          if (!meta) return;
          if (meta.mode === 'smith') {
            this.updateSmithHover(canvas, e, meta);
            return;
          }
          if (meta.mode === 'fft' || meta.mode === 'eye') return;
          const rect = canvas.getBoundingClientRect();
          const px = (e.clientX - rect.left) * (canvas.width / Math.max(1, rect.width));
          if (this.dragState) {
            if (Math.abs(px - this.dragState.startPx) > 4) this.dragState.moved = true;
            this.dragState.curPx = px;
            if (this.dragState.panning && this.dragState.origMinX !== null) {
              const span = this.dragState.origMaxX - this.dragState.origMinX;
              const dFrac = (px - this.dragState.startPx) / Math.max(1, meta.pw);
              this.viewMinX = this.dragState.origMinX - dFrac * span;
              this.viewMaxX = this.dragState.origMaxX - dFrac * span;
            }
            this.renderAll();
            return;
          }
          const mx = this.clientToMappedX(canvas, e.clientX, meta);
          this.hoverX = mx;
          this.renderAll();
          if (this.primaryCanvasId === 'schem-canvas' && typeof window.__scrubSchematicToWaveform === 'function') {
            window.__scrubSchematicToWaveform(this, this.unmapX(mx), false);
          }
        });
        canvas.addEventListener('pointerup', (e) => {
          if (!this.dragState) return;
          const st = this.dragState;
          this.dragState = null;
          const meta = this.paneMetas.get(paneId);
          if (!meta || meta.mode === 'smith' || meta.mode === 'fft' || meta.mode === 'eye') return;
          if (!st.moved) {
            const mx = this.clientToMappedX(canvas, e.clientX, meta);
            if (mx !== null) {
              if (e.altKey) this.cursorBX = mx; else this.cursorAX = mx;
              this.renderAll();
              this.requestMeasurements();
              if (!e.altKey && this.primaryCanvasId === 'schem-canvas' && typeof window.__scrubSchematicToWaveform === 'function') {
                window.__scrubSchematicToWaveform(this, this.unmapX(mx), true);
              }
            }
          } else if (!st.panning) {
            const p0 = Math.min(st.startPx, st.curPx);
            const p1 = Math.max(st.startPx, st.curPx);
            const x0 = meta.minX + Math.max(0, (p0 - meta.pad.l) / Math.max(1, meta.pw)) * (meta.maxX - meta.minX);
            const x1 = meta.minX + Math.min(1, (p1 - meta.pad.l) / Math.max(1, meta.pw)) * (meta.maxX - meta.minX);
            if (x1 > x0 + 1e-18) {
              this.viewMinX = x0;
              this.viewMaxX = x1;
              if (this.dataset?.decimated && this.datasetId) {
                this.fetchViewportSlice(this.unmapX(x0), this.unmapX(x1));
              } else {
                this.renderAll();
              }
            }
          } else if (this.dataset?.decimated && this.datasetId && this.viewMinX !== null) {
            this.fetchViewportSlice(this.unmapX(this.viewMinX), this.unmapX(this.viewMaxX));
          }
        });
        canvas.addEventListener('pointerleave', () => {
          if (!this.dragState) {
            this.hoverX = null;
            this.renderAll();
            if (this.primaryCanvasId === 'schem-canvas' && typeof window.__scrubSchematicToWaveform === 'function') {
              if (this.cursorAX !== null) window.__scrubSchematicToWaveform(this, this.unmapX(this.cursorAX), true);
              else window.__scrubSchematicToWaveform(this, null, false);
            }
          }
        });
        canvas.addEventListener('dblclick', () => this.fitZoom());
        canvas.addEventListener('wheel', (e) => {
          const meta = this.paneMetas.get(paneId);
          if (!meta || meta.mode === 'smith' || meta.mode === 'fft' || meta.mode === 'eye' || this.viewMinX === null) return;
          e.preventDefault();
          const mx = this.clientToMappedX(canvas, e.clientX, meta);
          if (mx === null) return;
          const factor = e.deltaY > 0 ? 1.25 : 0.8;
          const nMin = mx - (mx - this.viewMinX) * factor;
          const nMax = mx + (this.viewMaxX - mx) * factor;
          if (nMax - nMin >= (this.fullMaxX - this.fullMinX)) {
            this.fitZoom();
          } else {
            this.viewMinX = Math.max(this.fullMinX, nMin);
            this.viewMaxX = Math.min(this.fullMaxX, nMax);
            this.renderAll();
          }
        }, { passive: false });
      }

      clientToMappedX(canvas, clientX, meta) {
        const rect = canvas.getBoundingClientRect();
        const px = (clientX - rect.left) * (canvas.width / Math.max(1, rect.width));
        const frac = Math.min(1, Math.max(0, (px - meta.pad.l) / Math.max(1, meta.pw)));
        return meta.minX + frac * (meta.maxX - meta.minX);
      }

      updateSmithHover(canvas, e, meta) {
        const rect = canvas.getBoundingClientRect();
        const px = (e.clientX - rect.left) * (canvas.width / Math.max(1, rect.width));
        const py = (e.clientY - rect.top) * (canvas.height / Math.max(1, rect.height));
        const gRe = (px - meta.cx) / meta.R;
        const gIm = (meta.cy - py) / meta.R;
        const gMag = Math.hypot(gRe, gIm);
        if (gMag <= 1.05 && this.readoutEl) {
          const denom = (1 - gRe) * (1 - gRe) + gIm * gIm;
          const zRe = denom > 1e-12 ? (1 - gRe * gRe - gIm * gIm) / denom : 999;
          const zIm = denom > 1e-12 ? (2 * gIm) / denom : 0;
          const vswr = gMag < 0.999 ? (1 + gMag) / (1 - gMag) : Infinity;
          this.readoutEl.textContent = `Smith: |Γ|=${gMag.toFixed(3)} ∠${(Math.atan2(gIm, gRe) * 180 / Math.PI).toFixed(1)}° | VSWR=${Number.isFinite(vswr) ? vswr.toFixed(2) : '∞'} | z=(${zRe.toFixed(2)} ${zIm >= 0 ? '+' : '-'} j${Math.abs(zIm).toFixed(2)})`;
        }
      }

      renderChipsAndBode() {
        if (this.chipsEl) {
          this.chipsEl.innerHTML = '';
          const keys = Object.keys(this.series);
          keys.forEach((sig, idx) => {
            const b = document.createElement('button');
            const isMath = this.mathExprs.has(sig);
            b.className = 'chip' + (isMath ? ' math' : '') + (this.activeSignals.has(sig) ? ' on' : '');
            b.textContent = sig;
            if (this.activeSignals.has(sig)) {
              b.style.borderColor = COLORS[idx % COLORS.length];
            }
            b.onclick = (ev) => {
              if (ev.shiftKey && this.extraPanes.length > 0) {
                const p = this.extraPanes[this.extraPanes.length - 1];
                if (p.traces.has(sig)) p.traces.delete(sig); else p.traces.add(sig);
                this.rebuildPanesDom();
              } else {
                if (this.activeSignals.has(sig)) this.activeSignals.delete(sig); else this.activeSignals.add(sig);
                if (this.onProbedChange) this.onProbedChange();
              }
              this.renderAll();
              this.requestMeasurements();
            };
            this.chipsEl.appendChild(b);
          });
        }

        if (this.bodeEl) {
          this.bodeEl.innerHTML = '';
          const active = [...this.activeSignals];
          for (const sig of active) {
            const bm = this.bodeMetrics?.[sig];
            if (!bm) continue;
            const parts = [`${sig}: DC=${bm.dcGainDb.toFixed(1)} dB`];
            if (bm.cutoff3DbHz != null) parts.push(`f(-3dB)=${fmtSiAxis(bm.cutoff3DbHz, 'Hz')}`);
            if (bm.unityGainFreqHz != null) parts.push(`UGF=${fmtSiAxis(bm.unityGainFreqHz, 'Hz')}`);
            if (bm.phaseMarginDeg != null) parts.push(`PM=${bm.phaseMarginDeg.toFixed(1)}°`);
            if (bm.gainMarginDb != null) parts.push(`GM=${bm.gainMarginDb.toFixed(1)} dB`);
            const pill = document.createElement('span');
            pill.className = 'wv-bode-pill';
            pill.textContent = parts.join(' · ');
            this.bodeEl.appendChild(pill);
          }
          if (this.fftMode && this.fftData) {
            const f = this.fftData;
            const pill = document.createElement('span');
            pill.className = 'wv-bode-pill';
            pill.textContent = `FFT(${f.expression}): f0=${fmtSiAxis(f.fundamental_hz, 'Hz')} · Peak=${f.fundamental_db != null ? f.fundamental_db.toFixed(1) + ' dB' : '—'} · THD=${f.thd_percent != null ? f.thd_percent.toFixed(2) + '%' : '—'} (${f.thd_db != null ? f.thd_db.toFixed(1) + ' dB' : '—'}) · SNR=${f.snr_db != null ? f.snr_db.toFixed(1) + ' dB' : '—'} · SINAD=${f.sinad_db != null ? f.sinad_db.toFixed(1) + ' dB' : '—'} · SFDR=${f.sfdr_db != null ? f.sfdr_db.toFixed(1) + ' dB' : '—'} · ENOB=${f.enob_bits != null ? f.enob_bits.toFixed(2) + 'b' : '—'}`;
            this.bodeEl.appendChild(pill);
          }
          if (this.eyeMode && this.eyeData) {
            const e = this.eyeData;
            const pill = document.createElement('span');
            pill.className = 'wv-bode-pill';
            pill.textContent = `Eye(${e.expression}): Height=${fmtSiAxis(e.eye_height_v, 'V')} · Width=${fmtSiAxis(e.eye_width_s, 's')} · Jitter=${fmtSiAxis(e.jitter_pp_s, 's')} · Traces=${(e.traces || []).length}`;
            this.bodeEl.appendChild(pill);
          }
          if (this.timingData) {
            const t = this.timingData;
            const parts = [`.MEAS(${t.expression})`];
            if (t.rise_time_s != null) parts.push(`tr=${fmtSiAxis(t.rise_time_s, 's')}`);
            if (t.fall_time_s != null) parts.push(`tf=${fmtSiAxis(t.fall_time_s, 's')}`);
            if (t.slew_rise_v_per_s != null) parts.push(`SR+=${fmtSiAxis(t.slew_rise_v_per_s, 'V/s')}`);
            if (t.overshoot_percent != null) parts.push(`OS=${t.overshoot_percent.toFixed(1)}%`);
            if (t.settling_time_s != null) parts.push(`ts(${t.settling_band_percent}%)=${fmtSiAxis(t.settling_time_s, 's')}`);
            if (t.frequency_hz != null) parts.push(`f=${fmtSiAxis(t.frequency_hz, 'Hz')}`);
            if (t.duty_cycle_percent != null) parts.push(`Duty=${t.duty_cycle_percent.toFixed(1)}%`);
            if (t.propagation_delay_s != null) parts.push(`tpd=${fmtSiAxis(t.propagation_delay_s, 's')}`);
            const pill = document.createElement('span');
            pill.className = 'wv-bode-pill';
            pill.textContent = parts.join(' · ');
            this.bodeEl.appendChild(pill);
          }
          if (this.diffData) {
            const d = this.diffData;
            const pill = document.createElement('span');
            pill.className = 'wv-bode-pill';
            pill.style.borderColor = d.passed ? '#34d399' : '#f87171';
            pill.style.color = d.passed ? '#34d399' : '#f87171';
            pill.textContent = `Diff(${d.expression}): ${d.passed ? 'PASS' : 'FAIL'} · MaxErr=${fmtSiAxis(d.max_abs_error, 'V')} · RMS=${fmtSiAxis(d.rms_error, 'V')} · Fails=${d.failing_point_count}`;
            this.bodeEl.appendChild(pill);
          }
        }
      }

      renderAll() {
        this.renderChipsAndBode();
        if (this.smithMode) {
          const meta = this.drawSmithPane(this.primaryCanvas, this.activeSignals);
          this.paneMetas.set('main', meta);
        } else {
          const meta = this.drawXyPane(this.primaryCanvas, 'main', this.series, this.activeSignals, {
            dbMode: this.dbMode,
            barMode: this.barMode,
            mode: 'xy',
            envelope: this.envelope,
            diff: this.diffData
          });
          this.paneMetas.set('main', meta);
        }

        if (this.panesEl) {
          this.panesEl.querySelectorAll('canvas[data-pane-id]').forEach(c => {
            const pid = c.dataset.paneId;
            if (pid === 'phase') {
              const meta = this.drawXyPane(c, 'phase', this.phaseDeg, this.activeSignals, {
                dbMode: false,
                barMode: false,
                mode: 'phase'
              });
              this.paneMetas.set('phase', meta);
            } else if (pid === 'digital' && this.digitalData) {
              const meta = this.drawDigitalPane(c, this.digitalData);
              this.paneMetas.set('digital', meta);
            } else if (pid === 'fft' && this.fftData) {
              const meta = this.drawFftPane(c, this.fftData);
              this.paneMetas.set('fft', meta);
            } else if (pid === 'eye' && this.eyeData) {
              const meta = this.drawEyePane(c, this.eyeData);
              this.paneMetas.set('eye', meta);
            } else if (pid === 'diff' && this.diffData) {
              const savedAxis = this.axis;
              this.axis = this.diffData.axis || [];
              const meta = this.drawXyPane(c, 'diff', { ['Δ ' + this.diffData.expression]: this.diffData.delta_values || [] }, new Set(['Δ ' + this.diffData.expression]), {
                dbMode: false,
                barMode: false,
                mode: 'xy'
              });
              this.axis = savedAxis;
              this.paneMetas.set('diff', meta);
            } else {
              const ep = this.extraPanes.find(p => p.id === pid);
              if (ep) {
                const meta = this.drawXyPane(c, pid, this.series, ep.traces, {
                  dbMode: this.dbMode,
                  barMode: this.barMode,
                  mode: 'xy'
                });
                this.paneMetas.set(pid, meta);
              }
            }
          });
        }
        this.updateHoverReadout();
      }

      updateHoverReadout() {
        if (!this.readoutEl || this.smithMode) return;
        const xs = this.mappedAxis(this.axis);
        if (xs.length === 0) return;
        const targetMx = this.hoverX ?? this.cursorAX;
        const keys = [...this.activeSignals].filter(k => this.series[k]?.length);
        if (keys.length === 0) {
          this.readoutEl.textContent = 'Click any schematic wire or signal chip to plot waveform.';
          return;
        }
        const xUnit = this.dataset?.axis_unit || '';
        if (targetMx !== null) {
          const idx = this.nearestIndex(xs, targetMx);
          const xDisp = fmtSiAxis(this.axis[idx], xUnit);
          const vals = keys.map(k => {
            const raw = this.series[k][idx];
            const v = this.dbMode ? 20.0 * Math.log10(Math.max(Math.abs(raw), 1e-30)) : raw;
            const u = inferSignalUnit(k, this.dbMode, 'xy');
            const ph = this.showPhase && this.phaseDeg[k] ? ` ∠${this.phaseDeg[k][idx].toFixed(1)}°` : '';
            return `${k}=${fmtSiAxis(v, u)}${ph}`;
          }).join('  |  ');
          const decTag = this.dataset?.decimated ? ` [SIMD ${this.dataset.sample_count} pts]` : '';
          this.readoutEl.textContent = `X=${xDisp}  |  ${vals}${decTag}`;
        } else {
          const zoomPct = (this.fullMaxX > this.fullMinX && this.viewMaxX !== null)
            ? Math.round(((this.fullMaxX - this.fullMinX) / Math.max(1e-30, this.viewMaxX - this.viewMinX)) * 100)
            : 100;
          const decTag = this.dataset?.decimated ? ` · SIMD decimated (${this.dataset.sample_count} pts)` : '';
          this.readoutEl.textContent = `Zoom ${zoomPct}%${decTag} · Drag=Zoom · Wheel=Zoom · Shift+Drag=Pan · Click=A · Right-Click=B · DblClick=Fit`;
        }
      }

      nearestIndex(xs, targetMx) {
        let best = 0, bestD = Infinity;
        for (let i = 0; i < xs.length; ++i) {
          const d = Math.abs(xs[i] - targetMx);
          if (d < bestD) { bestD = d; best = i; }
        }
        return best;
      }

      drawSmithPane(canvas, activeKeys) {
        const ctx = canvas.getContext('2d');
        const W = canvas.width, H = canvas.height;
        ctx.clearRect(0, 0, W, H);
        ctx.fillStyle = '#080e1a';
        ctx.fillRect(0, 0, W, H);
        const cx = W * 0.5, cy = H * 0.5, R = Math.min(W, H) * 0.42;

        // Constant resistance circles: center = (r/(1+r), 0), radius = 1/(1+r)
        ctx.strokeStyle = '#1e293b'; ctx.lineWidth = 1;
        [0, 0.2, 0.5, 1.0, 2.0, 5.0].forEach(r => {
          const cr = R / (1 + r);
          const ccx = cx + (r / (1 + r)) * R;
          ctx.beginPath(); ctx.arc(ccx, cy, cr, 0, Math.PI * 2); ctx.stroke();
        });
        // Real axis
        ctx.beginPath(); ctx.moveTo(cx - R, cy); ctx.lineTo(cx + R, cy); ctx.stroke();

        // Constant reactance arcs clipped inside unit circle
        ctx.save();
        ctx.beginPath(); ctx.arc(cx, cy, R, 0, Math.PI * 2); ctx.clip();
        [0.2, 0.5, 1.0, 2.0, 5.0].forEach(x => {
          const xr = R / x;
          ctx.beginPath(); ctx.arc(cx + R, cy - xr, xr, 0, Math.PI * 2); ctx.stroke();
          ctx.beginPath(); ctx.arc(cx + R, cy + xr, xr, 0, Math.PI * 2); ctx.stroke();
        });
        ctx.restore();

        // Outer unit reflection boundary
        ctx.strokeStyle = '#475569'; ctx.lineWidth = 1.5;
        ctx.beginPath(); ctx.arc(cx, cy, R, 0, Math.PI * 2); ctx.stroke();

        ctx.fillStyle = '#64748b'; ctx.font = '10px monospace';
        ctx.fillText('0', cx - R - 10, cy + 3);
        ctx.fillText('1.0', cx - 6, cy + 12);
        ctx.fillText('∞', cx + R + 4, cy + 3);
        ctx.fillText('+j1', cx - 8, cy - R - 4);
        ctx.fillText('-j1', cx - 8, cy + R + 12);

        const keys = [...activeKeys].filter(k => this.complexRe[k]?.length && this.complexIm[k]?.length);
        keys.forEach((k, idx) => {
          const re = this.complexRe[k], im = this.complexIm[k];
          const col = COLORS[idx % COLORS.length];
          ctx.strokeStyle = col; ctx.fillStyle = col; ctx.lineWidth = 2;
          ctx.beginPath();
          for (let i = 0; i < re.length; ++i) {
            const px = cx + re[i] * R, py = cy - im[i] * R;
            if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
          }
          ctx.stroke();
          if (re.length > 0) {
            ctx.beginPath(); ctx.arc(cx + re[0] * R, cy - im[0] * R, 4, 0, Math.PI * 2); ctx.fill();
            ctx.fillText(`${k} (f0)`, cx + re[0] * R + 6, cy - im[0] * R - 4);
          }
        });
        return { mode: 'smith', cx, cy, R };
      }

      drawXyPane(canvas, paneId, dataMap, activeKeys, opts) {
        const ctx = canvas.getContext('2d');
        const W = canvas.width, H = canvas.height;
        ctx.clearRect(0, 0, W, H);
        ctx.fillStyle = '#080e1a';
        ctx.fillRect(0, 0, W, H);
        const pad = { l: 64, r: 16, t: 16, b: 28 };
        const pw = W - pad.l - pad.r, ph = H - pad.t - pad.b;

        const keys = [...activeKeys].filter(k => dataMap[k] && dataMap[k].length > 0);
        if (!this.axis || this.axis.length === 0 || keys.length === 0) {
          ctx.fillStyle = '#64748b'; ctx.font = '12px monospace';
          ctx.fillText('Click any net wire or signal chip to plot waveform.', pad.l + 12, H / 2);
          return null;
        }

        const xs = this.mappedAxis(this.axis);
        let minX = this.viewMinX ?? Math.min(...xs);
        let maxX = this.viewMaxX ?? Math.max(...xs);
        if (maxX === minX) { minX -= 1; maxX += 1; }

        const txVal = (y) => opts.dbMode ? 20.0 * Math.log10(Math.max(Math.abs(y), 1e-30)) : y;
        let minY = Infinity, maxY = -Infinity;
        for (const k of keys) {
          const arr = dataMap[k];
          for (let i = 0; i < arr.length; ++i) {
            if (xs[i] < minX - 1e-12 || xs[i] > maxX + 1e-12) continue;
            const y = txVal(arr[i]);
            if (Number.isFinite(y)) { minY = Math.min(minY, y); maxY = Math.max(maxY, y); }
          }
        }
        if (!Number.isFinite(minY)) {
          for (const k of keys) {
            for (const rawY of dataMap[k]) {
              const y = txVal(rawY);
              if (Number.isFinite(y)) { minY = Math.min(minY, y); maxY = Math.max(maxY, y); }
            }
          }
        }
        if (!Number.isFinite(minY)) return null;
        if (opts.barMode) minY = Math.min(0, minY);
        if (maxY === minY) { minY -= 0.5; maxY += 0.5; }
        const margin = (maxY - minY) * 0.08;
        minY -= margin; maxY += margin;

        const toX = x => pad.l + ((x - minX) / (maxX - minX)) * pw;
        const toY = y => pad.t + ph - ((y - minY) / (maxY - minY)) * ph;

        // Horizontal Y gridlines + SI engineering ticks (with smart Base+Offset on zoomed ripple)
        const yUnit = inferSignalUnit(keys[0], opts.dbMode, opts.mode);
        const ySpan = maxY - minY;
        const yMid = 0.5 * (maxY + minY);
        const useBaseOffset = !opts.dbMode && opts.mode !== 'phase' && Math.abs(yMid) > 1e-6 && (ySpan / Math.abs(yMid)) < 0.02;
        if (useBaseOffset) {
          ctx.fillStyle = '#38bdf8';
          ctx.font = 'bold 9.5px monospace';
          ctx.fillText(`Base ${yMid.toPrecision(6)}${yUnit}`, pad.l + 4, Math.max(10, pad.t - 3));
        }
        ctx.strokeStyle = '#172235'; ctx.lineWidth = 1;
        for (let g = 0; g <= 4; ++g) {
          const y = pad.t + (ph * g) / 4;
          ctx.beginPath(); ctx.moveTo(pad.l, y); ctx.lineTo(W - pad.r, y); ctx.stroke();
          const val = maxY - ((maxY - minY) * g) / 4;
          ctx.fillStyle = '#94a3b8'; ctx.font = '10px monospace';
          if (useBaseOffset) {
            const dv = val - yMid;
            const sign = dv > 1e-18 ? '+' : '';
            ctx.fillText(Math.abs(dv) < 1e-18 ? '0' : `${sign}${fmtSiAxis(dv, yUnit)}`, 4, y + 3.5);
          } else {
            ctx.fillText(fmtSiAxis(val, yUnit), 4, y + 3.5);
          }
        }

        // Vertical X gridlines (decade grid for logX, linear grid otherwise)
        const xUnit = this.dataset?.axis_unit || (this.logX ? 'Hz' : '');
        if (this.logX) {
          const decLo = Math.floor(minX), decHi = Math.ceil(maxX);
          for (let d = decLo; d <= decHi; ++d) {
            const x = toX(d);
            if (x >= pad.l - 1 && x <= W - pad.r + 1) {
              ctx.strokeStyle = '#1e293b'; ctx.lineWidth = 1;
              ctx.beginPath(); ctx.moveTo(x, pad.t); ctx.lineTo(x, pad.t + ph); ctx.stroke();
              ctx.fillStyle = '#94a3b8'; ctx.font = '10px monospace';
              ctx.fillText(fmtSiAxis(Math.pow(10, d), xUnit), Math.max(pad.l, Math.min(W - pad.r - 44, x - 14)), H - 8);
            }
            for (const sub of [2, 3, 5]) {
              const sx = toX(d + Math.log10(sub));
              if (sx > pad.l && sx < W - pad.r) {
                ctx.strokeStyle = 'rgba(30,41,59,0.45)';
                ctx.beginPath(); ctx.moveTo(sx, pad.t); ctx.lineTo(sx, pad.t + ph); ctx.stroke();
              }
            }
          }
        } else {
          for (let g = 0; g <= 4; ++g) {
            const gx = pad.l + (pw * g) / 4;
            ctx.strokeStyle = '#172235'; ctx.lineWidth = 1;
            ctx.beginPath(); ctx.moveTo(gx, pad.t); ctx.lineTo(gx, pad.t + ph); ctx.stroke();
            const xv = minX + ((maxX - minX) * g) / 4;
            ctx.fillStyle = '#94a3b8'; ctx.font = '10px monospace';
            const lbl = fmtSiAxis(xv, xUnit);
            ctx.fillText(lbl, Math.max(pad.l, Math.min(W - pad.r - 48, gx - 16)), H - 8);
          }
        }

        // Clip to plot interior and draw optional multi-run envelope bands + traces
        ctx.save();
        ctx.beginPath(); ctx.rect(pad.l, pad.t, pw, ph); ctx.clip();

        // Helper to build interleaved TRIANGLE_STRIP Float32Array for GPU band shader
        const buildBandVerts = (bxs, upper, lower) => {
          if (!bxs || !upper || !lower || bxs.length < 2) return null;
          const n = Math.min(bxs.length, upper.length, lower.length);
          const v = new Float32Array(n * 4);
          let k = 0;
          for (let i = 0; i < n; ++i) {
            if (!Number.isFinite(bxs[i]) || !Number.isFinite(upper[i]) || !Number.isFinite(lower[i])) continue;
            v[k++] = bxs[i]; v[k++] = upper[i];
            v[k++] = bxs[i]; v[k++] = lower[i];
          }
          return k >= 8 ? v.subarray(0, k) : null;
        };
        const drawBand2d = (bxs, upper, lower, fillStyle) => {
          if (!bxs || !upper || !lower || bxs.length < 2) return;
          ctx.fillStyle = fillStyle;
          ctx.beginPath();
          for (let i = 0; i < bxs.length; ++i) {
            const x = toX(bxs[i]), y = toY(upper[i]);
            if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
          }
          for (let i = bxs.length - 1; i >= 0; --i) {
            ctx.lineTo(toX(bxs[i]), toY(lower[i]));
          }
          ctx.closePath();
          ctx.fill();
        };

        // Optional multi-run / corner / .STEP envelope bands + Golden Reference tolerance mask (GPU TRIANGLE_STRIP)
        const gpuBands = [];
        const env = opts.envelope;
        const diff = opts.diff;
        if (env && env.axis && env.axis.length >= 2 && !opts.dbMode) {
          const exs = this.mappedAxis(env.axis);
          if (this.gpuEnabled && sharedGpuEngine.available) {
            const vMinMax = buildBandVerts(exs, env.max, env.min);
            const vSig = buildBandVerts(exs, env.plus3_sigma, env.minus3_sigma);
            if (vMinMax) gpuBands.push({ color: '#38bdf8', alpha: 0.16, verts: vMinMax });
            if (vSig) gpuBands.push({ color: '#818cf8', alpha: 0.16, verts: vSig });
          } else {
            drawBand2d(exs, env.max, env.min, 'rgba(56, 189, 248, 0.14)');
            drawBand2d(exs, env.plus3_sigma, env.minus3_sigma, 'rgba(129, 140, 248, 0.14)');
          }
        }
        if (diff && diff.axis && diff.axis.length >= 2 && !opts.dbMode) {
          const dxs = this.mappedAxis(diff.axis);
          const maskHex = diff.passed ? '#34d399' : '#f87171';
          if (this.gpuEnabled && sharedGpuEngine.available) {
            const vMask = buildBandVerts(dxs, diff.upper_mask, diff.lower_mask);
            if (vMask) gpuBands.push({ color: maskHex, alpha: 0.18, verts: vMask });
          } else {
            drawBand2d(dxs, diff.upper_mask, diff.lower_mask, diff.passed ? 'rgba(52, 211, 153, 0.16)' : 'rgba(248, 113, 113, 0.18)');
          }
        }
        if (gpuBands.length > 0) {
          sharedGpuEngine.renderBandsTo2d(ctx, W, H, pad, pw, ph, minX, maxX, minY, maxY, gpuBands);
        }
        if (env && env.axis && env.axis.length >= 2 && env.mean && !opts.dbMode) {
          const exs = this.mappedAxis(env.axis);
          ctx.strokeStyle = 'rgba(248, 250, 252, 0.72)';
          ctx.setLineDash([5, 3]); ctx.lineWidth = 1.4;
          ctx.beginPath();
          for (let i = 0; i < exs.length; ++i) {
            const x = toX(exs[i]), y = toY(env.mean[i]);
            if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
          }
          ctx.stroke();
          ctx.setLineDash([]);
        }
        if (diff && diff.axis && diff.axis.length >= 2 && diff.reference_values && !opts.dbMode) {
          const dxs = this.mappedAxis(diff.axis);
          ctx.strokeStyle = 'rgba(251, 191, 36, 0.85)';
          ctx.setLineDash([4, 3]); ctx.lineWidth = 1.5;
          ctx.beginPath();
          for (let i = 0; i < dxs.length; ++i) {
            const x = toX(dxs[i]), y = toY(diff.reference_values[i]);
            if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
          }
          ctx.stroke();
          ctx.setLineDash([]);
        }

        // Hardware GPU WebGL2 trace path (single shared offscreen context, automatic Canvas 2D fallback)
        let usedGpu = false;
        if (this.gpuEnabled && sharedGpuEngine.available && !opts.barMode) {
          const gpuTraces = [];
          keys.forEach((k, idx) => {
            const arr = dataMap[k];
            if (!arr || arr.length < 2) return;
            const col = COLORS[idx % COLORS.length];
            const verts = new Float32Array(arr.length * 2);
            let nPts = 0;
            for (let i = 0; i < arr.length; ++i) {
              const y = txVal(arr[i]);
              if (!Number.isFinite(y) || !Number.isFinite(xs[i])) continue;
              verts[nPts * 2] = xs[i];
              verts[nPts * 2 + 1] = y;
              nPts++;
            }
            if (nPts >= 2) gpuTraces.push({ color: col, alpha: 1.0, verts: verts.subarray(0, nPts * 2) });
          });
          if (gpuTraces.length > 0) {
            usedGpu = sharedGpuEngine.renderTracesTo2d(ctx, W, H, pad, pw, ph, minX, maxX, minY, maxY, gpuTraces);
          }
        }
        if (!usedGpu) {
          keys.forEach((k, idx) => {
            const col = COLORS[idx % COLORS.length];
            const arr = dataMap[k];
            ctx.strokeStyle = col; ctx.fillStyle = col; ctx.lineWidth = 1.9;
            if (opts.barMode || arr.length === 1) {
              for (let i = 0; i < arr.length; ++i) {
                const x = toX(xs[i]), y0 = toY(0), y1 = toY(txVal(arr[i]));
                ctx.fillRect(x - 5, Math.min(y0, y1), 10, Math.max(2, Math.abs(y1 - y0)));
              }
            } else {
              ctx.beginPath();
              let started = false;
              for (let i = 0; i < arr.length; ++i) {
                const y = txVal(arr[i]);
                if (!Number.isFinite(y)) { started = false; continue; }
                const x = toX(xs[i]), yy = toY(y);
                if (!started) { ctx.moveTo(x, yy); started = true; } else ctx.lineTo(x, yy);
              }
              ctx.stroke();
            }
          });
        }

        // Shade cursor [A, B] measurement window
        if (this.cursorAX !== null && this.cursorBX !== null) {
          const xa = toX(this.cursorAX), xb = toX(this.cursorBX);
          ctx.fillStyle = 'rgba(56, 189, 248, 0.09)';
          ctx.fillRect(Math.min(xa, xb), pad.t, Math.abs(xb - xa), ph);
        }

        // Draw Cursor A (amber), Cursor B (emerald), and hover crosshair
        const drawVLine = (mx, color, label, dash) => {
          if (mx === null || mx < minX || mx > maxX) return;
          const cx = toX(mx);
          ctx.strokeStyle = color; ctx.setLineDash(dash); ctx.lineWidth = 1.2;
          ctx.beginPath(); ctx.moveTo(cx, pad.t); ctx.lineTo(cx, pad.t + ph); ctx.stroke();
          ctx.setLineDash([]);
          if (label) {
            ctx.fillStyle = color; ctx.font = 'bold 10px monospace';
            ctx.fillText(label, cx + 3, pad.t + 11);
          }
          const idx = this.nearestIndex(xs, mx);
          keys.forEach((k, idxK) => {
            const y = txVal(dataMap[k][idx]);
            if (!Number.isFinite(y)) return;
            ctx.fillStyle = COLORS[idxK % COLORS.length];
            ctx.beginPath(); ctx.arc(cx, toY(y), 3.5, 0, Math.PI * 2); ctx.fill();
          });
        };
        drawVLine(this.cursorAX, '#fbbf24', 'A', [4, 3]);
        drawVLine(this.cursorBX, '#34d399', 'B', [4, 3]);
        if (this.hoverX !== null) drawVLine(this.hoverX, 'rgba(248,250,252,0.35)', '', [2, 3]);

        // Drag zoom selection box
        if (this.dragState && !this.dragState.panning && this.dragState.moved) {
          const x0 = Math.min(this.dragState.startPx, this.dragState.curPx);
          const x1 = Math.max(this.dragState.startPx, this.dragState.curPx);
          ctx.fillStyle = 'rgba(56, 189, 248, 0.18)';
          ctx.strokeStyle = '#38bdf8'; ctx.lineWidth = 1;
          ctx.fillRect(x0, pad.t, x1 - x0, ph);
          ctx.strokeRect(x0, pad.t, x1 - x0, ph);
        }
        ctx.restore();

        // Corner renderer telemetry pill
        ctx.fillStyle = usedGpu ? '#34d399' : '#64748b';
        ctx.font = '9.5px monospace';
        ctx.fillText(usedGpu ? 'GPU: WebGL2' : 'Canvas 2D', W - pad.r - 64, pad.t + 10);

        return { mode: opts.mode, xs, minX, maxX, pad, pw, ph };
      }

      drawFftPane(canvas, fft) {
        const ctx = canvas.getContext('2d');
        const W = canvas.width, H = canvas.height;
        ctx.clearRect(0, 0, W, H);
        ctx.fillStyle = '#080e1a';
        ctx.fillRect(0, 0, W, H);
        const pad = { l: 64, r: 16, t: 16, b: 28 };
        const pw = W - pad.l - pad.r, ph = H - pad.t - pad.b;

        const freqs = fft.frequencies_hz || [];
        const db = fft.magnitude_db || [];
        if (freqs.length < 2) return { mode: 'fft' };

        const minX = freqs[0], maxX = freqs[freqs.length - 1];
        let minY = Infinity, maxY = -Infinity;
        for (let i = 1; i < db.length; ++i) {
          if (Number.isFinite(db[i])) { minY = Math.min(minY, db[i]); maxY = Math.max(maxY, db[i]); }
        }
        if (!Number.isFinite(minY)) { minY = -120; maxY = 0; }
        minY = Math.max(minY - 6, maxY - 120);
        maxY = maxY + 6;
        const toX = x => pad.l + ((x - minX) / Math.max(1e-30, maxX - minX)) * pw;
        const toY = y => pad.t + ph - ((y - minY) / Math.max(1e-30, maxY - minY)) * ph;

        ctx.strokeStyle = '#172235'; ctx.lineWidth = 1;
        for (let g = 0; g <= 4; ++g) {
          const y = pad.t + (ph * g) / 4;
          ctx.beginPath(); ctx.moveTo(pad.l, y); ctx.lineTo(W - pad.r, y); ctx.stroke();
          ctx.fillStyle = '#94a3b8'; ctx.font = '10px monospace';
          ctx.fillText(`${(maxY - (maxY - minY) * g / 4).toFixed(0)} dB`, 4, y + 3.5);
          const gx = pad.l + (pw * g) / 4;
          ctx.beginPath(); ctx.moveTo(gx, pad.t); ctx.lineTo(gx, pad.t + ph); ctx.stroke();
          ctx.fillText(fmtSiAxis(minX + (maxX - minX) * g / 4, 'Hz'), Math.max(pad.l, Math.min(W - pad.r - 48, gx - 16)), H - 8);
        }

        ctx.save();
        ctx.beginPath(); ctx.rect(pad.l, pad.t, pw, ph); ctx.clip();
        let usedGpu = false;
        if (this.gpuEnabled && sharedGpuEngine.available) {
          const verts = new Float32Array(freqs.length * 2);
          let n = 0;
          for (let i = 0; i < freqs.length; ++i) {
            if (!Number.isFinite(db[i])) continue;
            verts[n * 2] = freqs[i];
            verts[n * 2 + 1] = Math.max(minY, db[i]);
            n++;
          }
          if (n >= 2) {
            usedGpu = sharedGpuEngine.renderTracesTo2d(ctx, W, H, pad, pw, ph, minX, maxX, minY, maxY, [
              { color: '#a78bfa', alpha: 1.0, verts: verts.subarray(0, n * 2) }
            ]);
          }
        }
        if (!usedGpu) {
          ctx.strokeStyle = '#a78bfa'; ctx.lineWidth = 1.6;
          ctx.beginPath();
          for (let i = 0; i < freqs.length; ++i) {
            const x = toX(freqs[i]), y = toY(Math.max(minY, db[i]));
            if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
          }
          ctx.stroke();
        }
        if (fft.fundamental_hz != null && fft.fundamental_db != null) {
          const fx = toX(fft.fundamental_hz), fy = toY(fft.fundamental_db);
          ctx.fillStyle = '#fbbf24';
          ctx.beginPath(); ctx.arc(fx, fy, 4, 0, Math.PI * 2); ctx.fill();
          ctx.font = 'bold 10px monospace';
          ctx.fillText(`f0=${fmtSiAxis(fft.fundamental_hz, 'Hz')} (${fft.fundamental_db.toFixed(1)} dB)`, Math.min(W - pad.r - 140, fx + 6), Math.max(pad.t + 12, fy - 4));
        }
        ctx.restore();
        return { mode: 'fft', minX, maxX, pad, pw, ph };
      }

      drawEyePane(canvas, eye) {
        const ctx = canvas.getContext('2d');
        const W = canvas.width, H = canvas.height;
        ctx.clearRect(0, 0, W, H);
        ctx.fillStyle = '#080e1a';
        ctx.fillRect(0, 0, W, H);
        const pad = { l: 64, r: 16, t: 16, b: 28 };
        const pw = W - pad.l - pad.r, ph = H - pad.t - pad.b;

        const axis = eye.phase_axis_s || [];
        const traces = eye.traces || [];
        if (axis.length < 2 || traces.length === 0) return { mode: 'eye' };

        const minX = axis[0], maxX = axis[axis.length - 1];
        let minY = Infinity, maxY = -Infinity;
        for (const tr of traces) {
          for (const v of tr) {
            if (Number.isFinite(v)) { minY = Math.min(minY, v); maxY = Math.max(maxY, v); }
          }
        }
        if (!Number.isFinite(minY)) return { mode: 'eye' };
        if (maxY === minY) { minY -= 0.5; maxY += 0.5; }
        const margin = (maxY - minY) * 0.1;
        minY -= margin; maxY += margin;
        const toX = x => pad.l + ((x - minX) / Math.max(1e-30, maxX - minX)) * pw;
        const toY = y => pad.t + ph - ((y - minY) / Math.max(1e-30, maxY - minY)) * ph;

        ctx.strokeStyle = '#172235'; ctx.lineWidth = 1;
        for (let g = 0; g <= 4; ++g) {
          const y = pad.t + (ph * g) / 4;
          ctx.beginPath(); ctx.moveTo(pad.l, y); ctx.lineTo(W - pad.r, y); ctx.stroke();
          ctx.fillStyle = '#94a3b8'; ctx.font = '10px monospace';
          ctx.fillText(fmtSiAxis(maxY - (maxY - minY) * g / 4, 'V'), 4, y + 3.5);
          const gx = pad.l + (pw * g) / 4;
          ctx.beginPath(); ctx.moveTo(gx, pad.t); ctx.lineTo(gx, pad.t + ph); ctx.stroke();
          ctx.fillText(fmtSiAxis(minX + (maxX - minX) * g / 4, 's'), Math.max(pad.l, Math.min(W - pad.r - 48, gx - 16)), H - 8);
        }

        ctx.save();
        ctx.beginPath(); ctx.rect(pad.l, pad.t, pw, ph); ctx.clip();
        let usedGpu = false;
        if (this.gpuEnabled && sharedGpuEngine.available) {
          const gpuTraces = traces.map(tr => {
            const verts = new Float32Array(axis.length * 2);
            for (let i = 0; i < axis.length; ++i) {
              verts[i * 2] = axis[i];
              verts[i * 2 + 1] = tr[i];
            }
            return { color: '#38bdf8', alpha: 0.45, verts };
          });
          usedGpu = this.eyePersistence
            ? sharedGpuEngine.renderEyePersistenceTo2d(ctx, W, H, pad, pw, ph, minX, maxX, minY, maxY, gpuTraces)
            : sharedGpuEngine.renderTracesTo2d(ctx, W, H, pad, pw, ph, minX, maxX, minY, maxY, gpuTraces);
        }
        if (!usedGpu) {
          ctx.strokeStyle = 'rgba(56, 189, 248, 0.45)'; ctx.lineWidth = 1.3;
          for (const tr of traces) {
            ctx.beginPath();
            for (let i = 0; i < axis.length; ++i) {
              const x = toX(axis[i]), y = toY(tr[i]);
              if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
            }
            ctx.stroke();
          }
        }
        if (eye.threshold_v != null) {
          const ty = toY(eye.threshold_v);
          ctx.strokeStyle = 'rgba(251, 191, 36, 0.65)';
          ctx.setLineDash([4, 3]); ctx.lineWidth = 1;
          ctx.beginPath(); ctx.moveTo(pad.l, ty); ctx.lineTo(W - pad.r, ty); ctx.stroke();
          ctx.setLineDash([]);
        }
        ctx.restore();
        ctx.fillStyle = usedGpu ? '#34d399' : '#64748b';
        ctx.font = '9.5px monospace';
        ctx.fillText(usedGpu ? 'GPU: WebGL2 Phosphor' : 'Canvas 2D', W - pad.r - 118, pad.t + 10);
        return { mode: 'eye', minX, maxX, pad, pw, ph };
      }

      drawDigitalPane(canvas, dig) {
        const ctx = canvas.getContext('2d');
        const W = canvas.width, H = canvas.height;
        ctx.clearRect(0, 0, W, H);
        ctx.fillStyle = '#080e1a';
        ctx.fillRect(0, 0, W, H);
        const pad = { l: 64, r: 16, t: 10, b: 18 };
        const pw = W - pad.l - pad.r, ph = H - pad.t - pad.b;

        const lanes = dig.lanes || [];
        const minX = this.viewMinX ?? (this.logX ? Math.log10(Math.max(dig.x_min || 1e-30, 1e-30)) : (dig.x_min || 0));
        const maxX = this.viewMaxX ?? (this.logX ? Math.log10(Math.max(dig.x_max || 1, 1e-30)) : (dig.x_max || 1));
        const mapT = t => this.logX ? Math.log10(Math.max(t, 1e-30)) : t;
        const toX = mx => pad.l + ((mx - minX) / Math.max(1e-30, maxX - minX)) * pw;
        const laneH = ph / Math.max(1, lanes.length);

        ctx.save();
        lanes.forEach((lane, idx) => {
          const yTop = pad.t + idx * laneH + 4;
          const yBot = pad.t + (idx + 1) * laneH - 4;
          const yMid = 0.5 * (yTop + yBot);

          ctx.fillStyle = '#94a3b8'; ctx.font = '9.5px monospace';
          ctx.fillText(lane.signal.slice(0, 9), 4, yMid + 3);

          ctx.save();
          ctx.beginPath(); ctx.rect(pad.l, yTop - 1, pw, (yBot - yTop) + 2); ctx.clip();
          const trs = lane.transitions || [];
          for (let i = 0; i < trs.length; ++i) {
            const x0 = toX(mapT(trs[i].time));
            const x1 = (i + 1 < trs.length) ? toX(mapT(trs[i + 1].time)) : (W - pad.r);
            const st = trs[i].state;
            if (st === '1') {
              ctx.fillStyle = 'rgba(52, 211, 153, 0.16)';
              ctx.fillRect(x0, yTop, Math.max(1, x1 - x0), yBot - yTop);
              ctx.strokeStyle = '#34d399'; ctx.lineWidth = 1.8;
              ctx.beginPath(); ctx.moveTo(x0, yTop); ctx.lineTo(x1, yTop); ctx.stroke();
            } else if (st === '0') {
              ctx.strokeStyle = '#38bdf8'; ctx.lineWidth = 1.6;
              ctx.beginPath(); ctx.moveTo(x0, yBot); ctx.lineTo(x1, yBot); ctx.stroke();
            } else {
              ctx.fillStyle = 'rgba(251, 191, 36, 0.22)';
              ctx.fillRect(x0, yTop, Math.max(1, x1 - x0), yBot - yTop);
              ctx.strokeStyle = '#fbbf24'; ctx.lineWidth = 1.2;
              ctx.beginPath(); ctx.moveTo(x0, yMid); ctx.lineTo(x1, yMid); ctx.stroke();
            }
            if (i > 0) {
              ctx.strokeStyle = '#94a3b8'; ctx.lineWidth = 1.2;
              ctx.beginPath(); ctx.moveTo(x0, yTop); ctx.lineTo(x0, yBot); ctx.stroke();
            }
          }
          ctx.restore();
          ctx.fillStyle = '#64748b'; ctx.font = '9px monospace';
          ctx.fillText(`E=${lane.edge_count} D=${Math.round((lane.duty_cycle || 0) * 100)}%`, W - pad.r - 68, yMid + 3);
        });

        // Synchronized A/B cursors across digital strip
        const drawSyncCur = (mx, color) => {
          if (mx === null || mx < minX || mx > maxX) return;
          const cx = toX(mx);
          ctx.strokeStyle = color; ctx.setLineDash([4, 3]); ctx.lineWidth = 1.1;
          ctx.beginPath(); ctx.moveTo(cx, pad.t); ctx.lineTo(cx, pad.t + ph); ctx.stroke();
          ctx.setLineDash([]);
        };
        drawSyncCur(this.cursorAX, '#fbbf24');
        drawSyncCur(this.cursorBX, '#34d399');
        if (this.hoverX !== null) drawSyncCur(this.hoverX, 'rgba(248,250,252,0.35)');
        ctx.restore();

        return { mode: 'digital', minX, maxX, pad, pw, ph };
      }
    }

    // Backwards-compatible standalone plotter (used by Campaign Trajectory & Envelope tab)
    function drawPlot(canvas, axis, seriesMap, activeKeys, logX = false, barMode = false, dbMode = false, envelope = null) {
      const tmp = new SpiceWaveViewer({
        panesId: null, primaryCanvasId: canvas.id, chipsId: null, readoutId: null, measId: null, bodeId: null, mathInputId: null
      });
      tmp.axis = axis || [];
      tmp.series = seriesMap || {};
      tmp.logX = logX;
      tmp.barMode = barMode;
      tmp.dbMode = dbMode;
      tmp.envelope = envelope || null;
      return tmp.drawXyPane(canvas, 'tmp', seriesMap || {}, activeKeys || new Set(), { dbMode, barMode, mode: 'xy', envelope });
    }

    function renderOpTables(data) {
      const vBody = document.querySelector('#op-v-table tbody');
      const iBody = document.querySelector('#op-i-table tbody');
      vBody.innerHTML = ''; iBody.innerHTML = '';
      for (const [net, val] of Object.entries(data.op_voltages || {})) {
        const tr = document.createElement('tr');
        tr.innerHTML = `<td>v(${net})</td><td class="ok">${fmtEng(val, 'V')}</td>`;
        vBody.appendChild(tr);
      }
      for (const [inst, val] of Object.entries(data.op_currents || {})) {
        const tr = document.createElement('tr');
        const arrow = Math.abs(val) < 1e-12 ? '•' : (val >= 0 ? '→' : '←');
        tr.innerHTML = `<td>i(${inst})</td><td class="amber">${arrow} ${fmtEng(Math.abs(val), 'A')}</td>`;
        iBody.appendChild(tr);
      }
    }

    const schemWaveViewer = new SpiceWaveViewer({
      panesId: 'schem-panes',
      primaryCanvasId: 'schem-canvas',
      chipsId: 'schem-signals',
      readoutId: 'schem-readout',
      measId: 'schem-meas-strip',
      bodeId: 'schem-bode-strip',
      mathInputId: 'schem-math-input',
      onProbedChange: () => {
        const host = document.getElementById('svg-host');
        host.querySelectorAll('.spice-net').forEach(el => {
          const sig = el.getAttribute('data-signal');
          el.classList.toggle('probed', !!sig && schemProbed.has(sig));
        });
      }
    });

    const deckWaveViewer = new SpiceWaveViewer({
      panesId: 'deck-panes',
      primaryCanvasId: 'deck-canvas',
      chipsId: 'deck-signals',
      readoutId: 'deck-readout',
      measId: 'deck-meas-strip',
      bodeId: 'deck-bode-strip',
      mathInputId: 'deck-math-input',
      height: 310
    });

    function renderSchemPlot() {
      if (!lastSchemResult) return;
      const host = document.getElementById('svg-host');
      host.querySelectorAll('.spice-net').forEach(el => {
        const sig = el.getAttribute('data-signal');
        el.classList.toggle('probed', !!sig && schemProbed.has(sig));
      });
      const series = lastSchemResult.series || {};
      const keys = Object.keys(series);
      if (keys.length > 0 && ![...schemProbed].some(k => series[k])) {
        schemProbed = new Set([keys.includes('v(out)') ? 'v(out)' : keys[0]]);
      }
      const schemMode = document.getElementById('schem-analysis').value;
      const isAc = schemMode === 'ac' || schemMode === 'pz' || schemMode === 'stb';
      const isLogFreq = isAc || schemMode === 'noise';
      if (typeof liveCtrl !== 'undefined' && liveCtrl.mcData) {
        const canvas = document.getElementById('schem-canvas');
        if (canvas && typeof drawMonteCarloHistogram === 'function') {
          drawMonteCarloHistogram(canvas, liveCtrl.mcData);
          return;
        }
      }
      if (schemMode === 'pz' && lastSchemResult.pz_result && !lastSchemResult.pz_result.error) {
        const canvas = document.getElementById('schem-canvas');
        if (canvas && typeof drawPoleZeroMap === 'function') {
          drawPoleZeroMap(canvas, lastSchemResult.pz_result);
          return;
        }
      }
      if (typeof liveCtrl !== 'undefined' && liveCtrl.paramSweep) {
        const canvas = document.getElementById('schem-canvas');
        if (canvas && typeof drawParamSweepOverlay === 'function') {
          drawParamSweepOverlay(canvas, liveCtrl.paramSweep);
          return;
        }
      }
      if (typeof liveCtrl !== 'undefined' && liveCtrl.xyMode && !lastSchemResult.is_complex) {
        const vKeys = keys.filter((k) => k.toLowerCase().startsWith('v('));
        const xyKeys = vKeys.length >= 2 ? vKeys : keys;
        if (xyKeys.length >= 2) {
          populateXySelectors(xyKeys);
          const canvas = document.getElementById('schem-canvas');
          if (canvas) {
            const xk = liveCtrl.xyX || xyKeys[0];
            const yk = liveCtrl.xyY || xyKeys[1];
            drawXyPhasePortrait(canvas, series[xk] || [], series[yk] || [], xk, yk, null, null);
          }
          return;
        }
      }
      if (schemWaveViewer.dataset !== lastSchemResult) {
        schemWaveViewer.setDataset(lastSchemResult, {
          logX: isLogFreq,
          barMode: false,
          dbMode: isAc && bodeDb,
          autoPhase: isAc,
          activeSignals: schemProbed
        });
      } else {
        schemWaveViewer.activeSignals = schemProbed;
        schemWaveViewer.dbMode = isAc && bodeDb;
        schemWaveViewer.renderAll();
        schemWaveViewer.requestMeasurements();
      }
      if (schemMode === 'noise' && typeof drawNoiseHudOverlay === 'function') {
        drawNoiseHudOverlay(document.getElementById('schem-canvas'), lastSchemResult);
      }
    }

    const initGpuLabel = (btnId, viewer) => {
      const el = document.getElementById(btnId);
      if (el) el.textContent = 'GPU: ' + (viewer.gpuEnabled ? 'WebGL2' : '2D');
    };
    initGpuLabel('btn-schem-gpu', schemWaveViewer);
    initGpuLabel('btn-deck-gpu', deckWaveViewer);

    document.getElementById('btn-schem-gpu').addEventListener('click', (e) => {
      e.target.textContent = 'GPU: ' + schemWaveViewer.toggleGpu();
    });
    document.getElementById('btn-bode-toggle').addEventListener('click', (e) => {
      bodeDb = !bodeDb;
      e.target.textContent = 'dB: ' + (bodeDb ? 'On' : 'Off');
      schemWaveViewer.dbMode = bodeDb;
      schemWaveViewer.renderAll();
    });
    document.getElementById('btn-schem-phase').addEventListener('click', () => schemWaveViewer.togglePhase());
    document.getElementById('btn-schem-fft').addEventListener('click', () => schemWaveViewer.toggleFft());
    document.getElementById('btn-schem-eye').addEventListener('click', () => schemWaveViewer.toggleEye());
    document.getElementById('btn-schem-logic').addEventListener('click', () => schemWaveViewer.toggleDigital());
    document.getElementById('btn-schem-timing').addEventListener('click', () => schemWaveViewer.computeTiming());
    document.getElementById('btn-schem-pin').addEventListener('click', () => schemWaveViewer.pinReference());
    document.getElementById('btn-schem-diff').addEventListener('click', () => schemWaveViewer.toggleDiff());
    document.getElementById('btn-schem-live').addEventListener('click', () => schemWaveViewer.toggleLiveScope());
    document.getElementById('btn-schem-add-pane').addEventListener('click', () => schemWaveViewer.addSplitPane());
    document.getElementById('btn-schem-fit').addEventListener('click', () => schemWaveViewer.fitZoom());
    document.getElementById('btn-schem-clr-cur').addEventListener('click', () => schemWaveViewer.clearCursors());
    document.getElementById('btn-schem-import').addEventListener('click', () => document.getElementById('file-schem-import').click());
    document.getElementById('file-schem-import').addEventListener('change', (e) => { if (e.target.files?.[0]) schemWaveViewer.importWaveformFile(e.target.files[0]); e.target.value = ''; });
    document.getElementById('btn-schem-save-view').addEventListener('click', () => schemWaveViewer.saveWorkspaceView());
    document.getElementById('btn-schem-load-view').addEventListener('click', () => document.getElementById('file-schem-view').click());
    document.getElementById('file-schem-view').addEventListener('change', (e) => { if (e.target.files?.[0]) schemWaveViewer.loadWorkspaceView(e.target.files[0]); e.target.value = ''; });
    document.getElementById('btn-schem-png').addEventListener('click', () => schemWaveViewer.exportPng());
    document.getElementById('btn-schem-fst').addEventListener('click', () => schemWaveViewer.exportWaveform('fst'));
    document.getElementById('btn-schem-vcd').addEventListener('click', () => schemWaveViewer.exportWaveform('vcd'));
    document.getElementById('btn-schem-h5')?.addEventListener('click', () => schemWaveViewer.exportWaveform('hdf5'));
    document.getElementById('btn-schem-arrow')?.addEventListener('click', () => schemWaveViewer.exportWaveform('arrow'));
    document.getElementById('btn-schem-math').addEventListener('click', () => schemWaveViewer.addMathExpression(document.getElementById('schem-math-input').value));
    document.getElementById('schem-math-input').addEventListener('keydown', (e) => { if (e.key === 'Enter') schemWaveViewer.addMathExpression(e.target.value); });

    document.getElementById('btn-deck-gpu').addEventListener('click', (e) => {
      e.target.textContent = 'GPU: ' + deckWaveViewer.toggleGpu();
    });
    document.getElementById('btn-deck-db').addEventListener('click', (e) => {
      const on = deckWaveViewer.toggleDb();
      e.target.textContent = 'dB: ' + (on ? 'On' : 'Off');
    });
    document.getElementById('btn-deck-phase').addEventListener('click', () => deckWaveViewer.togglePhase());
    document.getElementById('btn-deck-smith').addEventListener('click', () => deckWaveViewer.toggleSmith());
    document.getElementById('btn-deck-fft').addEventListener('click', () => deckWaveViewer.toggleFft());
    document.getElementById('btn-deck-eye').addEventListener('click', () => deckWaveViewer.toggleEye());
    document.getElementById('btn-deck-logic').addEventListener('click', () => deckWaveViewer.toggleDigital());
    document.getElementById('btn-deck-timing').addEventListener('click', () => deckWaveViewer.computeTiming());
    document.getElementById('btn-deck-pin').addEventListener('click', () => deckWaveViewer.pinReference());
    document.getElementById('btn-deck-diff').addEventListener('click', () => deckWaveViewer.toggleDiff());
    document.getElementById('btn-deck-live').addEventListener('click', () => deckWaveViewer.toggleLiveScope());
    document.getElementById('btn-deck-add-pane').addEventListener('click', () => deckWaveViewer.addSplitPane());
    document.getElementById('btn-deck-fit').addEventListener('click', () => deckWaveViewer.fitZoom());
    document.getElementById('btn-deck-clr-cur').addEventListener('click', () => deckWaveViewer.clearCursors());
    document.getElementById('btn-deck-import').addEventListener('click', () => document.getElementById('file-deck-import').click());
    document.getElementById('file-deck-import').addEventListener('change', (e) => { if (e.target.files?.[0]) deckWaveViewer.importWaveformFile(e.target.files[0]); e.target.value = ''; });
    document.getElementById('btn-deck-save-view').addEventListener('click', () => deckWaveViewer.saveWorkspaceView());
    document.getElementById('btn-deck-load-view').addEventListener('click', () => document.getElementById('file-deck-view').click());
    document.getElementById('file-deck-view').addEventListener('change', (e) => { if (e.target.files?.[0]) deckWaveViewer.loadWorkspaceView(e.target.files[0]); e.target.value = ''; });
    document.getElementById('btn-deck-png').addEventListener('click', () => deckWaveViewer.exportPng());
    document.getElementById('btn-deck-fst').addEventListener('click', () => deckWaveViewer.exportWaveform('fst'));
    document.getElementById('btn-deck-vcd').addEventListener('click', () => deckWaveViewer.exportWaveform('vcd'));
    document.getElementById('btn-deck-h5')?.addEventListener('click', () => deckWaveViewer.exportWaveform('hdf5'));
    document.getElementById('btn-deck-arrow')?.addEventListener('click', () => deckWaveViewer.exportWaveform('arrow'));
    document.getElementById('btn-deck-surfer').addEventListener('click', () => deckWaveViewer.sendToSurfer());
    document.getElementById('btn-deck-math').addEventListener('click', () => deckWaveViewer.addMathExpression(document.getElementById('deck-math-input').value));
    document.getElementById('deck-math-input').addEventListener('keydown', (e) => { if (e.key === 'Enter') deckWaveViewer.addMathExpression(e.target.value); });
    document.getElementById('btn-csv-wave').addEventListener('click', () => {
      if (!lastSchemResult?.axis?.length) return;
      const cols = Object.keys(lastSchemResult.series || {});
      const rows = ['axis,' + cols.join(',')];
      lastSchemResult.axis.forEach((x, i) => rows.push([x, ...cols.map(c => lastSchemResult.series[c][i])].join(',')));
      downloadText(`${currentSchem.name}_waveforms.csv`, rows.join('\n'), 'text/csv;charset=utf-8');
    });

    // ---- MULTI-FORMAT EXPORT PREVIEW & DOWNLOAD ----
    let lastExport = null;
    async function refreshExportPreview() {
      const format = document.getElementById('export-format').value;
      const analysis = document.getElementById('schem-analysis').value;
      const resp = await fetch('/api/schematic/export', {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          document: currentSchem, format, analysis,
          gridSize: gridPitch(), showGrid: gridStyle() !== 'off', gridStyle: gridStyle(),
          includeOp: document.getElementById('chk-op').checked,
          activeSheetId: activeSheet().sheetId
        })
      });
      if (!resp.ok) {
        const err = await resp.json();
        document.getElementById('schem-spice').value = `Export unavailable: ${err.error || 'ERC failed'}`;
        return;
      }
      lastExport = await resp.json();
      document.getElementById('schem-spice').value = lastExport.content || '';
      document.getElementById('export-meta').textContent = `File: ${lastExport.filename} (${(lastExport.content || '').length} chars)`;
    }
    document.getElementById('export-format').addEventListener('change', refreshExportPreview);
    document.getElementById('btn-export-copy').addEventListener('click', () => {
      navigator.clipboard?.writeText(document.getElementById('schem-spice').value || '');
    });
    document.getElementById('btn-export-download').addEventListener('click', async () => {
      await refreshExportPreview();
      if (lastExport?.content) downloadText(lastExport.filename, lastExport.content, lastExport.content_type);
    });

    // ---- LIVE SCHEMATIC SIMULATION ----
    async function runSchematicSim() {
      const analysis = document.getElementById('schem-analysis').value;
      const curSheet = activeSheet();
      const resp = await fetch('/api/schematic/simulate', {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          document: currentSchem,
          analysis,
          gridSize: gridPitch(),
          showGrid: gridStyle() !== 'off',
          gridStyle: gridStyle(),
          showOp: document.getElementById('chk-op').checked,
          colorWiresByVoltage: document.getElementById('chk-live-look')?.checked ?? true,
          activeSheetId: curSheet.sheetId
        })
      });
      const data = await resp.json();
      document.getElementById('svg-host').innerHTML = data.svg || '';
      const ercEl = document.getElementById('erc-status');
      renderSheetBar();
      renderNavigator(data.diagnostics || []);
      if (!data.erc_ok) {
        ercEl.className = 'err';
        ercEl.textContent = `ERC Failed (${(data.diagnostics || []).length} issue(s)) — check Navigator & ERC tab.`;
        bindSvgInteractions();
        return;
      }
      ercEl.className = data.status === 'Succeeded' ? 'ok' : 'err';
      const sheetCount = allSheets().length;
      const sheetNote = sheetCount > 1 ? ` | Sheet '${curSheet.title || curSheet.sheetId}' (${sheetCount} sheets)` : '';
      let extraMetrics = '';
      if (data.pz_result && !data.pz_result.error) {
        const np = (data.pz_result.poles || []).length;
        const nz = (data.pz_result.zeros || []).length;
        const p0 = (data.pz_result.poles || [])[0];
        const p0Str = p0 ? ` f0=${fmtSi(p0.freq_hz || 0, 'Hz')}` : '';
        extraMetrics = ` | PZ(${data.pz_result.out_node || 'out'}): ${np} pole(s), ${nz} zero(s)${p0Str} [${data.pz_result.stable ? 'LHP STABLE' : 'RHP UNSTABLE'}]`;
      } else if (data.stability_summary) {
        const s = data.stability_summary;
        const pm = s.phase_margin_deg != null ? `PM=${Number(s.phase_margin_deg).toFixed(1)}°` : 'PM=n/a';
        const gm = s.gain_margin_db != null ? ` GM=${Number(s.gain_margin_db).toFixed(1)}dB` : '';
        const bw = s.cutoff_3db_hz != null ? ` BW=${fmtSi(s.cutoff_3db_hz, 'Hz')}` : '';
        extraMetrics = ` | STB(${s.signal}): ${pm}${gm}${bw} [${s.stable ? 'STABLE' : 'UNSTABLE'}]`;
      }
      ercEl.textContent = `ERC PASS | ${data.status} (${analysis.toUpperCase()}) | Samples=${(data.axis || []).length}${sheetNote}${extraMetrics} | Live V/I & Wire Color active`;
      lastSchemResult = data;
      bindSvgInteractions();
      if (typeof applySchematicStaticOverlay === 'function') applySchematicStaticOverlay(data);
      renderOpTables(data);
      renderSchemPlot();
      refreshExportPreview();
    }

    // ---- COMPONENT & MODEL LIBRARY STUDIO ----
    function renderLibraryStudio() {
      const q = (document.getElementById('lib-search').value || '').trim().toLowerCase();
      const host = document.getElementById('lib-cards');
      host.innerHTML = '';
      libraryEntries.filter(item => {
        const p = item.part;
        return !q || p.name.toLowerCase().includes(q) || p.category.toLowerCase().includes(q) || (p.attachedModel?.modelName || '').toLowerCase().includes(q);
      }).forEach(item => {
        const p = item.part;
        const card = document.createElement('div');
        card.className = 'lib-card' + (p.isBuiltIn ? '' : ' user-owned');
        card.innerHTML = `
          <div class="lib-card-head">
            ${item.preview_svg}
            <div>
              <div style="font-weight:700;font-size:12.5px">${p.name}</div>
              <div style="font-size:10.5px;color:var(--muted)">${p.category} · ${p.isBuiltIn ? 'Foundation' : 'User Custom'}</div>
              <div style="font-size:10.5px;font-family:var(--mono);color:var(--accent)">${p.attachedModel?.modelName || p.baseDeviceKindId} (${(p.pins||[]).map(x=>x.name).join(',')})</div>
            </div>
          </div>
          <div style="font-size:11px;color:var(--dim)">${p.description || ''}</div>
          <div style="display:flex;gap:5px;flex-wrap:wrap;margin-top:auto">
            <button class="icon-btn primary btn-place" style="padding:3px 8px;font-size:11px">Place</button>
            <button class="icon-btn btn-edit" style="padding:3px 8px;font-size:11px">${p.isBuiltIn ? 'Clone' : 'Edit'}</button>
            ${p.isBuiltIn ? '' : '<button class="icon-btn danger btn-del" style="padding:3px 8px;font-size:11px">Delete</button>'}
          </div>
        `;
        card.querySelector('.btn-place').onclick = () => placeLibraryPart(p);
        card.querySelector('.btn-edit').onclick = () => loadPartIntoEditor(p, p.isBuiltIn);
        const delBtn = card.querySelector('.btn-del');
        if (delBtn) {
          delBtn.onclick = async () => {
            await fetch('/api/library/' + encodeURIComponent(p.id), { method: 'DELETE' });
            await loadLibrary();
          };
        }
        host.appendChild(card);
      });
    }
    document.getElementById('lib-search').addEventListener('input', renderLibraryStudio);

    // ---- INTERACTIVE VECTOR SYMBOL DRAWING CANVAS ----
    const SYM_GRID = 10;
    let symPrimitives = [];
    let symTool = 'line'; // 'line' | 'rect' | 'circle' | 'polygon' | 'text' | 'pin' | 'select'
    let symColor = '#38bdf8';
    let symDrag = null;
    let symPolyPts = [];
    let symDraggingPinIdx = -1;

    function parseEditorPins() {
      return document.getElementById('lib-pins').value.split('\n').map(l => l.trim()).filter(Boolean).map(l => {
        const [name, x, y, role] = l.split(',').map(s => s.trim());
        return { name: name || 'p', localX: Number(x) || 0, localY: Number(y) || 0, role: role || 'passive' };
      });
    }
    function writeEditorPins(pins) {
      document.getElementById('lib-pins').value = pins.map(p => `${p.name},${p.localX},${p.localY},${p.role || 'passive'}`).join('\n');
    }

    const SYM_STARTERS = {
      ic: () => [
        { kind: 'rect', x1: -28, y1: -20, x2: 28, y2: 20, stroke: '#38bdf8', fill: '#172554', strokeWidth: 2 },
        { kind: 'text', x1: 0, y1: 4, text: 'IC', stroke: '#bfdbfe', strokeWidth: 1.5 }
      ],
      opamp: () => [
        { kind: 'polygon', points: '-24,-22 -24,22 26,0', stroke: '#38bdf8', fill: '#1e293b', strokeWidth: 2 },
        { kind: 'line', x1: -40, y1: -10, x2: -24, y2: -10, stroke: '#e2e8f0', strokeWidth: 2 },
        { kind: 'line', x1: -40, y1: 10, x2: -24, y2: 10, stroke: '#e2e8f0', strokeWidth: 2 },
        { kind: 'line', x1: 26, y1: 0, x2: 40, y2: 0, stroke: '#e2e8f0', strokeWidth: 2 },
        { kind: 'text', x1: -16, y1: -6, text: '+', stroke: '#e2e8f0', strokeWidth: 1.5 },
        { kind: 'text', x1: -16, y1: 13, text: '-', stroke: '#e2e8f0', strokeWidth: 1.5 }
      ],
      diode: () => [
        { kind: 'line', x1: -40, y1: 0, x2: -10, y2: 0, stroke: '#e2e8f0', strokeWidth: 2 },
        { kind: 'polygon', points: '-10,-12 -10,12 12,0', stroke: '#f43f5e', fill: '#1e293b', strokeWidth: 2 },
        { kind: 'line', x1: 12, y1: -12, x2: 12, y2: 12, stroke: '#f43f5e', strokeWidth: 2.5 },
        { kind: 'line', x1: 12, y1: 0, x2: 40, y2: 0, stroke: '#e2e8f0', strokeWidth: 2 },
        { kind: 'line', x1: 4, y1: -18, x2: 14, y2: -26, stroke: '#f59e0b', strokeWidth: 1.6 },
        { kind: 'line', x1: 12, y1: -16, x2: 22, y2: -24, stroke: '#f59e0b', strokeWidth: 1.6 }
      ],
      pi: () => [
        { kind: 'rect', x1: -28, y1: -18, x2: 28, y2: 18, stroke: '#10b981', fill: '#064e3b', strokeWidth: 2 },
        { kind: 'line', x1: -40, y1: 0, x2: -28, y2: 0, stroke: '#e2e8f0', strokeWidth: 2 },
        { kind: 'line', x1: 28, y1: 0, x2: 40, y2: 0, stroke: '#e2e8f0', strokeWidth: 2 },
        { kind: 'line', x1: 0, y1: 18, x2: 0, y2: 20, stroke: '#e2e8f0', strokeWidth: 2 },
        { kind: 'text', x1: 0, y1: 4, text: 'PI', stroke: '#a7f3d0', strokeWidth: 1.5 }
      ],
      xfmr: () => [
        { kind: 'polygon', points: '-20,-18 -20,18 22,0', stroke: '#a855f7', fill: '#1e1b4b', strokeWidth: 2 },
        { kind: 'circle', x1: 26, y1: 0, radius: 4, stroke: '#a855f7', fill: '#080e1a', strokeWidth: 2 },
        { kind: 'line', x1: -40, y1: 0, x2: -20, y2: 0, stroke: '#e2e8f0', strokeWidth: 2 },
        { kind: 'line', x1: 30, y1: 0, x2: 40, y2: 0, stroke: '#e2e8f0', strokeWidth: 2 }
      ]
    };

    function escapeHtmlAttr(s) {
      return String(s || '').replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;').replace(/"/g, '&quot;');
    }

    function renderSymbolCanvas(previewMarkup = '') {
      const svg = document.getElementById('sym-canvas');
      if (!svg) return;
      const pins = parseEditorPins();
      let body = `
        <defs>
          <pattern id="sym-grid-10" width="10" height="10" patternUnits="userSpaceOnUse">
            <path d="M 10 0 L 0 0 0 10" fill="none" stroke="#152033" stroke-width="0.6" />
          </pattern>
        </defs>
        <rect x="-60" y="-40" width="120" height="80" fill="url(#sym-grid-10)" />
        <line x1="-60" y1="0" x2="60" y2="0" stroke="#1e293b" stroke-width="0.8" stroke-dasharray="2 2" />
        <line x1="0" y1="-40" x2="0" y2="40" stroke="#1e293b" stroke-width="0.8" stroke-dasharray="2 2" />
      `;
      symPrimitives.forEach((p, idx) => {
        const stroke = escapeHtmlAttr(p.stroke || '#e2e8f0');
        const fill = escapeHtmlAttr(p.fill || 'none');
        const sw = p.strokeWidth || 2;
        if (p.kind === 'line') {
          body += `<line data-prim="${idx}" x1="${p.x1}" y1="${p.y1}" x2="${p.x2}" y2="${p.y2}" stroke="${stroke}" stroke-width="${sw}" stroke-linecap="round" />`;
        } else if (p.kind === 'rect') {
          const rx = Math.min(p.x1, p.x2), ry = Math.min(p.y1, p.y2);
          body += `<rect data-prim="${idx}" x="${rx}" y="${ry}" width="${Math.abs(p.x2 - p.x1)}" height="${Math.abs(p.y2 - p.y1)}" rx="2" fill="${fill}" stroke="${stroke}" stroke-width="${sw}" />`;
        } else if (p.kind === 'circle') {
          body += `<circle data-prim="${idx}" cx="${p.x1}" cy="${p.y1}" r="${p.radius || 8}" fill="${fill}" stroke="${stroke}" stroke-width="${sw}" />`;
        } else if (p.kind === 'polyline') {
          body += `<polyline data-prim="${idx}" points="${escapeHtmlAttr(p.points)}" fill="none" stroke="${stroke}" stroke-width="${sw}" stroke-linejoin="round" />`;
        } else if (p.kind === 'polygon') {
          body += `<polygon data-prim="${idx}" points="${escapeHtmlAttr(p.points)}" fill="${fill}" stroke="${stroke}" stroke-width="${sw}" stroke-linejoin="round" />`;
        } else if (p.kind === 'text') {
          body += `<text data-prim="${idx}" x="${p.x1}" y="${p.y1}" text-anchor="middle" fill="${stroke}" font-family="monospace" font-size="9" font-weight="bold">${escapeHtmlAttr(p.text)}</text>`;
        }
      });
      if (symPolyPts.length > 0) {
        body += `<polyline points="${symPolyPts.map(pt => `${pt.x},${pt.y}`).join(' ')}" fill="none" stroke="#f59e0b" stroke-width="1.5" stroke-dasharray="3 2" />`;
      }
      if (previewMarkup) body += previewMarkup;
      pins.forEach((pin, idx) => {
        body += `<g class="sym-pin-node" data-pin-idx="${idx}" transform="translate(${pin.localX},${pin.localY})">
          <circle cx="0" cy="0" r="3.4" fill="#0f172a" stroke="#38bdf8" stroke-width="1.5" />
          <text x="0" y="-6" text-anchor="middle" fill="#7dd3fc" font-family="monospace" font-size="6.5">${escapeHtmlAttr(pin.name)}</text>
        </g>`;
      });
      svg.innerHTML = body;
      document.getElementById('sym-counts').textContent = `${symPrimitives.length} shape(s) · ${pins.length} pin(s)`;
    }

    function symSvgCoords(e) {
      const svg = document.getElementById('sym-canvas');
      const pt = svgPoint(svg, e.clientX, e.clientY);
      return {
        x: Math.max(-55, Math.min(55, Math.round(pt.x / SYM_GRID) * SYM_GRID)),
        y: Math.max(-35, Math.min(35, Math.round(pt.y / SYM_GRID) * SYM_GRID))
      };
    }

    function setSymTool(tool) {
      symTool = tool;
      symPolyPts = [];
      document.querySelectorAll('[data-sym-tool]').forEach(b => b.classList.toggle('mode-on', b.dataset.symTool === tool));
      const hints = {
        line: 'LINE: Drag on 10px grid to draw a vector line segment.',
        rect: 'RECT: Drag on 10px grid to draw a box/body.',
        circle: 'CIRCLE: Drag from center outward to set radius.',
        polygon: 'POLY: Click vertices, then double-click to close polygon.',
        text: 'TEXT: Click anywhere to place a monospace symbol label.',
        pin: 'PIN: Click grid point to add a new ordered netlist pin.',
        select: 'MOVE PIN: Drag any blue pin circle to reposition it on the 10px grid.'
      };
      document.getElementById('sym-status').textContent = hints[tool] || '';
      renderSymbolCanvas();
    }
    document.querySelectorAll('[data-sym-tool]').forEach(b => b.addEventListener('click', () => setSymTool(b.dataset.symTool)));
    document.querySelectorAll('[data-sym-color]').forEach(b => b.addEventListener('click', () => {
      symColor = b.dataset.symColor;
      document.querySelectorAll('[data-sym-color]').forEach(s => s.classList.toggle('active', s === b));
    }));
    document.getElementById('sym-undo').addEventListener('click', () => {
      if (symPolyPts.length > 0) symPolyPts.pop();
      else symPrimitives.pop();
      renderSymbolCanvas();
    });
    document.getElementById('sym-clear').addEventListener('click', () => {
      symPrimitives = [];
      symPolyPts = [];
      renderSymbolCanvas();
    });
    document.querySelectorAll('[data-sym-starter]').forEach(b => b.addEventListener('click', () => {
      symPrimitives = SYM_STARTERS[b.dataset.symStarter]();
      document.getElementById('lib-sym').value = 'custom';
      renderSymbolCanvas();
    }));
    document.getElementById('lib-pins').addEventListener('input', () => renderSymbolCanvas());

    const symSvgEl = document.getElementById('sym-canvas');
    symSvgEl.addEventListener('pointerdown', (e) => {
      const pt = symSvgCoords(e);
      const fillVal = document.getElementById('sym-fill-chk').checked ? '#172554' : 'none';
      if (symTool === 'select') {
        const pinNode = e.target.closest('.sym-pin-node');
        if (pinNode) {
          symDraggingPinIdx = Number(pinNode.dataset.pinIdx);
          symSvgEl.setPointerCapture(e.pointerId);
        }
        return;
      }
      if (symTool === 'pin') {
        const pins = parseEditorPins();
        const name = prompt('New pin name (appended in netlist order):', 'p' + (pins.length + 1));
        if (!name) return;
        pins.push({ name: name.trim(), localX: pt.x, localY: pt.y, role: 'passive' });
        writeEditorPins(pins);
        renderSymbolCanvas();
        return;
      }
      if (symTool === 'text') {
        const txt = prompt('Symbol text label (e.g. +, -, CLK, OUT):', '+');
        if (!txt) return;
        symPrimitives.push({ kind: 'text', x1: pt.x, y1: pt.y, text: txt.trim(), stroke: symColor, strokeWidth: 1.5 });
        document.getElementById('lib-sym').value = 'custom';
        renderSymbolCanvas();
        return;
      }
      if (symTool === 'polygon') {
        symPolyPts.push(pt);
        renderSymbolCanvas();
        return;
      }
      symDrag = { x1: pt.x, y1: pt.y, x2: pt.x, y2: pt.y, fill: fillVal };
      symSvgEl.setPointerCapture(e.pointerId);
    });

    symSvgEl.addEventListener('pointermove', (e) => {
      const pt = symSvgCoords(e);
      if (symDraggingPinIdx >= 0) {
        const pins = parseEditorPins();
        if (pins[symDraggingPinIdx]) {
          pins[symDraggingPinIdx].localX = pt.x;
          pins[symDraggingPinIdx].localY = pt.y;
          writeEditorPins(pins);
          renderSymbolCanvas();
        }
        return;
      }
      if (!symDrag) return;
      symDrag.x2 = pt.x; symDrag.y2 = pt.y;
      let prev = '';
      if (symTool === 'line') {
        prev = `<line x1="${symDrag.x1}" y1="${symDrag.y1}" x2="${pt.x}" y2="${pt.y}" stroke="${symColor}" stroke-width="2" stroke-dasharray="3 2" />`;
      } else if (symTool === 'rect') {
        prev = `<rect x="${Math.min(symDrag.x1, pt.x)}" y="${Math.min(symDrag.y1, pt.y)}" width="${Math.abs(pt.x - symDrag.x1)}" height="${Math.abs(pt.y - symDrag.y1)}" fill="${symDrag.fill}" stroke="${symColor}" stroke-width="2" stroke-dasharray="3 2" />`;
      } else if (symTool === 'circle') {
        const r = Math.max(4, Math.round(Math.hypot(pt.x - symDrag.x1, pt.y - symDrag.y1)));
        prev = `<circle cx="${symDrag.x1}" cy="${symDrag.y1}" r="${r}" fill="${symDrag.fill}" stroke="${symColor}" stroke-width="2" stroke-dasharray="3 2" />`;
      }
      renderSymbolCanvas(prev);
    });

    symSvgEl.addEventListener('pointerup', (e) => {
      if (symDraggingPinIdx >= 0) {
        symDraggingPinIdx = -1;
        try { symSvgEl.releasePointerCapture(e.pointerId); } catch {}
        return;
      }
      if (!symDrag) return;
      const d = symDrag; symDrag = null;
      try { symSvgEl.releasePointerCapture(e.pointerId); } catch {}
      if (symTool === 'line' && (d.x1 !== d.x2 || d.y1 !== d.y2)) {
        symPrimitives.push({ kind: 'line', x1: d.x1, y1: d.y1, x2: d.x2, y2: d.y2, stroke: symColor, strokeWidth: 2 });
      } else if (symTool === 'rect' && (d.x1 !== d.x2 || d.y1 !== d.y2)) {
        symPrimitives.push({ kind: 'rect', x1: d.x1, y1: d.y1, x2: d.x2, y2: d.y2, stroke: symColor, fill: d.fill, strokeWidth: 2 });
      } else if (symTool === 'circle') {
        const r = Math.max(4, Math.round(Math.hypot(d.x2 - d.x1, d.y2 - d.y1)));
        symPrimitives.push({ kind: 'circle', x1: d.x1, y1: d.y1, radius: r, stroke: symColor, fill: d.fill, strokeWidth: 2 });
      }
      if (symPrimitives.length > 0) document.getElementById('lib-sym').value = 'custom';
      renderSymbolCanvas();
    });

    symSvgEl.addEventListener('dblclick', () => {
      if (symTool === 'polygon' && symPolyPts.length >= 3) {
        const fillVal = document.getElementById('sym-fill-chk').checked ? '#172554' : 'none';
        symPrimitives.push({
          kind: 'polygon',
          points: symPolyPts.map(p => `${p.x},${p.y}`).join(' '),
          stroke: symColor, fill: fillVal, strokeWidth: 2
        });
        symPolyPts = [];
        document.getElementById('lib-sym').value = 'custom';
        renderSymbolCanvas();
      }
    });

    function loadPartIntoEditor(p, asClone = false) {
      document.getElementById('lib-id').value = asClone ? 'user.' + p.id.replace(/^foundation\./, '') + '_custom' : p.id;
      document.getElementById('lib-name').value = asClone ? p.name + ' (Custom)' : p.name;
      document.getElementById('lib-cat').value = asClone ? 'Custom Library' : p.category;
      document.getElementById('lib-kind').value = p.baseDeviceKindId;
      document.getElementById('lib-sym').value = p.symbolPrimitives?.length ? 'custom' : (p.symbolStyle || 'ic_box');
      document.getElementById('lib-mkind').value = p.attachedModel?.kind || 'spiceModelCard';
      document.getElementById('lib-mname').value = p.attachedModel?.modelName || '';
      document.getElementById('lib-desc').value = p.description || '';
      document.getElementById('lib-pins').value = (p.pins || []).map(x => `${x.name},${x.localX},${x.localY},${x.role || 'passive'}`).join('\n');
      document.getElementById('lib-params').value = Object.entries(p.defaultParameters || {}).map(([k, v]) => `${k}=${v}`).join('\n');
      document.getElementById('lib-model-text').value = p.attachedModel?.spiceText || '';
      symPrimitives = structuredClone(p.symbolPrimitives || []);
      renderSymbolCanvas();
    }

    const LIB_TEMPLATES = {
      diode: {
        id: 'user.diode.led_red', name: 'Red LED (1.8V)', cat: 'Custom Diodes', kind: 'spice.diode', sym: 'custom', mkind: 'spiceModelCard', mname: 'LED_RED',
        desc: 'Custom GaAsP red LED with custom vector symbol & .MODEL card.',
        pins: 'p,-40,0,anode\nn,40,0,cathode', params: 'is_amps=1e-20\nn_emission=1.85',
        model: '.MODEL LED_RED D(IS=1e-20 N=1.85 RS=4.0 CJO=15p)', starter: 'diode'
      },
      mosfet: {
        id: 'user.mos.nch_lv', name: 'Low-Vt BSIM4 NMOS', cat: 'Custom Transistors', kind: 'spice.mosfet', sym: 'nmos', mkind: 'spiceModelCard', mname: 'NCH_LV',
        desc: 'Custom low-Vt BSIM4 (LEVEL=54) N-channel MOSFET.',
        pins: 'd,20,-20,drain\ng,-40,0,gate\ns,20,20,source\nb,40,0,bulk', params: 'w_m=2e-6\nl_m=65e-9\nlevel=54\nvth0_volts=0.22',
        model: '.MODEL NCH_LV NMOS(LEVEL=54 VTH0=0.22 TOXE=2.0n U0=460 VSAT=1.2e5)', starter: null
      },
      subckt: {
        id: 'user.subckt.pi_attenuator', name: '6dB Pi Attenuator', cat: 'Custom Subcircuits', kind: 'spice.subckt', sym: 'custom', mkind: 'subcircuit', mname: 'PI_ATTEN_6DB',
        desc: '50-Ohm 6 dB resistive Pi attenuator macro (.SUBCKT).',
        pins: 'in,-40,0,input\nout,40,0,output\ngnd,0,20,ground', params: '',
        model: '.SUBCKT PI_ATTEN_6DB in out gnd\n  Rsh1 in gnd 150.5\n  Rser in out 37.35\n  Rsh2 out gnd 150.5\n.ENDS PI_ATTEN_6DB', starter: 'pi'
      }
    };
    document.querySelectorAll('[data-tpl]').forEach(b => b.addEventListener('click', () => {
      const t = LIB_TEMPLATES[b.dataset.tpl];
      document.getElementById('lib-id').value = t.id;
      document.getElementById('lib-name').value = t.name;
      document.getElementById('lib-cat').value = t.cat;
      document.getElementById('lib-kind').value = t.kind;
      document.getElementById('lib-sym').value = t.sym;
      document.getElementById('lib-mkind').value = t.mkind;
      document.getElementById('lib-mname').value = t.mname;
      document.getElementById('lib-desc').value = t.desc;
      document.getElementById('lib-pins').value = t.pins;
      document.getElementById('lib-params').value = t.params;
      document.getElementById('lib-model-text').value = t.model;
      symPrimitives = t.starter ? SYM_STARTERS[t.starter]() : [];
      renderSymbolCanvas();
    }));
    document.getElementById('btn-lib-new').addEventListener('click', () => document.querySelector('[data-tpl="subckt"]').click());

    async function saveCustomPart(alsoPlace = false) {
      const pins = parseEditorPins();
      const defaultParameters = {};
      document.getElementById('lib-params').value.split('\n').map(l => l.trim()).filter(Boolean).forEach(l => {
        const [k, v] = l.split('=').map(s => s.trim());
        if (k && Number.isFinite(Number(v))) defaultParameters[k] = Number(v);
      });
      const mText = document.getElementById('lib-model-text').value.trim();
      const mName = document.getElementById('lib-mname').value.trim();
      const payload = {
        id: document.getElementById('lib-id').value.trim(),
        name: document.getElementById('lib-name').value.trim(),
        category: document.getElementById('lib-cat').value.trim(),
        description: document.getElementById('lib-desc').value.trim(),
        baseDeviceKindId: document.getElementById('lib-kind').value,
        spicePrefix: '',
        symbolStyle: symPrimitives.length > 0 ? 'custom' : document.getElementById('lib-sym').value,
        pins,
        defaultParameters,
        attachedModel: mText ? { kind: document.getElementById('lib-mkind').value, modelName: mName, spiceText: mText } : null,
        symbolPrimitives: symPrimitives.length > 0 ? symPrimitives : null
      };
      const st = document.getElementById('lib-status');
      const resp = await fetch('/api/library', {
        method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(payload)
      });
      const data = await resp.json();
      if (!resp.ok) {
        st.className = 'err';
        st.textContent = 'Validation failed: ' + (data.diagnostics ? data.diagnostics.map(d => d.message).join('; ') : data.error);
        return;
      }
      st.className = 'ok';
      st.textContent = `Saved '${data.part.name}' (${symPrimitives.length} vector shapes) to persistent library!`;
      await loadLibrary();
      if (alsoPlace) placeLibraryPart(data.part);
    }
    document.getElementById('btn-lib-save').addEventListener('click', () => saveCustomPart(false));
    document.getElementById('btn-lib-save-place').addEventListener('click', () => saveCustomPart(true));

    // ---- BULK .LIB / .MOD / .SUB IMPORTER & JSON EXPORT/IMPORT ----
    async function runBulkSpiceImport(dryRun) {
      const spiceText = document.getElementById('bulk-spice-text').value;
      const defaultCategory = document.getElementById('bulk-spice-cat').value.trim() || 'Vendor Import';
      const overwrite = document.getElementById('bulk-spice-overwrite').checked;
      const st = document.getElementById('bulk-import-status');
      const prev = document.getElementById('bulk-import-preview');
      const diagsEl = document.getElementById('bulk-import-diags');
      prev.innerHTML = '';
      diagsEl.innerHTML = '';
      if (!spiceText.trim()) {
        st.className = 'err';
        st.textContent = 'Paste or load a .LIB / .MOD / .SUB file first.';
        return;
      }
      const resp = await fetch('/api/library/import-spice', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ spiceText, defaultCategory, overwrite, dryRun })
      });
      const data = await resp.json();
      if (!resp.ok) {
        st.className = 'err';
        st.textContent = 'Import error: ' + (data.error || resp.statusText);
        return;
      }
      st.className = data.error_count > 0 ? 'amber' : 'ok';
      st.textContent = `${data.dry_run ? 'Dry-Run Preview' : 'Imported'}: found=${data.total_found} | ${data.dry_run ? 'valid' : 'imported'}=${data.imported_count} | skipped=${data.skipped_count} | errors=${data.error_count}`;
      (data.components || []).forEach(entry => {
        const p = entry.part;
        const card = document.createElement('div');
        card.className = 'lib-card user-owned';
        card.style.padding = '6px';
        card.innerHTML = `
          <div class="lib-card-head">
            ${entry.preview_svg || ''}
            <div>
              <div style="font-weight:700;font-size:11px">${escapeHtmlAttr(p.name)}</div>
              <div style="font-size:9.5px;color:var(--accent);font-family:var(--mono)">${escapeHtmlAttr(p.baseDeviceKindId)} · ${(p.pins || []).length} pins</div>
            </div>
          </div>`;
        prev.appendChild(card);
      });
      (data.diagnostics || []).forEach(d => {
        const row = document.createElement('div');
        row.className = d.severity === 'error' ? 'err' : 'amber';
        const loc = d.lineNumber ? ` [L${d.lineNumber}]` : '';
        const item = d.itemName ? ` (${d.itemName})` : '';
        row.textContent = `${String(d.severity || '').toUpperCase()}${loc}${item} ${d.code}: ${d.message}`;
        diagsEl.appendChild(row);
      });
      if (!dryRun) {
        await loadLibrary();
      }
    }
    document.getElementById('btn-bulk-load-file').addEventListener('click', () => document.getElementById('file-bulk-spice').click());
    document.getElementById('file-bulk-spice').addEventListener('change', async (e) => {
      const f = e.target.files?.[0];
      if (!f) return;
      document.getElementById('bulk-spice-text').value = await f.text();
      await runBulkSpiceImport(true);
      e.target.value = '';
    });
    document.getElementById('btn-bulk-preview').addEventListener('click', () => runBulkSpiceImport(true));
    document.getElementById('btn-bulk-import').addEventListener('click', () => runBulkSpiceImport(false));

    document.getElementById('btn-lib-export-json').addEventListener('click', async () => {
      const resp = await fetch('/api/library/export');
      const text = await resp.text();
      const blob = new Blob([text], { type: 'application/json' });
      const url = URL.createObjectURL(blob);
      const a = document.createElement('a');
      a.href = url;
      a.download = 'custom-library.spice-lib.json';
      a.click();
      URL.revokeObjectURL(url);
    });
    document.getElementById('btn-lib-import-json').addEventListener('click', () => document.getElementById('file-lib-import-json').click());
    document.getElementById('file-lib-import-json').addEventListener('change', async (e) => {
      const f = e.target.files?.[0];
      if (!f) return;
      const content = await f.text();
      const st = document.getElementById('bulk-import-status');
      const resp = await fetch('/api/library/import-json', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ content })
      });
      const data = await resp.json();
      if (!resp.ok) {
        st.className = 'err';
        st.textContent = 'JSON import failed: ' + (data.error || resp.statusText);
      } else {
        st.className = 'ok';
        st.textContent = `Imported ${data.imported} custom component(s) from ${f.name}.`;
        await loadLibrary();
      }
      e.target.value = '';
    });

    // Initialize canvas with LED starter shapes
    symPrimitives = SYM_STARTERS.diode();
    renderSymbolCanvas();

    // ---- DECK & CAMPAIGN TABS ----
    function loadDeckPreset(key) {
      const p = DECK_PRESETS[key];
      document.getElementById('deck-text').value = p.text;
      document.getElementById('deck-analysis').value = p.analysis;
      document.getElementById('deck-src').value = p.src;
      document.getElementById('deck-start').value = p.start;
      document.getElementById('deck-stop').value = p.stop;
      document.getElementById('deck-step').value = p.step;
    }
    function renderDeckPlot() {
      if (!lastDeckResult) return;
      const an = document.getElementById('deck-analysis').value;
      const isLog = an === 'ac' || an === 'noise' || an === 'sp';
      const autoDb = an === 'ac' || an === 'sp';
      const autoPhase = an === 'ac' || an === 'sp';
      document.getElementById('btn-deck-db').textContent = 'dB: ' + (autoDb ? 'On' : 'Off');
      deckWaveViewer.setDataset(lastDeckResult, {
        logX: isLog,
        barMode: an === 'hb',
        dbMode: autoDb,
        autoPhase,
        smithMode: false,
        activeSignals: deckSelected
      });
    }
    async function runDeckSim() {
      const an = document.getElementById('deck-analysis').value;
      const resp = await fetch('/api/deck/simulate', {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          deck: document.getElementById('deck-text').value, analysis: an,
          source: document.getElementById('deck-src').value,
          start: Number(document.getElementById('deck-start').value),
          stop: Number(document.getElementById('deck-stop').value),
          step: Number(document.getElementById('deck-step').value)
        })
      });
      const data = await resp.json();
      const st = document.getElementById('deck-status');
      if (data.status !== 'Succeeded') { st.className = 'err'; st.textContent = `Error: ${data.error_message || data.status}`; return; }
      st.className = 'ok'; st.textContent = `Succeeded (${an.toUpperCase()}) | Samples=${data.sample_count ?? (data.axis || []).length}${data.decimated ? ' (SIMD decimated)' : ''} | Backend=${data.backend}`;
      lastDeckResult = data;
      const keys = Object.keys(data.series || {});
      deckSelected = new Set(keys.includes('v(out)') ? ['v(out)'] : keys.slice(0, 2));
      renderDeckPlot();
    }
    async function runCampaign() {
      const vdd = Number(document.getElementById('camp-vdd').value);
      const r1 = Number(document.getElementById('camp-r1').value);
      const r2Values = document.getElementById('camp-r2').value.split(',').map(s => Number(s.trim())).filter(Number.isFinite);
      const resp = await fetch('/api/campaign/run', {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ vdd, r1, r2Values })
      });
      const data = await resp.json();
      const tb = document.querySelector('#camp-table tbody');
      tb.innerHTML = '';
      const axis = [], vals = [];
      (data.runs || []).forEach(r => {
        axis.push(r.r2_ohms); vals.push(r.v_out);
        const tr = document.createElement('tr');
        tr.innerHTML = `<td>${r.case_id}</td><td>${r.r2_ohms}</td><td class="ok">${r.status}</td><td>${r.v_out.toFixed(6)}</td>`;
        tb.appendChild(tr);
      });
      const badge = document.getElementById('camp-env-badge');
      if (badge) badge.textContent = `Mode: OP Sweep (${(data.runs || []).length} corners)`;
      drawPlot(document.getElementById('camp-canvas'), axis, { 'v(out)': vals }, new Set(['v(out)']), false, false);
    }
    async function runCampaignEnvelope() {
      const vdd = Number(document.getElementById('camp-vdd').value);
      const r1 = Number(document.getElementById('camp-r1').value);
      const r2Values = document.getElementById('camp-r2').value.split(',').map(s => Number(s.trim())).filter(Number.isFinite);
      const resp = await fetch('/api/campaign/run', {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ vdd, r1, r2Values, analysis: 'tran', capFarads: 1e-6, stopS: 5e-3, stepS: 2e-5 })
      });
      const data = await resp.json();
      const tb = document.querySelector('#camp-table tbody');
      tb.innerHTML = '';
      (data.runs || []).forEach(r => {
        const tr = document.createElement('tr');
        tr.innerHTML = `<td>${r.case_id}</td><td>${r.r2_ohms}</td><td class="ok">${r.status}</td><td>${r.v_out.toFixed(6)}</td>`;
        tb.appendChild(tr);
      });
      const badge = document.getElementById('camp-env-badge');
      if (badge && data.envelope) {
        badge.textContent = `Envelope: ${data.envelope.run_count} corners · Min/Max + Mean ± 3σ`;
      }
      const series = data.corner_series || {};
      drawPlot(document.getElementById('camp-canvas'), data.corner_axis || [], series, new Set(Object.keys(series)), false, false, false, data.envelope || null);
    }
    function drawHistogramPlot(canvas, dist) {
      const ctx = canvas.getContext('2d');
      const W = canvas.width, H = canvas.height;
      ctx.clearRect(0, 0, W, H);
      ctx.fillStyle = '#080e1a';
      ctx.fillRect(0, 0, W, H);
      const pad = { l: 56, r: 20, t: 22, b: 32 };
      const pw = W - pad.l - pad.r, ph = H - pad.t - pad.b;
      const edges = dist.bin_edges || [];
      const counts = dist.bin_counts || [];
      if (counts.length === 0 || edges.length < 2) return;
      const minX = edges[0], maxX = edges[edges.length - 1];
      const maxC = Math.max(1, ...counts);
      const toX = x => pad.l + ((x - minX) / Math.max(1e-30, maxX - minX)) * pw;
      const toY = c => pad.t + ph - (c / maxC) * ph;

      ctx.strokeStyle = '#172235'; ctx.lineWidth = 1;
      for (let g = 0; g <= 4; ++g) {
        const y = pad.t + (ph * g) / 4;
        ctx.beginPath(); ctx.moveTo(pad.l, y); ctx.lineTo(W - pad.r, y); ctx.stroke();
        ctx.fillStyle = '#94a3b8'; ctx.font = '10px monospace';
        ctx.fillText(Math.round(maxC * (1 - g / 4)).toString(), 12, y + 3.5);
        const gx = pad.l + (pw * g) / 4;
        ctx.fillText((minX + (maxX - minX) * g / 4).toFixed(3) + 'V', Math.max(pad.l, Math.min(W - pad.r - 48, gx - 16)), H - 10);
      }
      for (let i = 0; i < counts.length; ++i) {
        const x0 = toX(edges[i]), x1 = toX(edges[i + 1]);
        const y = toY(counts[i]);
        const mid = 0.5 * (edges[i] + edges[i + 1]);
        const outOfSpec = (dist.lower_spec_limit != null && mid < dist.lower_spec_limit) || (dist.upper_spec_limit != null && mid > dist.upper_spec_limit);
        ctx.fillStyle = outOfSpec ? 'rgba(248, 113, 113, 0.72)' : 'rgba(56, 189, 248, 0.72)';
        ctx.strokeStyle = outOfSpec ? '#f87171' : '#38bdf8';
        ctx.lineWidth = 1;
        ctx.fillRect(x0 + 1, y, Math.max(2, x1 - x0 - 2), pad.t + ph - y);
        ctx.strokeRect(x0 + 1, y, Math.max(2, x1 - x0 - 2), pad.t + ph - y);
      }
      const drawSpec = (val, color, label) => {
        if (val == null || val < minX || val > maxX) return;
        const x = toX(val);
        ctx.strokeStyle = color; ctx.setLineDash([4, 3]); ctx.lineWidth = 1.5;
        ctx.beginPath(); ctx.moveTo(x, pad.t); ctx.lineTo(x, pad.t + ph); ctx.stroke();
        ctx.setLineDash([]);
        ctx.fillStyle = color; ctx.font = 'bold 10px monospace';
        ctx.fillText(label, Math.min(W - pad.r - 44, x + 3), pad.t + 11);
      };
      drawSpec(dist.lower_spec_limit, '#f87171', 'LSL');
      drawSpec(dist.upper_spec_limit, '#f87171', 'USL');
      drawSpec(dist.mean, '#34d399', 'μ');
    }
    async function runCampaignMonteCarlo() {
      const vdd = Number(document.getElementById('camp-vdd').value) || 10.0;
      const r1 = Number(document.getElementById('camp-r1').value) || 1000.0;
      const nom = vdd * 0.5;
      const resp = await fetch('/api/campaign/histogram', {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          metricName: 'v(out)', trials: 64, vdd, r1, r2: r1, relSigma: 0.05, seed: 42, bins: 14,
          lowerSpecLimit: nom * 0.92, upperSpecLimit: nom * 1.08
        })
      });
      const dist = await resp.json();
      const badge = document.getElementById('camp-env-badge');
      if (badge) {
        const yld = dist.yield_percent != null ? `${dist.yield_percent.toFixed(1)}%` : '—';
        const cpk = dist.cpk != null ? dist.cpk.toFixed(2) : '—';
        badge.textContent = `MC N=${dist.sample_count} · μ=${dist.mean.toFixed(4)}V · σ=${(dist.stddev * 1e3).toFixed(2)}mV · Yield=${yld} · Cpk=${cpk}`;
      }
      const tb = document.querySelector('#camp-table tbody');
      tb.innerHTML = '';
      const rows = [
        ['Mean (μ)', `${dist.mean.toFixed(5)} V`],
        ['StdDev (σ)', `${(dist.stddev * 1e3).toFixed(3)} mV`],
        ['Median / P5 / P95', `${dist.median.toFixed(4)} / ${dist.p5.toFixed(4)} / ${dist.p95.toFixed(4)} V`],
        ['Yield / Cp / Cpk', `${dist.yield_percent != null ? dist.yield_percent.toFixed(2) + '%' : '—'} / ${dist.cp != null ? dist.cp.toFixed(2) : '—'} / ${dist.cpk != null ? dist.cpk.toFixed(2) : '—'}`]
      ];
      rows.forEach(([k, v]) => {
        const tr = document.createElement('tr');
        tr.innerHTML = `<td>MC</td><td>${k}</td><td class="ok">Succeeded</td><td>${v}</td>`;
        tb.appendChild(tr);
      });
      if (Array.isArray(dist.tornado) && dist.tornado.length > 0) {
        dist.tornado.forEach((t) => {
          const pct = Math.max(0, Math.min(100, t.variance_share_pct || 0));
          const col = (t.correlation || 0) >= 0 ? '#38bdf8' : '#f472b6';
          const tr = document.createElement('tr');
          tr.innerHTML = `<td>Tornado</td><td>${t.parameter}</td><td class="ok">r=${(t.correlation || 0).toFixed(2)}</td><td><div style="display:flex;align-items:center;gap:8px"><div style="flex:1;height:8px;background:rgba(148,163,184,0.2);border-radius:4px;overflow:hidden"><div style="width:${pct.toFixed(1)}%;height:100%;background:${col}"></div></div><span>${pct.toFixed(1)}%</span></div></td>`;
          tb.appendChild(tr);
        });
      }
      drawHistogramPlot(document.getElementById('camp-canvas'), dist);
    }

    // ---- KEYBOARD SHORTCUTS (RSpice Parity) ----
    window.addEventListener('keydown', (e) => {
      if (e.altKey && ['1','2','3','4'].includes(e.key)) {
        e.preventDefault();
        activateWorkspace(['schematic','library','deck','campaign'][Number(e.key) - 1]);
        return;
      }
      if (e.key === 'F5') { e.preventDefault(); runSchematicSim(); return; }
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 's') { e.preventDefault(); document.getElementById('btn-save-schem').click(); return; }
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'z') { e.preventDefault(); doUndo(); return; }
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'y') { e.preventDefault(); doRedo(); return; }
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'r') { e.preventDefault(); rotateSelected(); return; }
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'm') { e.preventDefault(); mirrorSelected(); return; }
      if (['INPUT','TEXTAREA','SELECT'].includes(document.activeElement?.tagName)) return;
      if (e.key === 'PageDown' || e.key === 'PageUp') {
        const sheets = allSheets();
        if (sheets.length > 1) {
          e.preventDefault();
          const idx = sheets.findIndex(s => s.sheetId === activeSheet().sheetId);
          const nextIdx = (idx + (e.key === 'PageDown' ? 1 : -1) + sheets.length) % sheets.length;
          setActiveSheet(sheets[nextIdx].sheetId);
        }
        return;
      }
      if (e.shiftKey && e.key.toLowerCase() === 'h') {
        e.preventDefault();
        setActiveSheet(currentSchem.rootSheet.sheetId);
        return;
      }
      const k = e.key.toLowerCase();
      if (k === 'escape') { closeModal(); setMode('move'); }
      else if (k === ' ' && editMode === 'wire') {
        e.preventDefault();
        wireBendMode = wireBendMode === 'hv' ? 'vh' : (wireBendMode === 'vh' ? 'z' : 'hv');
        document.getElementById('erc-status').textContent = `WIRE MODE: bend style = ${wireBendMode.toUpperCase()} (Space to cycle).`;
      }
      else if (k === 'w') setMode('wire');
      else if (k === 'a') runAutoConnect(null, false);
      else if (k === 'g') runGlossWires();
      else if (k === 'r') placePrimitive('spice.resistor', 'R', { ohms: 1000.0 });
      else if (k === 'c') placePrimitive('spice.capacitor', 'C', { farads: 1e-6, ic_volts: 0.0 });
      else if (k === 'l') placePrimitive('spice.inductor', 'L', { henries: 1e-3 });
      else if (k === 'v') placePrimitive('spice.vsrc', 'V', { dc_volts: 5.0, ac_mag: 1.0 });
      else if (k === 'i') placePrimitive('spice.isrc', 'I', { dc_amps: 1e-3 });
      else if (k === 'd') placePrimitive('spice.diode', 'D', { is_amps: 1e-14, n_emission: 1.0 });
      else if (k === 'f') fitCanvas();
      else if (k === '+' || k === '=') zoomBy(1.2);
      else if (k === '-') zoomBy(1 / 1.2);
      else if (k === 'delete' || k === 'backspace') deleteSelected();
    });

    // ---- CONTROLS WIRING ----
    document.getElementById('schem-preset').addEventListener('change', e => {
      if (typeof stopLiveSessionCleanly === 'function') stopLiveSessionCleanly();
      pushUndo();
      currentSchem = structuredClone(SCHEM_PRESETS[e.target.value]);
      activeSheetId = currentSchem.rootSheet?.sheetId || 'root';
      selectedInstance = null;
      zoomState = { scale: 1.0, vb: null, baseVb: null };
      if (typeof liveCtrl === 'object' && liveCtrl) {
        liveCtrl.curveTracerData = null;
        liveCtrl.mcData = null;
        liveCtrl.waterfallHistory = [];
      }
      if (e.target.value === 'bsim4_inv' || e.target.value === 'bjt_amp' || e.target.value === 'opamp_buf' || e.target.value === 'sevenseg_led_demo' || e.target.value === 'curve_tracer_mos' || e.target.value === 'fuse_overcurrent_lab' || e.target.value === 'digital_logic_bench') {
        document.getElementById('schem-analysis').value = 'op';
      } else if (e.target.value === 'pz_rlc_stability') {
        document.getElementById('schem-analysis').value = 'pz';
      } else if (e.target.value === 'multisheet_rc' || e.target.value === 'rlc_ring' || e.target.value === 'led_pwm' || e.target.value === 'bridge_rect' || e.target.value === 'sallen_key' || e.target.value === 'relay_driver_flyback') {
        document.getElementById('schem-analysis').value = 'tran';
      }
      refreshAllSchematicViews();
      if (typeof syncLiveFgSources === 'function') syncLiveFgSources();
      if (typeof syncCurveTracerSelectors === 'function') syncCurveTracerSelectors();
      if (typeof syncSigGenSources === 'function') syncSigGenSources();
      runSchematicSim();
    });
    document.getElementById('schem-analysis').addEventListener('change', () => {
      if (typeof liveCtrl === 'object' && liveCtrl) liveCtrl.mcData = null;
      runSchematicSim();
    });
    document.getElementById('schem-run').addEventListener('click', runSchematicSim);
    document.getElementById('grid-style').addEventListener('change', runSchematicSim);
    document.getElementById('grid-pitch').addEventListener('change', runSchematicSim);
    document.getElementById('chk-op').addEventListener('change', runSchematicSim);
    document.getElementById('deck-preset').addEventListener('change', e => { loadDeckPreset(e.target.value); runDeckSim(); });
    document.getElementById('deck-run').addEventListener('click', runDeckSim);
    document.getElementById('camp-run').addEventListener('click', runCampaign);
    document.getElementById('camp-run-env').addEventListener('click', runCampaignEnvelope);
    document.getElementById('camp-run-mc').addEventListener('click', runCampaignMonteCarlo);

    // ---- CAMEO STUDIO ----
    const CAMEO_PRESETS = {
      rc_units: `// First-order RC low-pass filter with native Cameo physical unit literals
net.design("cameo_rc_filter")
net.vsrc("V1", "in", "GND", 5.0V, 1.0V)
net.resistor("R1", "in", "out", 1.0kOhm, "0603")
net.capacitor("C1", "out", "GND", 159.155nF, "0603")

let op_ok = sim.op()
sim.assert_true("op_converged", op_ok)
sim.assert_near("dc_pass", sim.v("out"), 5.0, 1e-6, 1e-4)

let ac_ok = sim.ac(10.0Hz, 100.0kHz, 40)
sim.assert_true("ac_converged", ac_ok)
let fc = sim.cutoff_hz("v(out)", -3.0)
sim.assert_near("cutoff_1kHz", fc, 1000.0, 15.0, 0.02)

let tr_ok = sim.tran(5.0us, 1.0ms, true)
sim.assert_true("tran_converged", tr_ok)
print($"Measured -3 dB cutoff: {fc} Hz")`,
      velosim_pcb: `// Mixed-signal VeloSim RTL + PCB geometry + DRC check
net.design("mixed_signal_board")
net.vsrc("V1", "in", "GND", 3.3V)
net.resistor("R1", "in", "out", 2.2kOhm, "0603")
net.capacitor("C1", "out", "GND", 47.0nF, "0603")

net.rtl("pwm_ctrl", "clk", "velosim.rtl.v1")
net.rtl_port("clk", "input", 1)
net.rtl_port("pwm_out", "output", 1)
net.bridge("b_dac", "dac", "pwm_out", "in", 0.0, 3.3, 1.65, 0.05, 50.0)
net.end_rtl()

net.pcb_board(40.0mm, 25.0mm, 4)
net.pcb_rule("in", 0.2mm, 0.25mm)
net.pcb_place("R1", 12.0mm, 12.0mm, "top", 0, "0603")
net.pcb_place("C1", 20.0mm, 12.0mm, "top", 90, "0603")
net.pcb_trace("in", "top", 0.25mm, [6.0, 12.0, 11.2, 12.0])
net.pcb_via("GND", 20.0mm, 16.0mm, 0.3mm, 0.6mm)

let drc = net.pcb_drc()
sim.assert_true("pcb_drc_clean", drc.len() == 0)
sim.op()
sim.assert_near("v_out_3v3", sim.v("out"), 3.3, 1e-6, 1e-4)`,
      corner_sweep: `// Deterministic 4-corner parallel sweep on Spice V2 C++20 engine
net.design("cameo_divider_sweep")
net.vsrc("V1", "in", "GND", 10.0V)
net.resistor("R1", "in", "out", 1.0kOhm, "0603")
net.resistor("R2", "out", "GND", 1.0kOhm, "0603")

let corners = [1000.0, 3000.0, 9000.0, 19000.0]
let v_outs = sim.sweep_op("R2", "ohms", corners, "out", 4)
sim.assert_near("corner_1k_5V", v_outs[0], 5.0, 1e-5, 1e-4)
sim.assert_near("corner_3k_7p5V", v_outs[1], 7.5, 1e-5, 1e-4)
sim.assert_near("corner_9k_9V", v_outs[2], 9.0, 1e-5, 1e-4)
sim.assert_near("corner_19k_9p5V", v_outs[3], 9.5, 1e-5, 1e-4)
print($"Corners: {v_outs[0]}, {v_outs[1]}, {v_outs[2]}, {v_outs[3]} V")`
    };

    let lastCameoResult = null;

    function renderCameoOutput() {
      const view = document.getElementById('cameo-out-view').value;
      const outEl = document.getElementById('cameo-output');
      if (!lastCameoResult) { outEl.value = ''; return; }
      if (view === 'spicenet') outEl.value = lastCameoResult.spicenet || '';
      else if (view === 'velosim') outEl.value = lastCameoResult.velosim_json || '';
      else if (view === 'circuit_json') outEl.value = lastCameoResult.circuit_json || '';
      else {
        const lines = [];
        if (lastCameoResult.stdout) lines.push('--- stdout ---\n' + lastCameoResult.stdout.trim());
        if (lastCameoResult.diagnostics?.length) {
          lines.push('--- diagnostics ---\n' + lastCameoResult.diagnostics.map(d => `[${d.severity}:${d.code}] ${d.message}`).join('\n'));
        }
        outEl.value = lines.join('\n\n') || '(no stdout or diagnostics)';
      }
    }

    async function runCameoStudio() {
      const script = document.getElementById('cameo-editor').value;
      const statusEl = document.getElementById('cameo-status');
      const loadBtn = document.getElementById('cameo-load-schem');
      statusEl.textContent = 'Running hermetic Cameo VM + native C++20 engine...';
      try {
        const resp = await fetch('/api/cameo/run', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ script, fileName: 'workbench.cameo' })
        });
        const data = await resp.json();
        lastCameoResult = data;
        const eHash = data.electrical_sha256 ? data.electrical_sha256.slice(0, 10) : '—';
        const lHash = data.layout_sha256 ? data.layout_sha256.slice(0, 10) : '—';
        document.getElementById('cameo-hashes').textContent = `elec:${eHash} | layout:${lHash}`;
        loadBtn.disabled = !data.document;

        const tbody = document.querySelector('#cameo-assert-table tbody');
        tbody.innerHTML = '';
        const asserts = data.assertions || [];
        if (asserts.length === 0) {
          tbody.innerHTML = '<tr><td colspan="3" style="color:var(--muted)">No assertions recorded.</td></tr>';
        } else {
          for (const a of asserts) {
            const tr = document.createElement('tr');
            const badge = a.passed
              ? '<span style="color:#10b981;font-weight:700">PASS</span>'
              : '<span style="color:#f43f5e;font-weight:700">FAIL</span>';
            tr.innerHTML = `<td style="font-family:var(--mono)">${a.label}</td><td>${badge}</td><td style="font-family:var(--mono);font-size:11px">${a.detail || ''}</td>`;
            tbody.appendChild(tr);
          }
        }
        renderCameoOutput();
        statusEl.textContent = data.succeeded
          ? `Succeeded: design="${data.design || 'deck'}" | ${data.runs?.length || 0} sim run(s) | ${asserts.length} assertion(s) passed.`
          : `Failed: ${(data.diagnostics || []).map(d => `[${d.code}] ${d.message}`).join(' ; ') || data.error || 'unknown error'}`;
      } catch (err) {
        statusEl.textContent = `Error: ${err.message}`;
      }
    }

    document.getElementById('cameo-preset').addEventListener('change', e => {
      document.getElementById('cameo-editor').value = CAMEO_PRESETS[e.target.value] || '';
    });
    document.getElementById('cameo-run').addEventListener('click', runCameoStudio);
    document.getElementById('cameo-out-view').addEventListener('change', renderCameoOutput);
    document.getElementById('cameo-copy-out').addEventListener('click', () => {
      navigator.clipboard?.writeText(document.getElementById('cameo-output').value || '');
    });
    document.getElementById('cameo-load-schem').addEventListener('click', () => {
      if (!lastCameoResult?.document) return;
      pushUndo();
      currentSchem = structuredClone(lastCameoResult.document);
      activeSheetId = currentSchem.rootSheet?.sheetId || 'root';
      selectedInstance = null;
      zoomState = { scale: 1.0, vb: null, baseVb: null };
      refreshAllSchematicViews();
      document.querySelector('.tab-btn[data-tab="schematic"]')?.click();
      runSchematicSim();
    });

    async function boot() {
      const info = await (await fetch('/api/info')).json();
      const badge = document.getElementById('abi-badge');
      badge.textContent = `C++20 ABI ${info.abi} | KLU=${info.klu_available} | .NET ${info.dotnet_runtime}`;
      badge.classList.add('ok');
      document.getElementById('runtime-info').textContent = `OSDI=${info.osdi_available} | Lib=${info.library_count} parts`;
      document.getElementById('cameo-editor').value = CAMEO_PRESETS.rc_units;
      await loadLibrary();
      refreshAllSchematicViews();
      loadDeckPreset('bsim4');
      await runSchematicSim();
      await runDeckSim();
      await runCampaign();
    }

    // ---- INTERACTIVE LIVE SIMULATION, LIVE WIRE COLORING, CURRENT FLOW, THERMAL HALOS & TIME SCRUB ----
    const liveCtrl = {
      sessionId: null,
      running: false,
      timer: null,
      dtS: 1e-5,
      speedMult: 1,
      scaleMode: 'log', // 'log' (1mV..1kV) | 'linear' (auto ±Vmax)
      showFlow: true,
      showHeat: true,
      heatMode: 'glow', // 'glow' | 'flir' | 'off'
      maxAbsV: 12.0,
      peakEnergyJ: 1e-12,
      lastSignals: {},
      lastNetCurrents: {},
      lastPowerSoa: null,
      lastTelemetry: null,
      mcData: null,
      staticSignals: {},
      staticNetCurrents: {},
      staticPowerSoa: null,
      scrubbedTimeS: null,
      flowEntries: [],
      flowRaf: null,
      flowLastTs: 0,
      ghostAxis: null,
      ghostSeries: null,
      ghostOn: false,
      pinnedScopes: new Map(),
      xyMode: false,
      xyX: '',
      xyY: '',
      trigMode: 'off', // 'off' | 'rise' | 'fall'
      liveFftMode: false,
      waterfallMode: false,
      waterfallHistory: [],
      lastSpectrum: null,
      fftTick: 0,
      curveTracerData: null,
      sgSweepActive: false,
      sgSweepTimer: null,
      sgSweepFrac: 0,
      logicStripMode: false,
      bodeMode: false,
      bodeData: null,
      bodeTimer: null,
      cursorsOn: false,
      cursor1Frac: 0.25,
      cursor2Frac: 0.72,
      cursorDrag: 0,
      paramSweep: null,
      tuneLastMs: 0,
      dmmOpen: false,
      dmmMode: 'v', // 'v' | 'i' | 'p'
      dmmTargetComp: '',
      dmmPickComp: false,
      dmmPosNet: 'out',
      dmmNegNet: 'GND',
      dmmPick: null, // null | 'pos' | 'neg'
      snapshots: [],
      notes: []
    };

    function lerpRgbHex(a, b, u) {
      const f = Math.max(0, Math.min(1, u));
      const r = Math.round(a[0] + (b[0] - a[0]) * f);
      const g = Math.round(a[1] + (b[1] - a[1]) * f);
      const bl = Math.round(a[2] + (b[2] - a[2]) * f);
      return '#' + [r, g, bl].map((c) => c.toString(16).padStart(2, '0')).join('');
    }

    function voltageToLiveColor(v, maxAbsV) {
      if (!Number.isFinite(v)) return '#64748b';
      const av = Math.abs(v);
      if (av < 1e-3) return '#64748b';
      const vmax = Math.max(1e-3, maxAbsV || liveCtrl.maxAbsV || 12.0);
      const t = liveCtrl.scaleMode === 'linear'
        ? Math.max(0, Math.min(1, av / vmax))
        : Math.max(0, Math.min(1, (Math.log10(av) + 3) / 6)); // 1mV..1kV log scale
      if (v > 0) {
        if (t < 0.35) return lerpRgbHex([250, 204, 21], [34, 197, 94], t / 0.35);   // gold -> emerald
        if (t < 0.72) return lerpRgbHex([34, 197, 94], [6, 182, 212], (t - 0.35) / 0.37); // emerald -> cyan
        return lerpRgbHex([6, 182, 212], [59, 130, 246], (t - 0.72) / 0.28);        // cyan -> azure
      }
      if (t < 0.5) return lerpRgbHex([251, 146, 60], [239, 68, 68], t / 0.5);       // coral -> crimson
      return lerpRgbHex([239, 68, 68], [192, 132, 252], (t - 0.5) / 0.5);           // crimson -> violet
    }

    function voltageToPillStyle(v, col) {
      if (!Number.isFinite(v) || Math.abs(v) < 1e-3) return { fill: '#1e293b', stroke: '#64748b', text: '#cbd5e1' };
      return v > 0
        ? { fill: '#064e3b', stroke: col, text: '#dcfce7' }
        : { fill: '#450a0a', stroke: col, text: '#fecaca' };
    }

    function getSchematicSvg() {
      return document.querySelector('#svg-host svg') || document.querySelector('#schem-stage svg');
    }

    function updateLiveHud(timeText, isScrub) {
      const vminEl = document.getElementById('hud-vmin');
      const vmaxEl = document.getElementById('hud-vmax');
      const vm = Math.max(1e-3, liveCtrl.maxAbsV || 12.0);
      if (vminEl) vminEl.textContent = liveCtrl.scaleMode === 'log' ? '-1kV' : `-${fmtSiAxis(vm, 'V')}`;
      if (vmaxEl) vmaxEl.textContent = liveCtrl.scaleMode === 'log' ? '+1kV' : `+${fmtSiAxis(vm, 'V')}`;
      const badge = document.getElementById('hud-time-badge');
      if (badge && timeText != null) {
        badge.textContent = timeText;
        badge.classList.toggle('scrub', !!isScrub);
      }
    }

    function ensureFlowAnimator() {
      if (liveCtrl.flowRaf) return;
      const tick = (ts) => {
        const liveLook = document.getElementById('chk-live-look')?.checked;
        if (!liveLook || !liveCtrl.showFlow || liveCtrl.flowEntries.length === 0) {
          liveCtrl.flowRaf = null;
          liveCtrl.flowLastTs = 0;
          return;
        }
        const dt = liveCtrl.flowLastTs ? Math.min(0.05, (ts - liveCtrl.flowLastTs) / 1000) : 0.016;
        liveCtrl.flowLastTs = ts;
        for (let i = 0; i < liveCtrl.flowEntries.length; i++) {
          const item = liveCtrl.flowEntries[i];
          item.offset = (item.offset - item.velPxPerSec * dt) % 16;
          item.el.setAttribute('stroke-dashoffset', item.offset.toFixed(2));
        }
        liveCtrl.flowRaf = requestAnimationFrame(tick);
      };
      liveCtrl.flowRaf = requestAnimationFrame(tick);
    }

    function syncSchematicMinimapNow() {
      if (typeof window.__syncSchemMinimap === 'function') window.__syncSchemMinimap();
    }

    function lookupNetVoltage(signals, displayNet, effNet) {
      if (!signals) return undefined;
      const dLow = (displayNet || '').toLowerCase();
      const eLow = (effNet || dLow).toLowerCase();
      if (eLow === '0' || dLow === '0' || dLow === 'gnd') return 0.0;
      const candidates = [`v(${eLow})`, `v(${dLow})`, eLow, dLow];
      for (const k of Object.keys(signals)) {
        const kl = k.toLowerCase();
        if (candidates.includes(kl)) return signals[k];
      }
      return undefined;
    }

    function lookupNetCurrent(netCurrents, displayNet, effNet) {
      if (!netCurrents) return 0;
      const dLow = (displayNet || '').toLowerCase();
      const eLow = (effNet || dLow).toLowerCase();
      for (const k of Object.keys(netCurrents)) {
        const kl = k.toLowerCase();
        if (kl === dLow || kl === eLow) return netCurrents[k];
      }
      return 0;
    }

    function applyLiveLookOverlay(latestSignals, powerSoa, netCurrents, timeLabel, isScrub, telemetry) {
      const svg = getSchematicSvg();
      const liveLook = document.getElementById('chk-live-look')?.checked ?? true;
      if (latestSignals) liveCtrl.lastSignals = latestSignals;
      if (powerSoa !== undefined) liveCtrl.lastPowerSoa = powerSoa;
      if (netCurrents !== undefined) liveCtrl.lastNetCurrents = netCurrents;
      if (!svg) return;

      const sigs = liveCtrl.lastSignals || {};
      const ps = liveCtrl.lastPowerSoa;
      const nCur = liveCtrl.lastNetCurrents || {};

      // Auto-detect peak voltage rail for linear color ramp & HUD legend
      let peakV = 0;
      Object.entries(sigs).forEach(([k, val]) => {
        if ((k.toLowerCase().startsWith('v(') || !k.includes('(')) && Number.isFinite(val)) {
          peakV = Math.max(peakV, Math.abs(val));
        }
      });
      if (peakV > 1e-4) liveCtrl.maxAbsV = peakV;
      updateLiveHud(timeLabel || (liveCtrl.running ? 'LIVE' : 'DC OP'), isScrub);

      const activeFlow = [];

      // 1. Color every net's wire segments, junctions, flow particles, and live voltage pill
      svg.querySelectorAll('g.spice-net').forEach((netG) => {
        const dispNet = netG.getAttribute('data-net') || '';
        const effNet = netG.getAttribute('data-effective-net') || dispNet;
        const isGnd = effNet === '0' || dispNet.toLowerCase() === 'gnd' || dispNet === '0';
        const v = lookupNetVoltage(sigs, dispNet, effNet);
        const hasV = Number.isFinite(v);
        if (hasV) netG.setAttribute('data-voltage', String(v));

        const wireColor = !liveLook
          ? (isGnd ? '#64748b' : '#38bdf8')
          : (isGnd ? '#64748b' : (hasV ? voltageToLiveColor(v, liveCtrl.maxAbsV) : '#38bdf8'));

        netG.querySelectorAll('.spice-wire-path').forEach((wp) => {
          wp.setAttribute('stroke', wireColor);
          wp.style.stroke = wireColor;
        });
        netG.querySelectorAll('.spice-junction').forEach((jc) => {
          jc.setAttribute('fill', wireColor);
          jc.style.fill = wireColor;
        });

        // Update live voltage pill badge in-place (zero DOM rebuild)
        const pill = netG.querySelector('g.spice-op-v');
        if (pill && hasV) {
          const vTxt = fmtSiAxis(v, 'V');
          const txtEl = pill.querySelector('text');
          const rectEl = pill.querySelector('rect');
          if (txtEl) txtEl.textContent = vTxt;
          if (rectEl) {
            const st = liveLook ? voltageToPillStyle(v, wireColor) : { fill: '#064e3b', stroke: '#34d399', text: '#a7f3d0' };
            rectEl.setAttribute('fill', st.fill);
            rectEl.setAttribute('stroke', st.stroke);
            if (txtEl) txtEl.setAttribute('fill', st.text);
          }
        }

        // Current-flow particle overlay (.spice-wire-flow)
        const iNet = lookupNetCurrent(nCur, dispNet, effNet);
        const absI = Math.abs(iNet);
        const flowOn = liveLook && liveCtrl.showFlow && (absI > 1e-9 || (liveCtrl.running && hasV && Math.abs(v) > 1e-3 && !isGnd));
        netG.querySelectorAll('.spice-wire-flow').forEach((fl) => {
          if (!flowOn) {
            fl.setAttribute('opacity', '0');
            return;
          }
          // Logarithmic speed mapping (1 uA .. 10 A -> 14 .. 96 px/s) so gentle mA and heavy A both look crisp
          const mag = absI > 1e-9 ? Math.max(0, Math.min(1, (Math.log10(absI) + 6) / 7)) : 0.25;
          const speed = 14 + mag * 82;
          const dir = absI > 1e-9 ? (iNet >= 0 ? 1 : -1) : (v >= 0 ? 1 : -1);
          fl.setAttribute('stroke', v < -1e-3 ? '#fef08a' : '#ffffff');
          fl.setAttribute('opacity', (0.42 + mag * 0.45).toFixed(2));
          activeFlow.push({ el: fl, velPxPerSec: speed * dir, offset: 0 });
        });
      });

      // 2. Color pins by their connected net's instantaneous voltage
      svg.querySelectorAll('circle.spice-pin[data-net]').forEach((pinEl) => {
        const dispNet = pinEl.getAttribute('data-net') || '';
        const effNet = pinEl.getAttribute('data-effective-net') || dispNet;
        const isGnd = effNet === '0' || dispNet.toLowerCase() === 'gnd';
        const v = lookupNetVoltage(sigs, dispNet, effNet);
        if (Number.isFinite(v)) {
          pinEl.setAttribute('data-voltage', String(v));
          const col = !liveLook ? '#e2e8f0' : (isGnd ? '#64748b' : voltageToLiveColor(v, liveCtrl.maxAbsV));
          pinEl.setAttribute('stroke', col);
        }
      });

      // 3. Update component branch current pills, thermal halos, FLIR cam, LED photonic glow & reactive energy gauges
      const compMap = new Map();
      if (ps && Array.isArray(ps.components)) {
        ps.components.forEach((c) => compMap.set((c.id || '').toLowerCase(), c));
      }
      const tel = telemetry !== undefined ? telemetry : liveCtrl.lastTelemetry;
      if (telemetry !== undefined) liveCtrl.lastTelemetry = telemetry;
      const telMap = new Map();
      if (tel && tel.components) {
        Object.entries(tel.components).forEach(([k, v]) => telMap.set(k.toLowerCase(), v));
      }
      const totalE = Number(tel?.total_stored_energy_j || 0);
      if (Number.isFinite(totalE) && totalE > (liveCtrl.peakEnergyJ || 1e-12)) liveCtrl.peakEnergyJ = totalE;
      const energyBadge = document.getElementById('live-energy-badge');
      if (energyBadge) energyBadge.textContent = `E: ${fmtSiAxis(totalE, 'J')}`;

      const stage = document.getElementById('schem-stage');
      if (stage) stage.classList.toggle('flir-mode', liveLook && liveCtrl.heatMode === 'flir');

      svg.querySelectorAll('g.spice-component').forEach((g) => {
        const inst = g.getAttribute('data-instance') || '';
        const key = inst.toLowerCase();
        const rec = compMap.get(key);
        const tRec = telMap.get(key);
        let curA = rec?.currentA;
        if (!Number.isFinite(curA)) {
          const ik = Object.keys(sigs).find((k) => k.toLowerCase() === `i(${key})`);
          if (ik != null) curA = sigs[ik];
        }
        if (Number.isFinite(curA)) {
          g.setAttribute('data-current', String(curA));
          const iPill = g.querySelector('g.spice-op-i text');
          if (iPill) {
            const arrow = Math.abs(curA) < 1e-12 ? '\u2022' : (curA >= 0 ? '\u2192' : '\u2190');
            iPill.textContent = `${arrow} ${fmtSiAxis(Math.abs(curA), 'A')}`;
          }
        }
        const pW = rec?.powerW ?? tRec?.power_w;
        if (Number.isFinite(pW)) g.setAttribute('data-power', String(pW));
        const over = !!(rec?.overstressed || tRec?.overstressed);
        if (over) g.setAttribute('data-overstressed', 'true'); else g.removeAttribute('data-overstressed');
        const smoke = g.querySelector('.spice-smoke-group');
        if (smoke) smoke.setAttribute('opacity', (liveLook && over) ? '0.94' : '0');

        // Thermal halo / FLIR Ironbow camera
        const showThermal = liveLook && liveCtrl.heatMode !== 'off';
        const isFlir = liveLook && liveCtrl.heatMode === 'flir';
        const halo = g.querySelector('.spice-thermal-halo');
        if (halo) halo.style.display = showThermal ? '' : 'none';
        const tBadge = g.querySelector('.spice-thermal-badge');
        const tempC = Number.isFinite(tRec?.temp_c) ? tRec.temp_c : (25 + Math.abs(pW || 0) * 65);
        if (tBadge) {
          if (isFlir) {
            tBadge.setAttribute('opacity', '1');
            const tbTxt = tBadge.querySelector('text');
            const tbRect = tBadge.querySelector('rect');
            const ic = ironbowColor(Math.min(1, (tempC - 25) / 100));
            if (tbTxt) tbTxt.textContent = `${Math.round(tempC)}°C`;
            if (tbRect) tbRect.setAttribute('stroke', ic);
          } else {
            tBadge.setAttribute('opacity', '0');
          }
        }
        if (isFlir) {
          const ic = ironbowColor(Math.min(1, Math.max(0, (tempC - 25) / 90)));
          const blurPx = Math.min(11, 4 + Math.max(0, (tempC - 25) / 12));
          g.style.filter = `drop-shadow(0 0 ${blurPx.toFixed(1)}px ${ic})`;
        } else if (showThermal && (over || (Number.isFinite(pW) && Math.abs(pW) > 1e-2))) {
          const glowCol = over ? '#ef4444' : (Math.abs(pW) > 0.25 ? '#f97316' : '#f59e0b');
          const blurPx = over ? 9 : Math.min(8, 3 + Math.log10(Math.max(1e-2, Math.abs(pW)) * 100));
          g.style.filter = `drop-shadow(0 0 ${blurPx.toFixed(1)}px ${glowCol})`;
        } else {
          g.style.filter = '';
        }

        // Photonic LED emission halo
        const ledGlow = g.querySelector('.spice-led-glow');
        if (ledGlow) {
          let lum = Number(tRec?.led_luminance);
          if (!Number.isFinite(lum) || lum === 0) {
            lum = (Number.isFinite(curA) && curA > 1e-4) ? Math.min(1, Math.max(0.08, Math.pow(curA / 0.02, 0.55))) : 0;
          }
          ledGlow.setAttribute('r', (18 + 16 * lum).toFixed(1));
          ledGlow.setAttribute('opacity', (liveLook ? 0.62 * lum : 0).toFixed(2));
        }

        // Reactive energy gauge bar (1/2 C*V^2 or 1/2 L*I^2)
        const eBg = g.querySelector('.spice-energy-bg');
        const eFill = g.querySelector('.spice-energy-fill');
        if (eBg && eFill) {
          const showE = liveLook && (liveCtrl.running || isFlir || totalE > 0);
          const eVal = Number(tRec?.energy_j || 0);
          if (showE && Number.isFinite(eVal)) {
            const norm = eVal > 1e-14 ? Math.max(0, Math.min(1, Math.sqrt(eVal / Math.max(1e-12, liveCtrl.peakEnergyJ)))) : 0;
            eBg.setAttribute('opacity', '0.88');
            eFill.setAttribute('opacity', norm > 0.01 ? '0.95' : '0');
            eFill.setAttribute('width', (44 * norm).toFixed(1));
          } else {
            eBg.setAttribute('opacity', '0');
            eFill.setAttribute('opacity', '0');
          }
        }

        // Electromechanical SPDT relay coil glow & armature blade
        const rlyBlade = g.querySelector('.spice-relay-blade');
        const rlyGlow = g.querySelector('.spice-relay-coil-glow');
        if (rlyBlade || rlyGlow) {
          let energized = tRec?.energized;
          if (typeof energized !== 'boolean') {
            const vPull = Number(g.getAttribute('data-relay-vpull') || 3.5);
            const pCp = g.querySelector('.spice-pin[data-pin="cp"]');
            const pCn = g.querySelector('.spice-pin[data-pin="cn"]');
            const vCp = Number(pCp?.getAttribute('data-voltage'));
            const vCn = Number(pCn?.getAttribute('data-voltage'));
            energized = Number.isFinite(vCp) && Number.isFinite(vCn) && Math.abs(vCp - vCn) >= vPull;
          }
          if (rlyBlade) {
            rlyBlade.setAttribute('y2', energized ? '-18' : '18');
            rlyBlade.setAttribute('stroke', energized ? '#22c55e' : '#f59e0b');
          }
          if (rlyGlow) {
            rlyGlow.setAttribute('opacity', (liveLook && energized) ? '0.35' : '0');
          }
        }

        // 7-segment LED bar illumination & hex digit tooltip
        const segEls = g.querySelectorAll('.spice-7seg-seg[data-seg]');
        if (segEls.length > 0) {
          const segs = tRec?.segments || {};
          segEls.forEach((el) => {
            const sName = el.getAttribute('data-seg') || '';
            const lum = Number(segs[sName] || 0);
            const on = liveLook && Number.isFinite(lum) && lum > 0.05;
            el.setAttribute('fill', on ? '#ef4444' : '#1e293b');
            el.setAttribute('fill-opacity', on ? (0.35 + 0.65 * Math.min(1, lum)).toFixed(2) : '1');
          });
          if (tRec?.digit) g.setAttribute('data-sevenseg-digit', tRec.digit);
          else g.removeAttribute('data-sevenseg-digit');
        }

        // Fuse filament glow & auto-trip badge
        const fuseFil = g.querySelector('.spice-fuse-filament');
        const fuseBadge = g.querySelector('.spice-fuse-badge');
        if (fuseFil) {
          const blown = (tRec?.blown === true) || g.getAttribute('data-fuse-blown') === 'true';
          const loadPct = Number(tRec?.load_pct || 0);
          fuseFil.setAttribute('stroke', blown ? '#ef4444' : (loadPct > 75 ? '#f97316' : '#fbbf24'));
          fuseFil.setAttribute('stroke-dasharray', blown ? '4 5' : 'none');
          if (fuseBadge) {
            fuseBadge.textContent = blown ? 'BLOWN' : (loadPct > 0 ? `${Math.round(loadPct)}%` : 'FUSE');
            fuseBadge.setAttribute('fill', blown ? '#ef4444' : (loadPct > 75 ? '#f97316' : '#fbbf24'));
          }
        }

        // Logic input 0/1 LED badge
        const linBadge = g.querySelector('.spice-logic-in-badge');
        const linBox = g.querySelector('.spice-logic-in-box');
        if (linBadge && linBox) {
          const hi = (tRec?.state != null) ? (Number(tRec.state) >= 0.5) : (g.getAttribute('data-logic-state') === '1');
          linBadge.textContent = hi ? '1' : '0';
          linBadge.setAttribute('fill', hi ? '#4ade80' : '#94a3b8');
          linBox.setAttribute('stroke', hi ? '#22c55e' : '#475569');
        }

        // Logic probe H/L bright LED indicator
        const prbLed = g.querySelector('.spice-logic-probe-led');
        const prbTxt = g.querySelector('.spice-logic-probe-txt');
        const prbHalo = g.querySelector('.spice-logic-probe-halo');
        if (prbLed && prbTxt) {
          const hasData = tRec && tRec.logic != null;
          const hi = hasData && Number(tRec.logic) >= 0.5;
          prbTxt.textContent = hasData ? (hi ? 'H' : 'L') : '?';
          prbLed.setAttribute('fill', hasData ? (hi ? '#15803d' : '#1e293b') : '#1e293b');
          prbLed.setAttribute('stroke', hasData ? (hi ? '#4ade80' : '#64748b') : '#64748b');
          prbTxt.setAttribute('fill', hasData ? (hi ? '#dcfce7' : '#94a3b8') : '#cbd5e1');
          if (prbHalo) prbHalo.setAttribute('opacity', (liveLook && hasData && hi) ? '0.32' : '0');
        }

        // CMOS logic gate output state halo & label
        const gateBody = g.querySelector('.spice-gate-body');
        if (gateBody && tRec && tRec.y_hi != null) {
          gateBody.setAttribute('stroke', tRec.y_hi ? '#22c55e' : '#38bdf8');
        }
      });

      liveCtrl.flowEntries = activeFlow;
      if (activeFlow.length > 0 && liveLook && liveCtrl.showFlow) {
        ensureFlowAnimator();
      }
      syncSchematicMinimapNow();
    }

    function applySchematicStaticOverlay(data) {
      if (!data) return;
      const sigs = {};
      if (data.op_voltages) {
        Object.entries(data.op_voltages).forEach(([k, v]) => {
          sigs[k.toLowerCase().startsWith('v(') ? k : `v(${k})`] = v;
        });
      }
      if (data.op_currents) {
        Object.entries(data.op_currents).forEach(([k, v]) => {
          sigs[k.toLowerCase().startsWith('i(') ? k : `i(${k})`] = v;
        });
      }
      liveCtrl.staticSignals = sigs;
      liveCtrl.staticNetCurrents = data.net_currents || {};
      liveCtrl.staticPowerSoa = data.power_soa || null;
      liveCtrl.lastTelemetry = data.live_telemetry || null;
      liveCtrl.scrubbedTimeS = null;
      if (data.power_soa) {
        liveCtrl.lastPowerSoa = data.power_soa;
        const bar = document.getElementById('power-flow-banner');
        if (bar && bar.style.display === 'flex') renderPowerFlowBanner(data.power_soa);
      }
      applyLiveLookOverlay(sigs, data.power_soa || null, data.net_currents || {}, 'DC OP', false, data.live_telemetry || null);
      if (data.series && !data.is_complex) updatePinnedScopes(sigs, data.series);
    }

    // Waveform Cursor A / Hover -> Real-time Schematic Time-Scrubbing
    window.__scrubSchematicToWaveform = function scrubSchematicToWaveform(viewer, xVal, isLocked) {
      if (liveCtrl.running) return;
      if (xVal == null || !Number.isFinite(xVal)) {
        if (liveCtrl.scrubbedTimeS !== null) {
          liveCtrl.scrubbedTimeS = null;
          applyLiveLookOverlay(liveCtrl.staticSignals, liveCtrl.staticPowerSoa, liveCtrl.staticNetCurrents, 'DC OP', false);
        }
        return;
      }
      const ds = viewer?.dataset;
      if (!ds || ds.is_complex || !Array.isArray(ds.axis) || ds.axis.length < 2 || !ds.series) return;
      const ax = ds.axis;
      let lo = 0, hi = ax.length - 1;
      while (lo < hi) {
        const mid = (lo + hi) >> 1;
        if (ax[mid] < xVal) lo = mid + 1; else hi = mid;
      }
      const idx = Math.max(0, Math.min(ax.length - 1, lo));
      const snapSigs = { ...liveCtrl.staticSignals };
      const branchI = {};
      Object.entries(ds.series).forEach(([k, arr]) => {
        if (Array.isArray(arr) && idx < arr.length && Number.isFinite(arr[idx])) {
          snapSigs[k] = arr[idx];
          const m = k.match(/^i\(([^)]+)\)$/i);
          if (m) branchI[m[1].toLowerCase()] = arr[idx];
        }
      });
      const snapNetCur = { ...liveCtrl.staticNetCurrents };
      if (Object.keys(branchI).length > 0 && currentSchem?.rootSheet?.nets) {
        const sheet = activeSheet();
        (sheet?.nets || []).forEach((net) => {
          for (const pr of (net.connectedPins || [])) {
            const ci = branchI[(pr.instanceId || '').toLowerCase()];
            if (Number.isFinite(ci)) {
              const pn = (pr.pinName || '').toLowerCase();
              const sign = (pn === 'n' || pn === '2' || pn === 'k' || pn === 's' || pn === 'e') ? -1 : 1;
              snapNetCur[net.netName] = ci * sign;
              break;
            }
          }
        });
      }
      liveCtrl.scrubbedTimeS = ax[idx];
      const unit = ds.axis_unit || 's';
      const prefix = isLocked ? 'CURSOR' : 'SCRUB';
      applyLiveLookOverlay(snapSigs, liveCtrl.staticPowerSoa, snapNetCur, `${prefix} ${fmtSiAxis(ax[idx], unit)}`, true);
    };

    // Wire Live HUD interactive controls
    document.getElementById('chk-live-look')?.addEventListener('change', () => {
      applyLiveLookOverlay(liveCtrl.lastSignals, liveCtrl.lastPowerSoa, liveCtrl.lastNetCurrents);
    });
    document.getElementById('hud-scale-mode')?.addEventListener('click', (e) => {
      liveCtrl.scaleMode = liveCtrl.scaleMode === 'log' ? 'linear' : 'log';
      e.currentTarget.textContent = liveCtrl.scaleMode === 'log' ? 'Log' : 'Lin';
      applyLiveLookOverlay(liveCtrl.lastSignals, liveCtrl.lastPowerSoa, liveCtrl.lastNetCurrents);
    });
    document.getElementById('hud-toggle-flow')?.addEventListener('click', (e) => {
      liveCtrl.showFlow = !liveCtrl.showFlow;
      e.currentTarget.classList.toggle('active', liveCtrl.showFlow);
      applyLiveLookOverlay(liveCtrl.lastSignals, liveCtrl.lastPowerSoa, liveCtrl.lastNetCurrents);
    });
    document.getElementById('hud-toggle-heat')?.addEventListener('click', (e) => {
      liveCtrl.heatMode = liveCtrl.heatMode === 'glow' ? 'flir' : (liveCtrl.heatMode === 'flir' ? 'off' : 'glow');
      liveCtrl.showHeat = liveCtrl.heatMode !== 'off';
      e.currentTarget.classList.toggle('active', liveCtrl.heatMode !== 'off');
      e.currentTarget.textContent = liveCtrl.heatMode === 'flir' ? 'FLIR Cam' : (liveCtrl.heatMode === 'glow' ? 'Heat' : 'Heat: Off');
      applyLiveLookOverlay(liveCtrl.lastSignals, liveCtrl.lastPowerSoa, liveCtrl.lastNetCurrents);
    });
    document.getElementById('hud-time-badge')?.addEventListener('click', () => {
      if (liveCtrl.scrubbedTimeS !== null && !liveCtrl.running) {
        liveCtrl.scrubbedTimeS = null;
        applyLiveLookOverlay(liveCtrl.staticSignals, liveCtrl.staticPowerSoa, liveCtrl.staticNetCurrents, 'DC OP', false);
      }
    });

    function ironbowColor(u) {
      const t = Math.max(0, Math.min(1, u));
      if (t < 0.25) return lerpRgbHex([30, 27, 75], [154, 52, 18], t / 0.25);
      if (t < 0.55) return lerpRgbHex([154, 52, 18], [249, 115, 22], (t - 0.25) / 0.30);
      if (t < 0.82) return lerpRgbHex([249, 115, 22], [250, 204, 21], (t - 0.55) / 0.27);
      return lerpRgbHex([250, 204, 21], [254, 249, 195], (t - 0.82) / 0.18);
    }

    function populateXySelectors(keys) {
      const xSel = document.getElementById('sel-xy-x');
      const ySel = document.getElementById('sel-xy-y');
      if (!xSel || !ySel || !Array.isArray(keys) || keys.length === 0) return;
      const curOpts = Array.from(xSel.options).map((o) => o.value).join('|');
      const nextOpts = keys.join('|');
      if (curOpts !== nextOpts) {
        xSel.innerHTML = ''; ySel.innerHTML = '';
        keys.forEach((k) => {
          const ox = document.createElement('option'); ox.value = k; ox.textContent = k; xSel.appendChild(ox);
          const oy = document.createElement('option'); oy.value = k; oy.textContent = k; ySel.appendChild(oy);
        });
        if (!liveCtrl.xyX || !keys.includes(liveCtrl.xyX)) liveCtrl.xyX = keys[0];
        if (!liveCtrl.xyY || !keys.includes(liveCtrl.xyY)) liveCtrl.xyY = keys[Math.min(1, keys.length - 1)];
      }
      xSel.value = liveCtrl.xyX;
      ySel.value = liveCtrl.xyY;
    }

    function drawXyPhasePortrait(canvas, xArr, yArr, xLabel, yLabel, ghostX, ghostY) {
      const ctx = canvas.getContext('2d');
      if (!ctx) return;
      const dpr = window.devicePixelRatio || 1;
      const W = canvas.clientWidth || 380;
      const H = canvas.clientHeight || 220;
      if (canvas.width !== Math.round(W * dpr) || canvas.height !== Math.round(H * dpr)) {
        canvas.width = Math.round(W * dpr); canvas.height = Math.round(H * dpr);
      }
      ctx.save();
      ctx.scale(dpr, dpr);
      ctx.fillStyle = '#020617';
      ctx.fillRect(0, 0, W, H);
      const pad = 34;
      const pw = Math.max(20, W - 2 * pad), ph = Math.max(20, H - 2 * pad);
      const n = Math.min(xArr?.length || 0, yArr?.length || 0);
      if (n < 2) {
        ctx.fillStyle = '#64748b'; ctx.font = '11px monospace'; ctx.fillText('Need >= 2 samples for XY phase portrait', pad, H / 2);
        ctx.restore(); return;
      }
      let xmin = Infinity, xmax = -Infinity, ymin = Infinity, ymax = -Infinity;
      for (let i = 0; i < n; i++) {
        if (Number.isFinite(xArr[i])) { xmin = Math.min(xmin, xArr[i]); xmax = Math.max(xmax, xArr[i]); }
        if (Number.isFinite(yArr[i])) { ymin = Math.min(ymin, yArr[i]); ymax = Math.max(ymax, yArr[i]); }
      }
      if (xmin === xmax) { xmin -= 1; xmax += 1; }
      if (ymin === ymax) { ymin -= 1; ymax += 1; }
      const mx = (xmax - xmin) * 0.08, my = (ymax - ymin) * 0.08;
      xmin -= mx; xmax += mx; ymin -= my; ymax += my;
      const mapX = (v) => pad + ((v - xmin) / (xmax - xmin)) * pw;
      const mapY = (v) => H - pad - ((v - ymin) / (ymax - ymin)) * ph;

      // Grid & zero axes
      ctx.strokeStyle = 'rgba(51,65,85,0.45)'; ctx.lineWidth = 1;
      for (let g = 0; g <= 4; g++) {
        const gx = pad + (pw * g) / 4, gy = pad + (ph * g) / 4;
        ctx.beginPath(); ctx.moveTo(gx, pad); ctx.lineTo(gx, H - pad); ctx.stroke();
        ctx.beginPath(); ctx.moveTo(pad, gy); ctx.lineTo(W - pad, gy); ctx.stroke();
      }
      if (xmin < 0 && xmax > 0) { ctx.strokeStyle = 'rgba(148,163,184,0.45)'; ctx.beginPath(); ctx.moveTo(mapX(0), pad); ctx.lineTo(mapX(0), H - pad); ctx.stroke(); }
      if (ymin < 0 && ymax > 0) { ctx.strokeStyle = 'rgba(148,163,184,0.45)'; ctx.beginPath(); ctx.moveTo(pad, mapY(0)); ctx.lineTo(W - pad, mapY(0)); ctx.stroke(); }

      // Optional dashed ghost portrait
      if (Array.isArray(ghostX) && Array.isArray(ghostY) && Math.min(ghostX.length, ghostY.length) > 1) {
        ctx.save(); ctx.setLineDash([4, 4]); ctx.strokeStyle = 'rgba(248,250,252,0.28)'; ctx.lineWidth = 1.4;
        ctx.beginPath();
        for (let i = 0; i < Math.min(ghostX.length, ghostY.length); i++) {
          const px = mapX(ghostX[i]), py = mapY(ghostY[i]);
          if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
        }
        ctx.stroke(); ctx.restore();
      }

      // Fading phosphor trail
      for (let i = 1; i < n; i++) {
        const age = i / (n - 1);
        ctx.strokeStyle = age > 0.85
          ? `rgba(224,242,254,${(0.55 + 0.45 * age).toFixed(2)})`
          : `rgba(56,189,248,${(0.12 + 0.72 * age).toFixed(2)})`;
        ctx.lineWidth = 1.1 + 1.4 * age;
        ctx.beginPath();
        ctx.moveTo(mapX(xArr[i - 1]), mapY(yArr[i - 1]));
        ctx.lineTo(mapX(xArr[i]), mapY(yArr[i]));
        ctx.stroke();
      }
      // Glowing live head dot
      const hx = mapX(xArr[n - 1]), hy = mapY(yArr[n - 1]);
      ctx.fillStyle = 'rgba(56,189,248,0.35)'; ctx.beginPath(); ctx.arc(hx, hy, 7, 0, Math.PI * 2); ctx.fill();
      ctx.fillStyle = '#e0f2fe'; ctx.beginPath(); ctx.arc(hx, hy, 3, 0, Math.PI * 2); ctx.fill();
      ctx.fillStyle = '#94a3b8'; ctx.font = '10px monospace';
      ctx.fillText(`X: ${xLabel} (${fmtSiAxis(xArr[n - 1], 'V')})`, pad, H - 10);
      ctx.fillText(`Y: ${yLabel} (${fmtSiAxis(yArr[n - 1], 'V')})`, pad, 16);
      ctx.restore();
    }

    function drawGhostOverlay(canvas, axis, seriesMap, sigKeys, ghostAxis, ghostSeries) {
      const ctx = canvas.getContext('2d');
      if (!ctx || !axis?.length || !ghostAxis?.length) return;
      const dpr = window.devicePixelRatio || 1;
      const W = canvas.clientWidth || 380, H = canvas.clientHeight || 220;
      const pad = 42, pw = Math.max(20, W - pad - 18), ph = Math.max(20, H - 46);
      let ymin = Infinity, ymax = -Infinity;
      sigKeys.forEach((k) => (seriesMap[k] || []).forEach((v) => { if (Number.isFinite(v)) { ymin = Math.min(ymin, v); ymax = Math.max(ymax, v); } }));
      if (!Number.isFinite(ymin) || ymin === ymax) return;
      const gLen = ghostAxis.length;
      const xMin = ghostAxis[0], xMax = ghostAxis[gLen - 1] || (xMin + 1);
      ctx.save(); ctx.scale(dpr, dpr); ctx.setLineDash([5, 4]); ctx.lineWidth = 1.3;
      sigKeys.forEach((k, idx) => {
        const arr = ghostSeries[k];
        if (!Array.isArray(arr) || arr.length < 2) return;
        ctx.strokeStyle = idx === 0 ? 'rgba(250,204,21,0.55)' : 'rgba(226,232,240,0.38)';
        ctx.beginPath();
        for (let i = 0; i < Math.min(gLen, arr.length); i++) {
          const px = pad + ((ghostAxis[i] - xMin) / Math.max(1e-30, xMax - xMin)) * pw;
          const py = 18 + (1 - (arr[i] - ymin) / Math.max(1e-30, ymax - ymin)) * ph;
          if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
        }
        ctx.stroke();
      });
      ctx.restore();
    }

    function spawnOrTogglePinnedScope(netName, forceOpen) {
      const layer = document.getElementById('pinned-scopes-layer');
      if (!layer || !netName) return;
      const key = netName.toLowerCase();
      if (liveCtrl.pinnedScopes.has(key)) {
        if (!forceOpen) {
          liveCtrl.pinnedScopes.get(key).el.remove();
          liveCtrl.pinnedScopes.delete(key);
        }
        return;
      }
      const card = document.createElement('div');
      card.className = 'pinned-scope';
      const idx = liveCtrl.pinnedScopes.size;
      card.style.left = `${16 + (idx % 3) * 165}px`;
      card.style.top = `${48 + Math.floor(idx / 3) * 86}px`;
      card.innerHTML = `<div class="ps-head"><span>v(${netName})</span><button class="ps-close" title="Unpin">&times;</button></div><div class="ps-val">--</div><svg viewBox="0 0 144 34" width="144" height="34"><polyline class="ps-line" fill="none" stroke="#38bdf8" stroke-width="1.6" points="" /></svg><div class="ps-pp">Vpp --</div>`;
      card.querySelector('.ps-close').addEventListener('click', () => { card.remove(); liveCtrl.pinnedScopes.delete(key); });
      let drag = false, dx = 0, dy = 0;
      card.querySelector('.ps-head').addEventListener('pointerdown', (e) => {
        if (e.target.classList.contains('ps-close')) return;
        drag = true; dx = e.clientX - card.offsetLeft; dy = e.clientY - card.offsetTop;
        card.setPointerCapture?.(e.pointerId);
      });
      card.addEventListener('pointermove', (e) => {
        if (!drag) return;
        card.style.left = Math.max(4, e.clientX - dx) + 'px';
        card.style.top = Math.max(36, e.clientY - dy) + 'px';
      });
      card.addEventListener('pointerup', () => { drag = false; });
      layer.appendChild(card);
      liveCtrl.pinnedScopes.set(key, { netName, el: card });
      updatePinnedScopes(liveCtrl.lastSignals, liveCtrl.rollSeries || lastSchemResult?.series || {});
    }

    function updatePinnedScopes(sigs, seriesMap) {
      if (!liveCtrl.pinnedScopes || liveCtrl.pinnedScopes.size === 0) return;
      liveCtrl.pinnedScopes.forEach(({ netName, el }, key) => {
        const v = lookupNetVoltage(sigs || {}, netName, netName);
        const col = Number.isFinite(v) ? voltageToLiveColor(v, liveCtrl.maxAbsV) : '#38bdf8';
        const valEl = el.querySelector('.ps-val');
        if (valEl) { valEl.textContent = Number.isFinite(v) ? fmtSiAxis(v, 'V') : '--'; valEl.style.color = col; }
        const sKey = Object.keys(seriesMap || {}).find((k) => k.toLowerCase() === `v(${key})`);
        const arr = sKey ? seriesMap[sKey] : null;
        if (Array.isArray(arr) && arr.length > 1) {
          const tail = arr.slice(-90);
          let mn = Infinity, mx = -Infinity;
          for (let i = 0; i < tail.length; i++) { mn = Math.min(mn, tail[i]); mx = Math.max(mx, tail[i]); }
          const span = Math.max(1e-6, mx - mn);
          const pts = tail.map((y, i) => `${((i / (tail.length - 1)) * 144).toFixed(1)},${(31 - ((y - mn) / span) * 28).toFixed(1)}`).join(' ');
          const pl = el.querySelector('.ps-line');
          if (pl) { pl.setAttribute('points', pts); pl.setAttribute('stroke', col); }
          const ppEl = el.querySelector('.ps-pp');
          if (ppEl) ppEl.textContent = `Vpp ${fmtSiAxis(mx - mn, 'V')}`;
        }
      });
    }

    function updateNotesChip(notes) {
      liveCtrl.notes = (notes || []).filter(Boolean);
      const chip = document.getElementById('schem-notes-chip');
      if (!chip) return;
      if (liveCtrl.notes.length === 0) {
        chip.style.display = 'none';
        return;
      }
      chip.style.display = 'inline-flex';
      chip.textContent = `Notes (${liveCtrl.notes.length})`;
      chip.title = liveCtrl.notes.join('\n');
    }

    function renderPowerFlowBanner(ps) {
      liveCtrl.lastPowerSoa = ps;
      const bar = document.getElementById('power-flow-banner');
      if (!bar || !ps) return;
      const soaCount = (ps.diagnostics || []).length;
      const soaBadge = soaCount > 0
        ? `<span style="color:#f87171;font-weight:700">SOA Warnings: ${soaCount}</span>`
        : `<span style="color:#4ade80;font-weight:700">SOA OK</span>`;
      bar.innerHTML =
        `<b>Power Flow:</b>` +
        `<span>Sourced: <b>${fmtSiAxis(ps.totalSourcedW || 0, 'W')}</b></span>` +
        `<span>Dissipated: <b>${fmtSiAxis(ps.totalDissipatedW || 0, 'W')}</b></span>` +
        `<span>Reactive: <b>${fmtSiAxis(ps.netReactiveW || 0, 'W')}</b></span>` +
        `<span>Balance Err: <b>${fmtSiAxis(ps.balanceErrorW || 0, 'W')}</b></span>` +
        `<span>Efficiency: <b>${(ps.efficiencyPct || 0).toFixed(1)}%</b></span>` +
        soaBadge;
      if (soaCount > 0) {
        updateNotesChip([...liveCtrl.notes.filter((n) => !n.startsWith('SOA:')), ...ps.diagnostics.map((d) => `SOA: ${d.message}`)]);
      }
    }

    function syncLiveFgSources() {
      const sel = document.getElementById('live-fg-src');
      if (!sel) return;
      const sheet = activeSheet();
      const sources = (sheet?.components || []).filter((c) => c.deviceKindId === 'spice.vsrc' || c.deviceKindId === 'spice.isrc');
      const prev = sel.value;
      sel.innerHTML = '';
      sources.forEach((s) => {
        const opt = document.createElement('option');
        opt.value = s.instanceId;
        opt.textContent = s.instanceId;
        sel.appendChild(opt);
      });
      if (sources.some((s) => s.instanceId === prev)) sel.value = prev;
      loadLiveFgFromSource();
    }

    function loadLiveFgFromSource() {
      const sel = document.getElementById('live-fg-src');
      const waveEl = document.getElementById('live-fg-wave');
      const ampEl = document.getElementById('live-fg-amp');
      const freqEl = document.getElementById('live-fg-freq');
      const readEl = document.getElementById('live-fg-readout');
      if (!sel || !waveEl || !ampEl || !freqEl) return;
      const comp = activeSheet()?.components?.find((c) => c.instanceId === sel.value);
      if (!comp) return;
      const p = comp.parameters || {};
      let wave = 'dc';
      let amp = p.dc_volts ?? p.dc_amps ?? 5.0;
      let freq = 1000.0;
      if (p.sin_freq_hz > 0) { wave = 'sin'; amp = p.sin_amp ?? 1.0; freq = p.sin_freq_hz; }
      else if (p.pulse_v2 !== undefined) { wave = 'pulse'; amp = p.pulse_v2; freq = p.pulse_per > 0 ? (1.0 / p.pulse_per) : 1000.0; }
      waveEl.value = wave;
      ampEl.value = String(Math.max(0.1, Math.min(24, Math.abs(amp) || 5.0)));
      freqEl.value = String(Math.max(1, Math.min(5, Math.log10(Math.max(10, freq)))));
      if (readEl) readEl.textContent = `${wave.toUpperCase()} ${Number(ampEl.value).toFixed(1)} · ${fmtSiAxis(Math.pow(10, Number(freqEl.value)), 'Hz')}`;
    }

    function applyLiveFgToSource() {
      const sel = document.getElementById('live-fg-src');
      const waveEl = document.getElementById('live-fg-wave');
      const ampEl = document.getElementById('live-fg-amp');
      const freqEl = document.getElementById('live-fg-freq');
      const readEl = document.getElementById('live-fg-readout');
      if (!sel || !waveEl || !ampEl || !freqEl) return;
      const comp = activeSheet()?.components?.find((c) => c.instanceId === sel.value);
      if (!comp) return;
      const p = comp.parameters = comp.parameters || {};
      const isV = comp.deviceKindId === 'spice.vsrc';
      const wave = waveEl.value;
      const amp = Number(ampEl.value);
      const freq = Math.pow(10, Number(freqEl.value));
      const per = 1.0 / Math.max(1.0, freq);
      if (wave === 'dc') {
        delete p.sin_freq_hz; delete p.sin_amp; delete p.sin_offset;
        delete p.pulse_v1; delete p.pulse_v2; delete p.pulse_per; delete p.pulse_pw; delete p.pulse_tr; delete p.pulse_tf; delete p.pulse_td;
        if (isV) p.dc_volts = amp; else p.dc_amps = amp;
      } else if (wave === 'sin') {
        delete p.pulse_v1; delete p.pulse_v2; delete p.pulse_per; delete p.pulse_pw; delete p.pulse_tr; delete p.pulse_tf; delete p.pulse_td;
        p.sin_offset = 0; p.sin_amp = amp; p.sin_freq_hz = freq;
        if (isV) p.dc_volts = 0; else p.dc_amps = 0;
      } else {
        delete p.sin_freq_hz; delete p.sin_amp; delete p.sin_offset;
        p.pulse_v1 = 0; p.pulse_v2 = amp; p.pulse_td = 0;
        p.pulse_tr = Math.max(1e-9, per * 0.005); p.pulse_tf = Math.max(1e-9, per * 0.005);
        p.pulse_pw = per * 0.5; p.pulse_per = per;
      }
      if (readEl) readEl.textContent = `${wave.toUpperCase()} ${amp.toFixed(1)} · ${fmtSiAxis(freq, 'Hz')}`;
      if (liveCtrl.running) {
        hotSwapLiveIfRunning();
      } else {
        refreshAllSchematicViews();
      }
    }

    function refreshSnapDropdown() {
      const sel = document.getElementById('sel-live-snaps');
      if (!sel) return;
      sel.innerHTML = '';
      if (liveCtrl.snapshots.length === 0) {
        const o = document.createElement('option'); o.value = ''; o.textContent = '(no snapshots)'; sel.appendChild(o); return;
      }
      liveCtrl.snapshots.forEach((s) => {
        const o = document.createElement('option');
        o.value = s.snapshot_id;
        o.textContent = `${s.label} (${fmtSiAxis(s.time_s, 's')})`;
        sel.appendChild(o);
      });
      sel.value = liveCtrl.snapshots[liveCtrl.snapshots.length - 1].snapshot_id;
    }

    function applyEdgeTrigger(axis, seriesMap, sigKeys, mode) {
      if (mode === 'off' || !axis || axis.length < 16 || sigKeys.length === 0) {
        return { axis, series: seriesMap, triggered: false, level: 0 };
      }
      const trigArr = seriesMap[sigKeys[0]];
      if (!Array.isArray(trigArr) || trigArr.length < 16) {
        return { axis, series: seriesMap, triggered: false, level: 0 };
      }
      let mn = Infinity, mx = -Infinity;
      for (let i = 0; i < trigArr.length; i++) {
        if (Number.isFinite(trigArr[i])) { mn = Math.min(mn, trigArr[i]); mx = Math.max(mx, trigArr[i]); }
      }
      if (!Number.isFinite(mn) || (mx - mn) < 1e-6) {
        return { axis, series: seriesMap, triggered: false, level: 0 };
      }
      const level = 0.5 * (mn + mx);
      const winLen = Math.min(Math.floor(axis.length * 0.65), axis.length - 4);
      const searchStart = Math.max(1, axis.length - winLen - 1);
      let trigIdx = -1;
      for (let i = searchStart; i >= 1; i--) {
        const a = trigArr[i - 1], b = trigArr[i];
        if (mode === 'rise' && a <= level && b > level) { trigIdx = i; break; }
        if (mode === 'fall' && a >= level && b < level) { trigIdx = i; break; }
      }
      if (trigIdx < 0) return { axis, series: seriesMap, triggered: false, level };
      const endIdx = Math.min(axis.length, trigIdx + winLen);
      const t0 = axis[trigIdx];
      const outAxis = axis.slice(trigIdx, endIdx).map((t) => t - t0);
      const outSeries = {};
      sigKeys.forEach((k) => {
        if (Array.isArray(seriesMap[k])) outSeries[k] = seriesMap[k].slice(trigIdx, endIdx);
      });
      return { axis: outAxis, series: outSeries, triggered: true, level };
    }

    function drawLiveSpectrum(canvas, spec, sigLabel) {
      const ctx = canvas.getContext('2d');
      if (!ctx) return;
      const dpr = window.devicePixelRatio || 1;
      const W = canvas.clientWidth || 380, H = canvas.clientHeight || 220;
      if (canvas.width !== Math.round(W * dpr) || canvas.height !== Math.round(H * dpr)) {
        canvas.width = Math.round(W * dpr);
        canvas.height = Math.round(H * dpr);
      }
      ctx.save();
      ctx.scale(dpr, dpr);
      ctx.fillStyle = '#020617';
      ctx.fillRect(0, 0, W, H);
      const padL = 44, padR = 16, padT = 26, padB = 28;
      const pw = Math.max(20, W - padL - padR), ph = Math.max(20, H - padT - padB);
      if (!spec || !Array.isArray(spec.freqs_hz) || spec.freqs_hz.length < 4) {
        ctx.fillStyle = '#64748b'; ctx.font = '11px monospace';
        ctx.fillText('Collecting live samples for Real-Time FFT Spectrum...', padL, H / 2);
        ctx.restore();
        return;
      }
      const freqs = spec.freqs_hz, db = spec.mag_db;
      const n = freqs.length;
      const fMax = Math.max(1.0, freqs[n - 1]);
      const dbMin = -90.0, dbMax = Math.max(10.0, Math.ceil((spec.fundamental_db || 0) / 10) * 10 + 10);
      const mapX = (f) => padL + (f / fMax) * pw;
      const mapY = (v) => padT + (1.0 - Math.max(0, Math.min(1, (v - dbMin) / (dbMax - dbMin)))) * ph;

      // Grid
      ctx.strokeStyle = 'rgba(51,65,85,0.45)'; ctx.lineWidth = 1;
      for (let g = 0; g <= 4; g++) {
        const gy = padT + (ph * g) / 4;
        ctx.beginPath(); ctx.moveTo(padL, gy); ctx.lineTo(W - padR, gy); ctx.stroke();
        const lv = dbMax - ((dbMax - dbMin) * g) / 4;
        ctx.fillStyle = '#64748b'; ctx.font = '9px monospace';
        ctx.fillText(`${lv.toFixed(0)}dB`, 4, gy + 3);
      }

      // Filled spectrum area + crisp trace
      ctx.beginPath();
      ctx.moveTo(mapX(freqs[1]), padT + ph);
      for (let i = 1; i < n; i++) ctx.lineTo(mapX(freqs[i]), mapY(db[i]));
      ctx.lineTo(mapX(freqs[n - 1]), padT + ph);
      ctx.closePath();
      const grad = ctx.createLinearGradient(0, padT, 0, padT + ph);
      grad.addColorStop(0, 'rgba(56,189,248,0.42)');
      grad.addColorStop(1, 'rgba(56,189,248,0.03)');
      ctx.fillStyle = grad; ctx.fill();

      ctx.beginPath();
      for (let i = 1; i < n; i++) {
        const px = mapX(freqs[i]), py = mapY(db[i]);
        if (i === 1) ctx.moveTo(px, py); else ctx.lineTo(px, py);
      }
      ctx.strokeStyle = '#38bdf8'; ctx.lineWidth = 1.6; ctx.stroke();

      // Peak harmonic markers (f0, 2f0, 3f0...)
      (spec.harmonics || []).slice(0, 5).forEach((h) => {
        const hx = mapX(h.freq_hz), hy = mapY(h.mag_db);
        ctx.fillStyle = h.order === 1 ? '#fbbf24' : '#f472b6';
        ctx.beginPath(); ctx.arc(hx, hy, h.order === 1 ? 4 : 2.8, 0, Math.PI * 2); ctx.fill();
        ctx.font = '9px monospace';
        ctx.fillText(h.order === 1 ? 'f0' : `${h.order}f`, hx + 4, Math.max(padT + 9, hy - 3));
      });

      // Header HUD readout (f0 + THD%)
      ctx.fillStyle = '#e2e8f0'; ctx.font = 'bold 10.5px monospace';
      ctx.fillText(`LIVE FFT [${sigLabel}]  f0: ${fmtSiAxis(spec.fundamental_hz || 0, 'Hz')}  THD: ${(spec.thd_pct ?? 0).toFixed(2)}%`, padL, 15);
      ctx.fillStyle = '#94a3b8'; ctx.font = '9.5px monospace';
      ctx.fillText('0 Hz', padL, H - 8);
      ctx.fillText(fmtSiAxis(fMax, 'Hz'), W - padR - 46, H - 8);
      ctx.restore();
    }

    async function refreshLiveSpectrum() {
      if (!liveCtrl.liveFftMode && !liveCtrl.waterfallMode) return;
      const sigKeys = Object.keys(liveCtrl.rollSeries || {}).filter((k) => k.toLowerCase().startsWith('v('));
      if (sigKeys.length === 0 || (liveCtrl.rollAxis || []).length < 16) return;
      const key = sigKeys.find((k) => k.toLowerCase() === 'v(out)') || sigKeys[0];
      try {
        const resp = await fetch('/api/live/spectrum', {
          method: 'POST', headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ axis: liveCtrl.rollAxis, values: liveCtrl.rollSeries[key] })
        });
        if (resp.ok) {
          liveCtrl.lastSpectrum = await resp.json();
          liveCtrl.lastSpectrumSig = key;
          if (Array.isArray(liveCtrl.lastSpectrum?.mag_db) && liveCtrl.lastSpectrum.mag_db.length > 0) {
            liveCtrl.waterfallHistory.push(liveCtrl.lastSpectrum.mag_db.slice());
            if (liveCtrl.waterfallHistory.length > 72) {
              liveCtrl.waterfallHistory.splice(0, liveCtrl.waterfallHistory.length - 72);
            }
          }
          renderLiveCanvasFrame();
        }
      } catch {}
    }

    function scheduleLiveBodeRefresh() {
      if (!liveCtrl.bodeMode) return;
      if (liveCtrl.bodeTimer) clearTimeout(liveCtrl.bodeTimer);
      liveCtrl.bodeTimer = setTimeout(() => {
        liveCtrl.bodeTimer = null;
        runLiveBodeAnalysis();
      }, 140);
    }

    async function runLiveBodeAnalysis() {
      if (!currentSchem) return;
      try {
        const resp = await fetch('/api/schematic/bode-live', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ document: currentSchem, fStart: 10, fStop: 1e6, pointsPerDec: 28 })
        });
        const data = await resp.json();
        if (!resp.ok || !data.ok) throw new Error(data.error || 'bode-live failed');
        liveCtrl.bodeData = data;
        const bar = document.getElementById('bode-kpi-bar');
        if (bar) {
          bar.style.display = 'flex';
          const m = data.metrics || {};
          const badge = (lbl, val) => `<span class="ld-badge">${lbl}: <b>${val}</b></span>`;
          const fFmt = (v) => (Number.isFinite(v) && v > 0 ? fmtSiAxis(v, 'Hz') : '--');
          const dbFmt = (v) => (Number.isFinite(v) ? `${v.toFixed(1)} dB` : '--');
          const dgFmt = (v) => (Number.isFinite(v) ? `${v.toFixed(1)}°` : '--');
          bar.innerHTML =
            badge('Sig', data.signal || 'v(out)') +
            badge('DC', dbFmt(m.dc_gain_db)) +
            badge('-3dB f_c', fFmt(m.cutoff_3db_hz)) +
            badge('Peak f_0', `${fFmt(m.peak_freq_hz)} (${dbFmt(m.peak_gain_db)})`) +
            badge('f_t(0dB)', fFmt(m.unity_gain_hz)) +
            badge('PM', dgFmt(m.phase_margin_deg)) +
            badge('GM', dbFmt(m.gain_margin_db));
        }
        renderLiveCanvasFrame();
      } catch (err) {
        updateNotesChip([`Bode error: ${err.message}`]);
      }
    }

    function drawLiveBodePlot(canvas, bode) {
      const ctx = canvas.getContext('2d');
      if (!ctx) return;
      const dpr = window.devicePixelRatio || 1;
      const W = canvas.clientWidth || 700;
      const H = canvas.clientHeight || 230;
      if (canvas.width !== Math.round(W * dpr) || canvas.height !== Math.round(H * dpr)) {
        canvas.width = Math.round(W * dpr); canvas.height = Math.round(H * dpr);
      }
      ctx.save();
      ctx.scale(dpr, dpr);
      ctx.fillStyle = '#020617';
      ctx.fillRect(0, 0, W, H);

      const freqs = bode?.frequencies_hz || [];
      const mag = bode?.mag_db || [];
      const ph = bode?.phase_deg || [];
      const n = Math.min(freqs.length, mag.length);
      if (n < 2) {
        ctx.fillStyle = '#94a3b8'; ctx.font = '11px monospace';
        ctx.fillText('Running C++26 AC Bode sweep...', 20, H / 2);
        ctx.restore();
        return;
      }

      const padL = 52, padR = 14, padT = 14, padB = 22, gap = 12;
      const pw = Math.max(40, W - padL - padR);
      const totalH = Math.max(60, H - padT - padB - gap);
      const hMag = Math.round(totalH * 0.58);
      const hPh = Math.max(24, totalH - hMag);
      const yMag0 = padT, yPh0 = padT + hMag + gap;

      const lfMin = Math.log10(Math.max(1e-6, freqs[0]));
      const lfMax = Math.log10(Math.max(freqs[0] * 10, freqs[n - 1]));
      const mapX = (f) => padL + ((Math.log10(Math.max(1e-6, f)) - lfMin) / Math.max(1e-6, lfMax - lfMin)) * pw;

      let mMin = Infinity, mMax = -Infinity;
      let pMin = Infinity, pMax = -Infinity;
      for (let i = 0; i < n; i++) {
        if (Number.isFinite(mag[i])) { mMin = Math.min(mMin, mag[i]); mMax = Math.max(mMax, mag[i]); }
        if (i < ph.length && Number.isFinite(ph[i])) { pMin = Math.min(pMin, ph[i]); pMax = Math.max(pMax, ph[i]); }
      }
      if (!Number.isFinite(mMin)) { mMin = -40; mMax = 10; }
      if (mMax - mMin < 6) { mMin -= 3; mMax += 3; }
      const mPad = (mMax - mMin) * 0.1; mMin -= mPad; mMax += mPad;
      if (!Number.isFinite(pMin)) { pMin = -180; pMax = 10; }
      if (pMax - pMin < 20) { pMin -= 10; pMax += 10; }
      const pPad = (pMax - pMin) * 0.1; pMin -= pPad; pMax += pPad;

      const mapM = (v) => yMag0 + hMag - ((v - mMin) / (mMax - mMin)) * hMag;
      const mapP = (v) => yPh0 + hPh - ((v - pMin) / (pMax - pMin)) * hPh;

      // Log decade vertical grid
      ctx.strokeStyle = 'rgba(51,65,85,0.45)';
      ctx.lineWidth = 1;
      ctx.font = '10px monospace';
      ctx.fillStyle = '#94a3b8';
      const dStart = Math.ceil(lfMin), dEnd = Math.floor(lfMax);
      for (let d = dStart; d <= dEnd; d++) {
        const f = Math.pow(10, d);
        const gx = mapX(f);
        ctx.beginPath(); ctx.moveTo(gx, yMag0); ctx.lineTo(gx, yMag0 + hMag); ctx.stroke();
        ctx.beginPath(); ctx.moveTo(gx, yPh0); ctx.lineTo(gx, yPh0 + hPh); ctx.stroke();
        ctx.textAlign = 'center';
        ctx.fillText(fmtSiAxis(f, 'Hz'), gx, H - 6);
      }

      // Panel borders
      ctx.strokeStyle = 'rgba(71,85,105,0.8)';
      ctx.strokeRect(padL, yMag0, pw, hMag);
      ctx.strokeRect(padL, yPh0, pw, hPh);

      // Reference dashed lines (0 dB, -3 dB from ref, -180 deg)
      ctx.setLineDash([4, 4]);
      if (0 >= mMin && 0 <= mMax) {
        ctx.strokeStyle = 'rgba(148,163,184,0.5)';
        ctx.beginPath(); ctx.moveTo(padL, mapM(0)); ctx.lineTo(padL + pw, mapM(0)); ctx.stroke();
      }
      const mInfo = bode.metrics || {};
      const refDb = (Number.isFinite(mInfo.peak_gain_db) && mInfo.peak_gain_db > (mInfo.dc_gain_db ?? 0) + 3) ? mInfo.peak_gain_db : mInfo.dc_gain_db;
      if (Number.isFinite(refDb) && (refDb - 3) >= mMin && (refDb - 3) <= mMax) {
        ctx.strokeStyle = 'rgba(34,211,238,0.55)';
        ctx.beginPath(); ctx.moveTo(padL, mapM(refDb - 3)); ctx.lineTo(padL + pw, mapM(refDb - 3)); ctx.stroke();
      }
      if (-180 >= pMin && -180 <= pMax) {
        ctx.strokeStyle = 'rgba(244,63,94,0.55)';
        ctx.beginPath(); ctx.moveTo(padL, mapP(-180)); ctx.lineTo(padL + pw, mapP(-180)); ctx.stroke();
      }
      ctx.setLineDash([]);

      // Magnitude curve (dB)
      ctx.strokeStyle = '#38bdf8';
      ctx.lineWidth = 2;
      ctx.beginPath();
      for (let i = 0; i < n; i++) {
        const x = mapX(freqs[i]), y = mapM(mag[i]);
        if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
      }
      ctx.stroke();

      // Glowing markers for f_c and peak f_0
      if (Number.isFinite(mInfo.cutoff_3db_hz) && Number.isFinite(refDb)) {
        ctx.fillStyle = '#22d3ee';
        ctx.beginPath(); ctx.arc(mapX(mInfo.cutoff_3db_hz), mapM(refDb - 3), 4, 0, Math.PI * 2); ctx.fill();
      }
      if (Number.isFinite(mInfo.peak_freq_hz) && Number.isFinite(mInfo.peak_gain_db)) {
        ctx.fillStyle = '#f59e0b';
        ctx.beginPath(); ctx.arc(mapX(mInfo.peak_freq_hz), mapM(mInfo.peak_gain_db), 4, 0, Math.PI * 2); ctx.fill();
      }

      // Phase curve (deg)
      if (ph.length >= 2) {
        ctx.strokeStyle = '#f59e0b';
        ctx.lineWidth = 1.8;
        ctx.beginPath();
        for (let i = 0; i < Math.min(n, ph.length); i++) {
          const x = mapX(freqs[i]), y = mapP(ph[i]);
          if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
        }
        ctx.stroke();
      }

      // Axis labels
      ctx.fillStyle = '#cbd5e1'; ctx.textAlign = 'right';
      ctx.fillText(`${mMax.toFixed(0)}dB`, padL - 5, yMag0 + 10);
      ctx.fillText(`${mMin.toFixed(0)}dB`, padL - 5, yMag0 + hMag);
      ctx.fillText(`${pMax.toFixed(0)}°`, padL - 5, yPh0 + 10);
      ctx.fillText(`${pMin.toFixed(0)}°`, padL - 5, yPh0 + hPh);
      ctx.textAlign = 'left'; ctx.fillStyle = '#38bdf8';
      ctx.fillText(`MAG |${bode.signal || 'v(out)'}| (dB)`, padL + 6, yMag0 + 12);
      ctx.fillStyle = '#f59e0b';
      ctx.fillText('PHASE (°)', padL + 6, yPh0 + 12);
      ctx.restore();
    }

    function drawScopeCursors(canvas, axis, series, sigKey) {
      if (!axis || axis.length < 2 || !sigKey || !series || !series[sigKey]) return;
      const yArr = series[sigKey];
      const n = Math.min(axis.length, yArr.length);
      if (n < 2) return;
      const ctx = canvas.getContext('2d');
      if (!ctx) return;
      const dpr = window.devicePixelRatio || 1;
      const W = canvas.clientWidth || 700;
      const H = canvas.clientHeight || 230;
      const padL = 52, padR = 14, padT = 16, padB = 24;
      const pw = Math.max(20, W - padL - padR);
      const ph = Math.max(20, H - padT - padB);

      const sampleAt = (frac) => {
        const f = Math.max(0, Math.min(1, frac));
        const pos = f * (n - 1);
        const i0 = Math.floor(pos);
        const i1 = Math.min(n - 1, i0 + 1);
        const a = pos - i0;
        return { t: axis[i0] + a * (axis[i1] - axis[i0]), v: yArr[i0] + a * (yArr[i1] - yArr[i0]), x: padL + f * pw };
      };
      const c1 = sampleAt(liveCtrl.cursor1Frac ?? 0.25);
      const c2 = sampleAt(liveCtrl.cursor2Frac ?? 0.72);

      let yMin = Infinity, yMax = -Infinity;
      for (let i = 0; i < n; i++) {
        if (Number.isFinite(yArr[i])) { yMin = Math.min(yMin, yArr[i]); yMax = Math.max(yMax, yArr[i]); }
      }
      if (!Number.isFinite(yMin) || yMax === yMin) { yMin = -1; yMax = 1; }
      const mapY = (v) => padT + ph - ((v - yMin) / (yMax - yMin)) * ph;

      ctx.save();
      ctx.scale(dpr, dpr);
      [[c1, '#f59e0b', 'C1'], [c2, '#22d3ee', 'C2']].forEach(([c, col, lbl]) => {
        ctx.strokeStyle = col; ctx.lineWidth = 1.4; ctx.setLineDash([4, 3]);
        ctx.beginPath(); ctx.moveTo(c.x, padT); ctx.lineTo(c.x, padT + ph); ctx.stroke();
        ctx.setLineDash([]);
        ctx.fillStyle = col;
        ctx.fillRect(c.x - 12, 2, 24, 13);
        ctx.fillStyle = '#020617'; ctx.font = 'bold 9px monospace'; ctx.textAlign = 'center';
        ctx.fillText(lbl, c.x, 12);
        const cy = mapY(c.v);
        if (cy >= padT && cy <= padT + ph) {
          ctx.fillStyle = col;
          ctx.beginPath(); ctx.arc(c.x, cy, 4, 0, Math.PI * 2); ctx.fill();
        }
      });
      ctx.restore();

      const dt = Math.abs(c2.t - c1.t);
      const dv = c2.v - c1.v;
      const freq = dt > 1e-12 ? (1.0 / dt) : 0;
      const slew = dt > 1e-12 ? (dv / dt) : 0;
      const bar = document.getElementById('cursor-readout-bar');
      if (bar) {
        bar.style.display = 'flex';
        bar.innerHTML =
          `<span class="ld-badge" style="color:#fcd34d">C1: ${fmtSiAxis(c1.t, 's')} / ${fmtSiAxis(c1.v, 'V')}</span>` +
          `<span class="ld-badge" style="color:#67e8f9">C2: ${fmtSiAxis(c2.t, 's')} / ${fmtSiAxis(c2.v, 'V')}</span>` +
          `<span class="ld-badge">&Delta;t: <b>${fmtSiAxis(dt, 's')}</b></span>` +
          `<span class="ld-badge">1/&Delta;t: <b>${freq > 0 ? fmtSiAxis(freq, 'Hz') : '--'}</b></span>` +
          `<span class="ld-badge">&Delta;V: <b>${dv >= 0 ? '+' : ''}${fmtSiAxis(dv, 'V')}</b></span>` +
          `<span class="ld-badge">dV/dt: <b>${fmtSiAxis(slew, 'V/s')}</b></span>`;
      }
    }

    function updateFloatingDmm(sigs, seriesMap, axis) {
      const hud = document.getElementById('dmm-hud');
      const posBtn = document.getElementById('btn-dmm-pos');
      const negBtn = document.getElementById('btn-dmm-neg');
      const pickCompBtn = document.getElementById('btn-dmm-pick-comp');
      const mode = liveCtrl.dmmMode || 'v';
      ['v', 'i', 'p'].forEach((m) => {
        document.getElementById(`btn-dmm-mode-${m}`)?.classList.toggle('active', mode === m);
      });
      if (posBtn) {
        posBtn.style.display = mode === 'v' ? '' : 'none';
        posBtn.textContent = liveCtrl.dmmPick === 'pos' ? '+ Pick Net...' : `+ Red: ${liveCtrl.dmmPosNet}`;
        posBtn.classList.toggle('picking', liveCtrl.dmmPick === 'pos');
      }
      if (negBtn) {
        negBtn.style.display = mode === 'v' ? '' : 'none';
        negBtn.textContent = liveCtrl.dmmPick === 'neg' ? '− Pick Net...' : `− Blk: ${liveCtrl.dmmNegNet}`;
        negBtn.classList.toggle('picking', liveCtrl.dmmPick === 'neg');
      }
      if (pickCompBtn) {
        pickCompBtn.style.display = mode === 'v' ? 'none' : '';
        pickCompBtn.textContent = liveCtrl.dmmPickComp ? 'Pick Part...' : `Clamp: ${liveCtrl.dmmTargetComp || '--'}`;
        pickCompBtn.classList.toggle('picking', !!liveCtrl.dmmPickComp);
      }
      const svg = getSchematicSvg();
      if (svg) {
        const pn = (liveCtrl.dmmPosNet || '').toLowerCase();
        const nn = (liveCtrl.dmmNegNet || '').toLowerCase();
        svg.querySelectorAll('g.spice-net').forEach((g) => {
          const dn = (g.getAttribute('data-net') || '').toLowerCase();
          const en = (g.getAttribute('data-effective-net') || dn).toLowerCase();
          g.classList.toggle('dmm-pos', liveCtrl.dmmOpen && mode === 'v' && (dn === pn || en === pn));
          g.classList.toggle('dmm-neg', liveCtrl.dmmOpen && mode === 'v' && (dn === nn || en === nn));
        });
      }
      if (!liveCtrl.dmmOpen || !hud) return;

      const mainEl = document.getElementById('dmm-main-val');
      const elRms = document.getElementById('dmm-rms');
      const elPp = document.getElementById('dmm-pp');
      const elDc = document.getElementById('dmm-dc');
      const elFreq = document.getElementById('dmm-freq');
      const elBar = document.getElementById('dmm-bar-fill');

      if (mode === 'i' || mode === 'p') {
        const cid = liveCtrl.dmmTargetComp || activeSheet()?.components?.[0]?.instanceId || '';
        const ct = liveCtrl.lastTelemetry?.components?.[cid] || {};
        const iv = Number.isFinite(ct.current_a) ? ct.current_a : 0;
        const vv = Number.isFinite(ct.voltage_v) ? ct.voltage_v : 0;
        const pv = Number.isFinite(ct.power_w) ? ct.power_w : (vv * iv);
        const tc = Number.isFinite(ct.temp_c) ? ct.temp_c : 25;
        const etot = Number.isFinite(liveCtrl.lastTelemetry?.total_stored_energy_j) ? liveCtrl.lastTelemetry.total_stored_energy_j : 0;
        if (mode === 'i') {
          if (mainEl) mainEl.textContent = `${iv >= 0 ? '+' : ''}${fmtSiAxis(iv, 'A')}`;
          if (elRms) elRms.textContent = `Part: ${cid || '--'}`;
          if (elPp) elPp.textContent = `Vdrop: ${fmtSiAxis(vv, 'V')}`;
          if (elDc) elDc.textContent = `Pwr: ${fmtSiAxis(pv, 'W')}`;
          if (elFreq) elFreq.textContent = `Temp: ${tc.toFixed(1)} °C`;
          if (elBar) elBar.style.width = `${Math.min(100, (Math.abs(iv) / 0.1) * 100).toFixed(1)}%`;
        } else {
          if (mainEl) mainEl.textContent = fmtSiAxis(pv, 'W');
          if (elRms) elRms.textContent = `Part: ${cid || '--'}`;
          if (elPp) elPp.textContent = `I: ${fmtSiAxis(iv, 'A')}`;
          if (elDc) elDc.textContent = `Temp: ${tc.toFixed(1)} °C`;
          if (elFreq) elFreq.textContent = `Etot: ${fmtSiAxis(etot, 'J')}`;
          if (elBar) elBar.style.width = `${Math.min(100, (Math.abs(pv) / 0.5) * 100).toFixed(1)}%`;
        }
        return;
      }

      const lookupV = (net) => {
        const low = (net || '').toLowerCase();
        if (low === '0' || low === 'gnd') return 0.0;
        const v = lookupNetVoltage(sigs || {}, net, net);
        return Number.isFinite(v) ? v : 0.0;
      };
      const dvNow = lookupV(liveCtrl.dmmPosNet) - lookupV(liveCtrl.dmmNegNet);
      if (mainEl) mainEl.textContent = `${dvNow >= 0 ? '+' : ''}${fmtSiAxis(dvNow, 'V')}`;

      const getArr = (net) => {
        const low = (net || '').toLowerCase();
        if (low === '0' || low === 'gnd') return null;
        const k = Object.keys(seriesMap || {}).find((s) => s.toLowerCase() === `v(${low})`);
        return k ? seriesMap[k] : null;
      };
      const aPos = getArr(liveCtrl.dmmPosNet);
      const aNeg = getArr(liveCtrl.dmmNegNet);
      const n = Math.min(aPos ? aPos.length : (aNeg ? aNeg.length : 0), aNeg ? aNeg.length : (aPos ? aPos.length : 0));
      let vrms = Math.abs(dvNow), vpp = 0, dc = dvNow, freqHz = 0;
      if (n >= 4) {
        let sum = 0, sumSq = 0, mn = Infinity, mx = -Infinity;
        const diff = new Array(n);
        for (let i = 0; i < n; i++) {
          const d = (aPos ? aPos[i] : 0) - (aNeg ? aNeg[i] : 0);
          diff[i] = d;
          sum += d; sumSq += d * d;
          if (d < mn) mn = d;
          if (d > mx) mx = d;
        }
        dc = sum / n;
        vrms = Math.sqrt(sumSq / n);
        vpp = mx - mn;
        if (Array.isArray(axis) && axis.length >= n && vpp > 1e-4) {
          const mid = 0.5 * (mn + mx);
          const crossings = [];
          for (let i = 1; i < n; i++) {
            if (diff[i - 1] <= mid && diff[i] > mid) crossings.push(axis[axis.length - n + i]);
          }
          if (crossings.length >= 2) {
            const avgPer = (crossings[crossings.length - 1] - crossings[0]) / (crossings.length - 1);
            if (avgPer > 1e-12) freqHz = 1.0 / avgPer;
          }
        }
      }
      if (elRms) elRms.textContent = `Vrms: ${fmtSiAxis(vrms, 'V')}`;
      if (elPp) elPp.textContent = `Vpp: ${fmtSiAxis(vpp, 'V')}`;
      if (elDc) elDc.textContent = `DC: ${fmtSiAxis(dc, 'V')}`;
      if (elFreq) elFreq.textContent = freqHz > 0 ? `Freq: ${fmtSiAxis(freqHz, 'Hz')}` : 'Freq: DC';
      if (elBar) elBar.style.width = `${Math.min(100, (Math.abs(dvNow) / Math.max(1e-3, liveCtrl.maxAbsV || 12)) * 100).toFixed(1)}%`;
    }

    function renderLiveCanvasFrame() {
      const canvas = document.getElementById('schem-canvas');
      if (!canvas) return;
      if (liveCtrl.curveTracerData) {
        drawCurveTracerPlot(canvas, liveCtrl.curveTracerData);
        return;
      }
      if (liveCtrl.bodeMode) {
        drawLiveBodePlot(canvas, liveCtrl.bodeData);
        return;
      }
      const sigKeys = Object.keys(liveCtrl.rollSeries || {}).filter((k) => k.toLowerCase().startsWith('v(')).slice(0, 4);
      if (liveCtrl.waterfallMode) {
        drawLiveWaterfall(canvas, liveCtrl.waterfallHistory, liveCtrl.lastSpectrumSig || sigKeys[0] || 'v(out)');
        return;
      }
      if (sigKeys.length === 0 || (liveCtrl.rollAxis || []).length < 2) return;
      if (liveCtrl.liveFftMode) {
        drawLiveSpectrum(canvas, liveCtrl.lastSpectrum, liveCtrl.lastSpectrumSig || sigKeys[0]);
      } else if (liveCtrl.xyMode) {
        populateXySelectors(sigKeys);
        const xKey = liveCtrl.xyX || sigKeys[0];
        const yKey = liveCtrl.xyY || sigKeys[Math.min(1, sigKeys.length - 1)];
        const gx = (liveCtrl.ghostOn && liveCtrl.ghostSeries) ? liveCtrl.ghostSeries[xKey] : null;
        const gy = (liveCtrl.ghostOn && liveCtrl.ghostSeries) ? liveCtrl.ghostSeries[yKey] : null;
        drawXyPhasePortrait(canvas, liveCtrl.rollSeries[xKey] || [], liveCtrl.rollSeries[yKey] || [], xKey, yKey, gx, gy);
      } else if (typeof drawPlot === 'function') {
        const trig = applyEdgeTrigger(liveCtrl.rollAxis, liveCtrl.rollSeries, sigKeys, liveCtrl.trigMode);
        drawPlot(canvas, trig.axis, trig.series, sigKeys, false, false, false, null);
        if (liveCtrl.ghostOn && liveCtrl.ghostAxis && liveCtrl.ghostSeries) {
          drawGhostOverlay(canvas, trig.axis, trig.series, sigKeys, liveCtrl.ghostAxis, liveCtrl.ghostSeries);
        }
        if (liveCtrl.logicStripMode) {
          drawLogicTimingStrip(canvas, trig.axis, trig.series, sigKeys);
        }
        if (liveCtrl.cursorsOn) {
          drawScopeCursors(canvas, trig.axis, trig.series, sigKeys[0]);
        }
      }
    }

    async function performLiveStep(stepCountOverride) {
      if (!liveCtrl.sessionId) return;
      const steps = stepCountOverride ?? Math.max(1, Math.round(8 * (liveCtrl.speedMult || 1)));
      try {
        const sr = await fetch('/api/live/step', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ sessionId: liveCtrl.sessionId, dtS: liveCtrl.dtS, steps, document: currentSchem })
        });
        const stepData = await sr.json();
        if (sr.ok) {
          const tLbl = Number.isFinite(stepData.current_time_s) ? `LIVE ${fmtSiAxis(stepData.current_time_s, 's')}` : 'LIVE';
          applyLiveLookOverlay(stepData.latest_signals, stepData.power_soa, stepData.net_currents, tLbl, false, stepData.live_telemetry);
          if (stepData.power_soa) renderPowerFlowBanner(stepData.power_soa);
          if (Array.isArray(stepData.axis) && stepData.series) {
            liveCtrl.rollAxis.push(...stepData.axis);
            const trim = Math.max(0, liveCtrl.rollAxis.length - 260);
            if (trim > 0) liveCtrl.rollAxis.splice(0, trim);
            const sigKeys = Object.keys(stepData.series).filter((k) => k.toLowerCase().startsWith('v(')).slice(0, 6);
            sigKeys.forEach((k) => {
              if (!liveCtrl.rollSeries[k]) liveCtrl.rollSeries[k] = [];
              liveCtrl.rollSeries[k].push(...stepData.series[k]);
              if (liveCtrl.rollSeries[k].length > 260) liveCtrl.rollSeries[k].splice(0, liveCtrl.rollSeries[k].length - 260);
            });
            if ((liveCtrl.liveFftMode || liveCtrl.waterfallMode) && (++liveCtrl.fftTick % 3 === 0)) {
              refreshLiveSpectrum();
            } else {
              renderLiveCanvasFrame();
            }
            updatePinnedScopes(stepData.latest_signals, liveCtrl.rollSeries);
            updateFloatingDmm(stepData.latest_signals, liveCtrl.rollSeries, liveCtrl.rollAxis);
          }
        }
      } catch {}
    }

    function stopLiveSessionCleanly() {
      liveCtrl.running = false;
      if (liveCtrl.timer) { clearInterval(liveCtrl.timer); liveCtrl.timer = null; }
      liveCtrl.sgSweepActive = false;
      if (liveCtrl.sgSweepTimer) { clearInterval(liveCtrl.sgSweepTimer); liveCtrl.sgSweepTimer = null; }
      const sgBtn = document.getElementById('btn-sg-sweep-toggle');
      if (sgBtn) { sgBtn.classList.remove('primary'); sgBtn.textContent = 'Sweep Hz'; }
      if (liveCtrl.sessionId) {
        const sid = liveCtrl.sessionId;
        liveCtrl.sessionId = null;
        fetch('/api/live/stop', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ sessionId: sid })
        }).catch(() => {});
      }
      liveCtrl.snapshots = [];
      refreshSnapDropdown();
      const deckBar = document.getElementById('live-deck-bar');
      if (deckBar) deckBar.style.display = 'none';
      const btn = document.getElementById('btn-live-run');
      if (btn) btn.textContent = '\u26A1 Live Run';
      applyLiveLookOverlay(liveCtrl.staticSignals, liveCtrl.staticPowerSoa, liveCtrl.staticNetCurrents, 'DC OP', false);
    }

    async function toggleLiveRun() {
      const btn = document.getElementById('btn-live-run');
      const deckBar = document.getElementById('live-deck-bar');
      if (liveCtrl.running) {
        liveCtrl.running = false;
        if (liveCtrl.timer) clearInterval(liveCtrl.timer);
        liveCtrl.timer = null;
        if (btn) btn.textContent = '\u26A1 Live Run';
        updateLiveHud('PAUSED', true);
        return;
      }
      try {
        if (!liveCtrl.sessionId) {
          const resp = await fetch('/api/live/start', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ document: currentSchem })
          });
          const data = await resp.json();
          if (!resp.ok) throw new Error(data.error || 'Failed to start live session');
          liveCtrl.sessionId = data.session_id;
          liveCtrl.dtS = data.recommended_step_s || 1e-5;
          liveCtrl.rollAxis = [];
          liveCtrl.rollSeries = {};
          liveCtrl.peakEnergyJ = 1e-12;
          liveCtrl.snapshots = [];
          refreshSnapDropdown();
          if (data.reason) updateNotesChip([data.reason]);
          if (data.power_soa) renderPowerFlowBanner(data.power_soa);
          if (data.live_telemetry) applyLiveLookOverlay(liveCtrl.lastSignals, data.power_soa, liveCtrl.lastNetCurrents, 'LIVE 0s', false, data.live_telemetry);
        }
        if (deckBar) deckBar.style.display = 'flex';
        syncLiveFgSources();
        liveCtrl.running = true;
        if (btn) btn.textContent = '\u23F8 Pause Live';
        liveCtrl.timer = setInterval(() => {
          if (!liveCtrl.running || !liveCtrl.sessionId) return;
          performLiveStep();
        }, 65);
      } catch (err) {
        alert('Live Simulation error: ' + err.message);
      }
    }

    async function hotSwapLiveIfRunning() {
      if (!liveCtrl.sessionId) return;
      try {
        const resp = await fetch('/api/live/edit', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ sessionId: liveCtrl.sessionId, document: currentSchem })
        });
        const data = await resp.json();
        if (resp.ok) {
          updateNotesChip([`Live hot-swap preserved ${data.preserved_nodes} node voltages & ${data.preserved_branches} branch currents`]);
        }
      } catch {}
    }

    function cycleBypassSelected() {
      if (!selectedInstance) { alert('Select a component first to toggle Bypass (Normal / Open / Short).'); return; }
      const sheet = activeSheet();
      const idx = sheet.components.findIndex((c) => c.instanceId === selectedInstance);
      if (idx < 0) return;
      pushUndo();
      const cur = (sheet.components[idx].bypassMode || 'normal').toLowerCase();
      const next = cur === 'normal' ? 'open' : (cur === 'open' ? 'short' : null);
      sheet.components[idx] = { ...sheet.components[idx], bypassMode: next };
      updateNotesChip([`${selectedInstance} bypass mode -> ${next || 'normal'}`]);
      refreshAllSchematicViews();
      hotSwapLiveIfRunning();
      if (!liveCtrl.running) runSchematicSim();
    }

    document.getElementById('btn-live-run')?.addEventListener('click', toggleLiveRun);
    document.getElementById('btn-live-stop')?.addEventListener('click', stopLiveSessionCleanly);
    document.getElementById('btn-live-step1')?.addEventListener('click', async () => {
      if (!liveCtrl.sessionId) { await toggleLiveRun(); liveCtrl.running = false; clearInterval(liveCtrl.timer); liveCtrl.timer = null; const b = document.getElementById('btn-live-run'); if (b) b.textContent = '\u26A1 Live Run'; }
      await performLiveStep(1);
    });
    document.getElementById('btn-live-reset')?.addEventListener('click', async () => {
      if (!liveCtrl.sessionId) return;
      const resp = await fetch('/api/live/reset', {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ sessionId: liveCtrl.sessionId, document: currentSchem })
      });
      const d = await resp.json();
      if (resp.ok) {
        liveCtrl.rollAxis = []; liveCtrl.rollSeries = {}; liveCtrl.peakEnergyJ = 1e-12;
        applyLiveLookOverlay(liveCtrl.staticSignals, d.power_soa, d.net_currents, 'LIVE 0s', false, d.live_telemetry);
        if (d.power_soa) renderPowerFlowBanner(d.power_soa);
        updatePinnedScopes(liveCtrl.staticSignals, {});
        updateNotesChip(['Live session reset to t = 0 s']);
      }
    });
    document.getElementById('sel-live-speed')?.addEventListener('change', (e) => {
      liveCtrl.speedMult = Number(e.target.value) || 1;
    });
    document.getElementById('btn-live-snap')?.addEventListener('click', async () => {
      if (!liveCtrl.sessionId) { alert('Start Live Run first to take a state snapshot.'); return; }
      const resp = await fetch('/api/live/checkpoint/save', {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ sessionId: liveCtrl.sessionId, label: `Snap ${liveCtrl.snapshots.length + 1}`, document: currentSchem })
      });
      const d = await resp.json();
      if (resp.ok) {
        liveCtrl.snapshots.push({ snapshot_id: d.snapshot_id, label: d.label, time_s: d.time_s });
        refreshSnapDropdown();
        updateNotesChip([`Saved live checkpoint '${d.label}' at t=${fmtSiAxis(d.time_s, 's')} (${d.bytes} B)`]);
      } else {
        alert('Snapshot failed: ' + (d.error || resp.status));
      }
    });
    async function rewindLiveSnapshot(restoreDoc) {
      const snapId = document.getElementById('sel-live-snaps')?.value;
      if (!liveCtrl.sessionId || !snapId) return;
      const resp = await fetch('/api/live/checkpoint/load', {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ sessionId: liveCtrl.sessionId, snapshotId: snapId, restoreDocument: restoreDoc, document: currentSchem })
      });
      const d = await resp.json();
      if (!resp.ok) { alert('Rewind failed: ' + (d.error || resp.status)); return; }
      if (restoreDoc && d.restored_document) {
        currentSchem = d.restored_document;
        refreshAllSchematicViews();
        syncLiveFgSources();
      }
      liveCtrl.rollAxis = [d.restored_time_s];
      liveCtrl.rollSeries = {};
      Object.entries(d.latest_signals || {}).forEach(([k, v]) => {
        if (k.toLowerCase().startsWith('v(')) liveCtrl.rollSeries[k] = [v];
      });
      applyLiveLookOverlay(d.latest_signals, d.power_soa, d.net_currents, `REWIND ${fmtSiAxis(d.restored_time_s, 's')}`, true, d.live_telemetry);
      if (d.power_soa) renderPowerFlowBanner(d.power_soa);
      updatePinnedScopes(d.latest_signals, liveCtrl.rollSeries);
      updateNotesChip([`Rewound C++26 LiveSession to t=${fmtSiAxis(d.restored_time_s, 's')}${restoreDoc ? ' + restored circuit' : ''}`]);
    }
    document.getElementById('btn-live-rewind')?.addEventListener('click', () => rewindLiveSnapshot(false));
    document.getElementById('btn-live-restore')?.addEventListener('click', () => rewindLiveSnapshot(true));
    document.getElementById('btn-live-ghost')?.addEventListener('click', (e) => {
      if (!liveCtrl.ghostOn && liveCtrl.rollAxis && liveCtrl.rollAxis.length > 2) {
        liveCtrl.ghostAxis = liveCtrl.rollAxis.slice();
        liveCtrl.ghostSeries = structuredClone(liveCtrl.rollSeries);
        liveCtrl.ghostOn = true;
        e.currentTarget.classList.add('primary');
        updateNotesChip(['Ghost A/B reference trace locked on scope']);
      } else {
        liveCtrl.ghostOn = false;
        liveCtrl.ghostAxis = null;
        liveCtrl.ghostSeries = null;
        e.currentTarget.classList.remove('primary');
      }
      renderLiveCanvasFrame();
    });
    document.getElementById('live-fg-src')?.addEventListener('change', loadLiveFgFromSource);
    document.getElementById('live-fg-wave')?.addEventListener('change', applyLiveFgToSource);
    document.getElementById('live-fg-amp')?.addEventListener('input', applyLiveFgToSource);
    document.getElementById('live-fg-freq')?.addEventListener('input', applyLiveFgToSource);
    document.getElementById('btn-live-glitch')?.addEventListener('click', () => {
      const sel = document.getElementById('live-fg-src');
      const comp = activeSheet()?.components?.find((c) => c.instanceId === (sel?.value || ''));
      if (!comp || !liveCtrl.sessionId) { alert('Start Live Run first to inject a live glitch.'); return; }
      const p = comp.parameters = comp.parameters || {};
      const key = comp.deviceKindId === 'spice.vsrc' ? (p.pulse_v2 !== undefined ? 'pulse_v2' : 'dc_volts') : 'dc_amps';
      const orig = p[key] ?? 0;
      p[key] = orig + (comp.deviceKindId === 'spice.vsrc' ? 2.0 : 0.01);
      hotSwapLiveIfRunning();
      updateNotesChip([`Injected live +2V glitch on ${comp.instanceId}`]);
      setTimeout(() => { p[key] = orig; hotSwapLiveIfRunning(); }, 260);
    });
    document.getElementById('btn-auto-layout')?.addEventListener('click', async () => {
      const resp = await fetch('/api/schematic/auto-layout', {
        method: 'POST', headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ document: currentSchem })
      });
      const d = await resp.json();
      if (!resp.ok) { alert('Auto-Layout error: ' + (d.error || resp.status)); return; }
      pushUndo();
      currentSchem = d.document;
      zoomState = { scale: 1.0, vb: null, baseVb: null };
      refreshAllSchematicViews();
      fitCanvas();
      updateNotesChip([`Auto-laid out ${d.component_count} components across ${d.net_count} nets`]);
      if (!liveCtrl.running) runSchematicSim();
    });
    document.getElementById('hud-pin-scope')?.addEventListener('click', () => {
      const nets = [...schemProbed].map((s) => s.replace(/^v\((.*)\)$/i, '$1')).filter(Boolean);
      if (nets.length === 0) { alert('Click a wire net to probe first, or Alt+Click any net to pin a mini-scope.'); return; }
      nets.forEach((n) => spawnOrTogglePinnedScope(n, true));
    });
    document.getElementById('btn-live-trig')?.addEventListener('click', (e) => {
      liveCtrl.trigMode = liveCtrl.trigMode === 'off' ? 'rise' : (liveCtrl.trigMode === 'rise' ? 'fall' : 'off');
      const labels = { off: '\uD83C\uDFAF Trig: Off', rise: '\uD83C\uDFAF Trig: Rise \u2197', fall: '\uD83C\uDFAF Trig: Fall \u2198' };
      e.currentTarget.textContent = labels[liveCtrl.trigMode];
      e.currentTarget.classList.toggle('primary', liveCtrl.trigMode !== 'off');
      renderLiveCanvasFrame();
    });
    document.getElementById('btn-live-fft')?.addEventListener('click', (e) => {
      liveCtrl.liveFftMode = !liveCtrl.liveFftMode;
      e.currentTarget.classList.toggle('primary', liveCtrl.liveFftMode);
      if (liveCtrl.liveFftMode) {
        liveCtrl.waterfallMode = false;
        liveCtrl.curveTracerData = null;
        document.getElementById('btn-live-waterfall')?.classList.remove('primary');
        refreshLiveSpectrum();
      } else renderLiveCanvasFrame();
    });
    document.getElementById('sel-live-fault')?.addEventListener('change', (e) => {
      const mode = e.target.value;
      e.target.value = '';
      if (!mode) return;
      const sheet = activeSheet();
      if (!sheet) return;
      pushUndo();
      if (mode === 'clear') {
        sheet.components.forEach((c) => { delete c.bypassMode; });
        updateNotesChip(['Cleared all injected bypass faults']);
      } else if (mode === 'surge') {
        const src = sheet.components.find((c) => c.deviceKindId === 'spice.vsrc');
        if (src) {
          src.parameters = src.parameters || {};
          if (src.parameters.dc_volts !== undefined) src.parameters.dc_volts *= 2.0;
          if (src.parameters.sin_amp !== undefined) src.parameters.sin_amp *= 2.0;
          if (src.parameters.pulse_v2 !== undefined) src.parameters.pulse_v2 *= 2.0;
          updateNotesChip([`Injected 2x supply surge on ${src.instanceId} (use Restore Ckt to rewind)`]);
        }
      } else if (mode === 'short' || mode === 'open') {
        const target = sheet.components.find((c) => c.instanceId === selectedInstance) ||
          sheet.components.find((c) => c.deviceKindId === 'spice.resistor' || c.deviceKindId === 'spice.diode');
        if (target) {
          target.bypassMode = mode;
          updateNotesChip([`Injected live ${mode.toUpperCase()} fault on ${target.instanceId}`]);
        }
      }
      refreshAllSchematicViews();
      hotSwapLiveIfRunning();
      if (!liveCtrl.running) runSchematicSim();
    });

    function drawLogicTimingStrip(canvas, axis, seriesMap, sigKeys) {
      const ctx = canvas.getContext('2d');
      if (!ctx || !Array.isArray(axis) || axis.length < 2 || !sigKeys || sigKeys.length === 0) return;
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      const W = canvas.width / dpr;
      const H = canvas.height / dpr;
      const stripH = Math.min(118, Math.max(72, sigKeys.length * 24 + 14));
      const topY = H - stripH - 4;
      const padL = 62, padR = 16;
      const pw = Math.max(40, W - padL - padR);
      const laneH = (stripH - 12) / sigKeys.length;
      const colors = ['#38bdf8', '#22c55e', '#fbbf24', '#f472b6'];

      ctx.save();
      ctx.scale(dpr, dpr);
      ctx.fillStyle = 'rgba(2, 6, 23, 0.90)';
      ctx.fillRect(4, topY, W - 8, stripH);
      ctx.strokeStyle = 'rgba(56, 189, 248, 0.45)';
      ctx.lineWidth = 1;
      ctx.strokeRect(4, topY, W - 8, stripH);

      sigKeys.slice(0, 4).forEach((k, idx) => {
        const arr = seriesMap[k] || [];
        if (arr.length < 2) return;
        let mn = Infinity, mx = -Infinity;
        for (let i = 0; i < arr.length; i++) {
          if (arr[i] < mn) mn = arr[i];
          if (arr[i] > mx) mx = arr[i];
        }
        const thr = (mx - mn > 0.25) ? (0.5 * (mn + mx)) : 0.5;
        const yBase = topY + 6 + idx * laneH;
        const yHi = yBase + 4;
        const yLo = yBase + laneH - 5;
        const col = colors[idx % colors.length];
        const curHi = arr[arr.length - 1] >= thr;

        ctx.fillStyle = '#94a3b8';
        ctx.font = 'bold 9.5px monospace';
        ctx.fillText(k.slice(0, 8), 8, yBase + laneH * 0.62);

        ctx.fillStyle = curHi ? '#052e16' : '#1e293b';
        ctx.fillRect(padL - 18, yBase + 4, 14, laneH - 8);
        ctx.fillStyle = curHi ? '#4ade80' : '#94a3b8';
        ctx.font = 'bold 9px monospace';
        ctx.fillText(curHi ? 'H' : 'L', padL - 14, yBase + laneH * 0.64);

        ctx.strokeStyle = col;
        ctx.lineWidth = 1.6;
        ctx.beginPath();
        const n = Math.min(axis.length, arr.length);
        let prevHi = arr[0] >= thr;
        for (let i = 0; i < n; i++) {
          const px = padL + (i / Math.max(1, n - 1)) * pw;
          const isHi = arr[i] >= thr;
          const py = isHi ? yHi : yLo;
          if (i === 0) ctx.moveTo(px, py);
          else {
            if (isHi !== prevHi) ctx.lineTo(px, prevHi ? yHi : yLo);
            ctx.lineTo(px, py);
          }
          prevHi = isHi;
        }
        ctx.stroke();
      });
      ctx.restore();
    }

    function drawParamSweepOverlay(canvas, swp) {
      if (!canvas || !swp || !Array.isArray(swp.axis) || !Array.isArray(swp.curves) || swp.curves.length === 0) return;
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      const W = canvas.clientWidth || 520;
      const H = canvas.clientHeight || 310;
      if (canvas.width !== Math.round(W * dpr) || canvas.height !== Math.round(H * dpr)) {
        canvas.width = Math.round(W * dpr);
        canvas.height = Math.round(H * dpr);
      }
      const ctx = canvas.getContext('2d');
      ctx.save();
      ctx.scale(dpr, dpr);
      ctx.fillStyle = '#0b1220';
      ctx.fillRect(0, 0, W, H);

      const padL = 56, padR = 112, padT = 26, padB = 28;
      const pw = Math.max(40, W - padL - padR);
      const ph = Math.max(40, H - padT - padB);
      const ax = swp.axis;
      const isLogX = swp.analysis_mode === 'ac';
      const xMin = isLogX ? Math.log10(Math.max(1e-6, ax[0])) : ax[0];
      const xMax = isLogX ? Math.log10(Math.max(1e-6, ax[ax.length - 1])) : ax[ax.length - 1];
      let yMin = Infinity, yMax = -Infinity;
      swp.curves.forEach((c) => (c.values || []).forEach((v) => {
        if (Number.isFinite(v)) { if (v < yMin) yMin = v; if (v > yMax) yMax = v; }
      }));
      if (!Number.isFinite(yMin) || !Number.isFinite(yMax) || yMax <= yMin) { yMin = -1; yMax = 1; }
      const yPad = (yMax - yMin) * 0.08;
      yMin -= yPad; yMax += yPad;

      const mapX = (xv) => {
        const u = isLogX ? Math.log10(Math.max(1e-6, xv)) : xv;
        return padL + ((u - xMin) / Math.max(1e-18, xMax - xMin)) * pw;
      };
      const mapY = (yv) => padT + (1.0 - (yv - yMin) / Math.max(1e-18, yMax - yMin)) * ph;

      ctx.strokeStyle = 'rgba(51,65,85,0.45)'; ctx.lineWidth = 1;
      for (let g = 0; g <= 4; g++) {
        const gy = padT + (ph * g) / 4;
        ctx.beginPath(); ctx.moveTo(padL, gy); ctx.lineTo(padL + pw, gy); ctx.stroke();
        const lv = yMax - ((yMax - yMin) * g) / 4;
        ctx.fillStyle = '#94a3b8'; ctx.font = '9.5px monospace';
        ctx.fillText(fmtSiAxis(lv, 'V'), 4, gy + 3);
      }

      const nc = swp.curves.length;
      swp.curves.forEach((curve, idx) => {
        const hue = Math.round(200 + (idx / Math.max(1, nc - 1)) * 155);
        const col = `hsl(${hue % 360}, 90%, 62%)`;
        const vals = curve.values || [];
        ctx.strokeStyle = col;
        ctx.lineWidth = 1.9;
        ctx.beginPath();
        for (let i = 0; i < Math.min(ax.length, vals.length); i++) {
          const px = mapX(ax[i]), py = mapY(vals[i]);
          if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
        }
        ctx.stroke();

        const ly = padT + 10 + idx * 16;
        ctx.fillStyle = col;
        ctx.fillRect(padL + pw + 8, ly - 6, 10, 4);
        ctx.fillStyle = '#e2e8f0';
        ctx.font = '9.5px monospace';
        ctx.fillText(fmtSiAxis(curve.step_value, ''), padL + pw + 22, ly);
      });

      ctx.fillStyle = '#e2e8f0'; ctx.font = 'bold 10.5px monospace';
      ctx.fillText(`FAMILY SWEEP: ${swp.instance_id}.${swp.parameter} -> ${swp.signal} (${nc} runs)`, padL, 15);
      ctx.fillStyle = '#94a3b8'; ctx.font = '9.5px monospace';
      const unit = isLogX ? 'Hz' : 's';
      ctx.fillText(fmtSiAxis(ax[0], unit), padL, H - 8);
      ctx.fillText(fmtSiAxis(ax[ax.length - 1], unit), padL + pw - 42, H - 8);
      ctx.restore();
    }

    function syncParamSweepSelectors() {
      const cSel = document.getElementById('swp-comp');
      const pSel = document.getElementById('swp-param');
      if (!cSel || !pSel) return;
      const comps = (activeSheet()?.components || []).filter((c) => Object.keys(c.parameters || {}).length > 0);
      const prevC = cSel.value;
      cSel.innerHTML = '';
      comps.forEach((c) => {
        const opt = document.createElement('option');
        opt.value = c.instanceId;
        opt.textContent = c.instanceId;
        cSel.appendChild(opt);
      });
      if (comps.some((c) => c.instanceId === prevC)) cSel.value = prevC;
      const selComp = comps.find((c) => c.instanceId === cSel.value) || comps[0];
      pSel.innerHTML = '';
      if (selComp) {
        const pKeys = Object.keys(selComp.parameters || {});
        pKeys.forEach((k) => {
          const opt = document.createElement('option');
          opt.value = k;
          opt.textContent = k;
          pSel.appendChild(opt);
        });
        const v0 = Number(selComp.parameters[pSel.value] ?? 100);
        const sIn = document.getElementById('swp-start');
        const eIn = document.getElementById('swp-stop');
        if (sIn && eIn && Number.isFinite(v0) && v0 > 0) {
          sIn.value = Number((v0 * 0.25).toPrecision(3));
          eIn.value = Number((v0 * 4.0).toPrecision(3));
        }
      }
    }

    document.getElementById('btn-param-sweep')?.addEventListener('click', () => {
      const bar = document.getElementById('param-sweep-bar');
      if (!bar) return;
      const open = bar.style.display === 'none' || !bar.style.display;
      bar.style.display = open ? 'flex' : 'none';
      if (open) syncParamSweepSelectors();
    });
    document.getElementById('swp-comp')?.addEventListener('change', syncParamSweepSelectors);
    document.getElementById('btn-swp-clear')?.addEventListener('click', () => {
      liveCtrl.paramSweep = null;
      renderSchemPlot();
      updateNotesChip(['Cleared parametric family sweep overlay']);
    });
    document.getElementById('btn-swp-run')?.addEventListener('click', async () => {
      const instId = document.getElementById('swp-comp')?.value;
      const param = document.getElementById('swp-param')?.value;
      const start = Number(document.getElementById('swp-start')?.value);
      const stop = Number(document.getElementById('swp-stop')?.value);
      const steps = Math.max(2, Math.min(9, Number(document.getElementById('swp-steps')?.value) || 5));
      const logScale = !!document.getElementById('swp-log')?.checked;
      const modeSel = document.getElementById('schem-analysis')?.value;
      const analysisMode = modeSel === 'ac' ? 'ac' : 'tran';
      if (!instId || !param || !Number.isFinite(start) || !Number.isFinite(stop)) return;
      try {
        updateNotesChip([`Running ${steps}-point C++26 family sweep on ${instId}.${param}...`]);
        const resp = await fetch('/api/schematic/param-sweep', {
          method: 'POST', headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ document: currentSchem, instanceId: instId, parameter: param, start, stop, steps, logScale, analysisMode })
        });
        const data = await resp.json();
        if (!resp.ok) throw new Error(data.error || 'param-sweep failed');
        liveCtrl.paramSweep = data;
        const canvas = document.getElementById('schem-canvas');
        if (canvas) drawParamSweepOverlay(canvas, data);
        updateNotesChip([`Family sweep complete: ${(data.curves || []).length} real C++26 curves on ${data.signal}`]);
      } catch (err) {
        alert('Parametric Sweep error: ' + err.message);
      }
    });
    document.getElementById('btn-live-logic')?.addEventListener('click', (e) => {
      liveCtrl.logicStripMode = !liveCtrl.logicStripMode;
      e.currentTarget.classList.toggle('primary', liveCtrl.logicStripMode);
      renderLiveCanvasFrame();
    });
    document.getElementById('btn-live-csv')?.addEventListener('click', () => {
      const ax = liveCtrl.rollAxis || [];
      const ser = liveCtrl.rollSeries || {};
      const keys = Object.keys(ser);
      if (ax.length === 0 || keys.length === 0) { alert('No live scope samples captured yet.'); return; }
      const lines = [['time_s', ...keys].join(',')];
      for (let i = 0; i < ax.length; i++) {
        lines.push([ax[i], ...keys.map((k) => ser[k][i] ?? '')].join(','));
      }
      const blob = new Blob([lines.join('\n')], { type: 'text/csv;charset=utf-8' });
      const a = document.createElement('a');
      a.href = URL.createObjectURL(blob);
      a.download = `${(currentSchem?.name || 'live_scope')}.csv`;
      a.click();
      URL.revokeObjectURL(a.href);
    });
    document.getElementById('btn-live-png')?.addEventListener('click', () => {
      const canvas = document.getElementById('schem-canvas');
      if (!canvas) return;
      const a = document.createElement('a');
      a.href = canvas.toDataURL('image/png');
      a.download = `${(currentSchem?.name || 'live_scope')}.png`;
      a.click();
    });
    document.getElementById('btn-live-bode')?.addEventListener('click', async (e) => {
      liveCtrl.bodeMode = !liveCtrl.bodeMode;
      e.currentTarget.classList.toggle('primary', liveCtrl.bodeMode);
      const bar = document.getElementById('bode-kpi-bar');
      if (bar) bar.style.display = liveCtrl.bodeMode ? 'flex' : 'none';
      if (liveCtrl.bodeMode) {
        liveCtrl.curveTracerData = null;
        await runLiveBodeAnalysis();
      } else {
        renderLiveCanvasFrame();
      }
    });
    document.getElementById('btn-scope-cursors')?.addEventListener('click', (e) => {
      liveCtrl.cursorsOn = !liveCtrl.cursorsOn;
      e.currentTarget.classList.toggle('primary', liveCtrl.cursorsOn);
      const bar = document.getElementById('cursor-readout-bar');
      if (bar) bar.style.display = liveCtrl.cursorsOn ? 'flex' : 'none';
      renderLiveCanvasFrame();
    });
    function syncCurveTracerSelectors() {
      const sel = document.getElementById('ct-target');
      if (!sel) return;
      const semis = (activeSheet()?.components || []).filter((c) =>
        ['spice.mosfet', 'spice.bjt', 'spice.jfet', 'spice.vdmos', 'spice.mesfet', 'spice.diode'].includes(c.deviceKindId));
      const prev = sel.value;
      sel.innerHTML = '';
      semis.forEach((c) => {
        const opt = document.createElement('option');
        opt.value = c.instanceId;
        opt.textContent = `${c.instanceId} (${c.modelName || c.deviceKindId.replace('spice.', '')})`;
        sel.appendChild(opt);
      });
      if (semis.some((c) => c.instanceId === prev)) sel.value = prev;
      const cur = semis.find((c) => c.instanceId === sel.value) || semis[0];
      if (!cur) return;
      const vs = document.getElementById('ct-vstart'), ve = document.getElementById('ct-vstop');
      const ss = document.getElementById('ct-sstart'), se = document.getElementById('ct-sstop');
      const isShort = cur.deviceKindId === 'spice.mosfet' && (cur.parameters?.l_m ?? 1e-6) < 0.2e-6;
      if (cur.deviceKindId === 'spice.bjt') {
        if (vs) vs.value = '0'; if (ve) ve.value = '10';
        if (ss) ss.value = '1e-5'; if (se) se.value = '9e-5';
      } else if (cur.deviceKindId === 'spice.diode') {
        if (vs) vs.value = '0'; if (ve) ve.value = '1.2';
        if (ss) ss.value = '25'; if (se) se.value = '25';
      } else if (cur.deviceKindId === 'spice.jfet') {
        if (vs) vs.value = '0'; if (ve) ve.value = '8';
        if (ss) ss.value = '-2'; if (se) se.value = '0';
      } else {
        if (vs) vs.value = '0'; if (ve) ve.value = isShort ? '1.2' : '5';
        if (ss) ss.value = isShort ? '0.4' : '1'; if (se) se.value = isShort ? '1.2' : '5';
      }
    }
    function drawCurveTracerPlot(canvas, ct) {
      if (!canvas || !ct || !Array.isArray(ct.axis) || !Array.isArray(ct.curves) || ct.curves.length === 0) return;
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      const W = canvas.clientWidth || 700, H = canvas.clientHeight || 230;
      if (canvas.width !== Math.round(W * dpr) || canvas.height !== Math.round(H * dpr)) {
        canvas.width = Math.round(W * dpr); canvas.height = Math.round(H * dpr);
      }
      const ctx = canvas.getContext('2d');
      if (!ctx) return;
      ctx.save(); ctx.scale(dpr, dpr);
      ctx.fillStyle = '#020617'; ctx.fillRect(0, 0, W, H);
      const padL = 56, padR = 112, padT = 24, padB = 26;
      const pw = Math.max(40, W - padL - padR), ph = Math.max(40, H - padT - padB);
      const ax = ct.axis;
      const xMin = ax[0], xMax = ax[ax.length - 1] || (xMin + 1);
      let yMin = Infinity, yMax = -Infinity;
      ct.curves.forEach((c) => (c.values || []).forEach((v) => {
        if (Number.isFinite(v)) { yMin = Math.min(yMin, v); yMax = Math.max(yMax, v); }
      }));
      if (!Number.isFinite(yMin) || yMax <= yMin) { yMin = 0; yMax = 1e-3; }
      const padY = (yMax - yMin) * 0.08; yMin -= padY * 0.2; yMax += padY;
      const mapX = (x) => padL + ((x - xMin) / Math.max(1e-18, xMax - xMin)) * pw;
      const mapY = (y) => padT + (1.0 - (y - yMin) / Math.max(1e-18, yMax - yMin)) * ph;
      ctx.strokeStyle = 'rgba(51,65,85,0.45)'; ctx.lineWidth = 1;
      for (let g = 0; g <= 4; g++) {
        const gy = padT + (ph * g) / 4;
        ctx.beginPath(); ctx.moveTo(padL, gy); ctx.lineTo(padL + pw, gy); ctx.stroke();
        const lv = yMax - ((yMax - yMin) * g) / 4;
        ctx.fillStyle = '#94a3b8'; ctx.font = '9px monospace';
        ctx.fillText(fmtSiAxis(lv, 'A'), 3, gy + 3);
      }
      const nc = ct.curves.length;
      ct.curves.forEach((curve, idx) => {
        const hue = Math.round(195 + (idx / Math.max(1, nc - 1)) * 160);
        const col = `hsl(${hue % 360}, 92%, 62%)`;
        const vals = curve.values || [];
        ctx.strokeStyle = col; ctx.lineWidth = 1.9;
        ctx.beginPath();
        for (let i = 0; i < Math.min(ax.length, vals.length); i++) {
          const px = mapX(ax[i]), py = mapY(vals[i]);
          if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
        }
        ctx.stroke();
        const ly = padT + 10 + idx * 15;
        ctx.fillStyle = col; ctx.fillRect(padL + pw + 8, ly - 6, 10, 4);
        ctx.fillStyle = '#e2e8f0'; ctx.font = '9px monospace';
        ctx.fillText(curve.label || fmtSiAxis(curve.step_value, ct.step_unit || ''), padL + pw + 22, ly);
      });
      ctx.fillStyle = '#e2e8f0'; ctx.font = 'bold 10.5px monospace';
      ctx.fillText(`CURVE TRACER: ${ct.device_id}  ${ct.y_label} vs ${ct.x_label}`, padL, 14);
      ctx.fillStyle = '#94a3b8'; ctx.font = '9px monospace';
      ctx.fillText(`${xMin.toFixed(2)}V`, padL, H - 7);
      ctx.fillText(`${xMax.toFixed(2)}V`, padL + pw - 36, H - 7);
      ctx.restore();
    }
    async function runCurveTracer() {
      const targetDeviceId = document.getElementById('ct-target')?.value || '';
      const useIsolatedBench = !!document.getElementById('ct-isolated')?.checked;
      const pStart = Number(document.getElementById('ct-vstart')?.value);
      const pStop = Number(document.getElementById('ct-vstop')?.value);
      const sStart = Number(document.getElementById('ct-sstart')?.value);
      const sStop = Number(document.getElementById('ct-sstop')?.value);
      const sCount = Math.max(2, Math.min(9, Number(document.getElementById('ct-steps')?.value) || 5));
      try {
        updateNotesChip([`Running ${sCount}-curve C++26 .DC Curve Tracer on ${targetDeviceId || 'device'}...`]);
        const resp = await fetch('/api/schematic/curve-tracer', {
          method: 'POST', headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({
            document: currentSchem,
            targetDeviceId: targetDeviceId || null,
            useIsolatedBench,
            primaryStart: Number.isFinite(pStart) ? pStart : null,
            primaryStop: Number.isFinite(pStop) ? pStop : null,
            stepStart: Number.isFinite(sStart) ? sStart : null,
            stepStop: Number.isFinite(sStop) ? sStop : null,
            stepCount: sCount
          })
        });
        const data = await resp.json();
        if (!resp.ok || !data.ok) throw new Error(data.error || 'curve-tracer failed');
        liveCtrl.curveTracerData = data;
        liveCtrl.bodeMode = false;
        const kpi = document.getElementById('ct-kpi-bar');
        if (kpi) {
          const m = data.metrics || {};
          const gmLbl = data.device_kind === 'spice.bjt' ? 'β' : 'g_m';
          const gmVal = Number.isFinite(m.gm_or_beta_est)
            ? (data.device_kind === 'spice.bjt' ? m.gm_or_beta_est.toFixed(1) : fmtSiAxis(m.gm_or_beta_est, 'S'))
            : '--';
          kpi.innerHTML =
            `<span class="ld-badge">Max I: <b>${fmtSiAxis(m.max_current_a || 0, 'A')}</b></span>` +
            `<span class="ld-badge">${gmLbl}: <b>${gmVal}</b></span>` +
            `<span class="ld-badge">R_on: <b>${Number.isFinite(m.rds_on_ohms) ? fmtSiAxis(m.rds_on_ohms, 'Ω') : '--'}</b></span>`;
        }
        const canvas = document.getElementById('schem-canvas');
        if (canvas) drawCurveTracerPlot(canvas, data);
        updateNotesChip([`Curve Tracer complete: ${(data.curves || []).length} real C++26 curves for ${data.device_id}`]);
      } catch (err) {
        updateNotesChip([`Curve Tracer error: ${err.message}`]);
      }
    }
    function drawLiveWaterfall(canvas, history, sigLabel) {
      const ctx = canvas.getContext('2d');
      if (!ctx) return;
      const dpr = window.devicePixelRatio || 1;
      const W = canvas.clientWidth || 700, H = canvas.clientHeight || 230;
      if (canvas.width !== Math.round(W * dpr) || canvas.height !== Math.round(H * dpr)) {
        canvas.width = Math.round(W * dpr); canvas.height = Math.round(H * dpr);
      }
      ctx.save(); ctx.scale(dpr, dpr);
      ctx.fillStyle = '#020617'; ctx.fillRect(0, 0, W, H);
      if (!Array.isArray(history) || history.length === 0) {
        ctx.fillStyle = '#94a3b8'; ctx.font = '11px monospace';
        ctx.fillText('Collecting live FFT frames for Spectrogram Waterfall...', 20, H / 2);
        ctx.restore(); return;
      }
      const padL = 44, padR = 14, padT = 22, padB = 20;
      const pw = Math.max(20, W - padL - padR), topH = Math.round((H - padT - padB) * 0.34);
      const wfY = padT + topH + 6, wfH = Math.max(24, H - wfY - padB);
      const latest = history[history.length - 1];
      const nBins = latest.length;
      const dbMin = -90.0, dbMax = 15.0;
      // Top live FFT trace
      ctx.strokeStyle = '#38bdf8'; ctx.lineWidth = 1.5;
      ctx.beginPath();
      for (let i = 1; i < nBins; i++) {
        const px = padL + (i / Math.max(1, nBins - 1)) * pw;
        const u = Math.max(0, Math.min(1, (latest[i] - dbMin) / (dbMax - dbMin)));
        const py = padT + topH * (1 - u);
        if (i === 1) ctx.moveTo(px, py); else ctx.lineTo(px, py);
      }
      ctx.stroke();
      // Bottom scrolling spectrogram waterfall (newest row at top)
      const rowH = Math.max(1.5, wfH / Math.max(1, history.length));
      for (let r = 0; r < history.length; r++) {
        const row = history[history.length - 1 - r];
        const y = wfY + r * rowH;
        const step = Math.max(1, Math.floor(row.length / Math.max(1, Math.floor(pw / 2))));
        for (let b = 0; b < row.length; b += step) {
          const u = Math.max(0, Math.min(1, (row[b] - dbMin) / (dbMax - dbMin)));
          ctx.fillStyle = ironbowColor(u);
          const x = padL + (b / Math.max(1, row.length)) * pw;
          ctx.fillRect(x, y, Math.max(2, (step / Math.max(1, row.length)) * pw + 0.5), rowH + 0.5);
        }
      }
      ctx.fillStyle = '#e2e8f0'; ctx.font = 'bold 10px monospace';
      ctx.fillText(`FFT WATERFALL [${sigLabel}]  ${history.length} frames  THD: ${(liveCtrl.lastSpectrum?.thd_pct ?? 0).toFixed(2)}%`, padL, 14);
      ctx.restore();
    }
    function syncSigGenSources() {
      const sel = document.getElementById('sg-src');
      if (!sel) return;
      const sources = (activeSheet()?.components || []).filter((c) => c.deviceKindId === 'spice.vsrc' || c.deviceKindId === 'spice.isrc');
      const prev = sel.value;
      sel.innerHTML = '';
      sources.forEach((s) => {
        const opt = document.createElement('option'); opt.value = s.instanceId; opt.textContent = s.instanceId; sel.appendChild(opt);
      });
      if (sources.some((s) => s.instanceId === prev)) sel.value = prev;
    }
    function applySigGenToSource() {
      const sel = document.getElementById('sg-src');
      const wave = document.getElementById('sg-wave')?.value || 'sin';
      const amp = Number(document.getElementById('sg-amp')?.value) || 5.0;
      const off = Number(document.getElementById('sg-offset')?.value) || 0.0;
      const freq = Math.pow(10, Number(document.getElementById('sg-freq')?.value) || 3);
      const duty = Math.max(5, Math.min(95, Number(document.getElementById('sg-duty')?.value) || 50)) / 100.0;
      const readEl = document.getElementById('sg-readout');
      if (readEl) readEl.textContent = `${wave.toUpperCase()} ${amp.toFixed(1)}V +${off.toFixed(1)}V · ${fmtSiAxis(freq, 'Hz')} · ${(duty * 100).toFixed(0)}%`;
      const comp = activeSheet()?.components?.find((c) => c.instanceId === sel?.value);
      if (!comp) return;
      const p = comp.parameters = comp.parameters || {};
      const isV = comp.deviceKindId === 'spice.vsrc';
      const per = 1.0 / Math.max(1.0, freq);
      delete p.sin_freq_hz; delete p.sin_amp; delete p.sin_offset;
      delete p.pulse_v1; delete p.pulse_v2; delete p.pulse_per; delete p.pulse_pw; delete p.pulse_tr; delete p.pulse_tf; delete p.pulse_td;
      if (wave === 'dc') {
        if (isV) p.dc_volts = amp + off; else p.dc_amps = amp + off;
      } else if (wave === 'sin') {
        p.sin_offset = off; p.sin_amp = amp; p.sin_freq_hz = freq;
        if (isV) p.dc_volts = off; else p.dc_amps = off;
      } else if (wave === 'triangle') {
        p.pulse_v1 = off - amp; p.pulse_v2 = off + amp; p.pulse_td = 0;
        p.pulse_tr = per * 0.49; p.pulse_tf = per * 0.49; p.pulse_pw = per * 0.01; p.pulse_per = per;
      } else {
        const effDuty = wave === 'square' ? 0.5 : duty;
        p.pulse_v1 = off; p.pulse_v2 = off + amp; p.pulse_td = 0;
        p.pulse_tr = Math.max(1e-9, per * 0.005); p.pulse_tf = Math.max(1e-9, per * 0.005);
        p.pulse_pw = per * effDuty; p.pulse_per = per;
      }
      if (liveCtrl.running) hotSwapLiveIfRunning();
      else refreshAllSchematicViews();
    }
    document.getElementById('btn-curve-tracer')?.addEventListener('click', () => {
      const bar = document.getElementById('curve-tracer-bar');
      if (!bar) return;
      const open = bar.style.display === 'none' || !bar.style.display;
      bar.style.display = open ? 'flex' : 'none';
      if (open) syncCurveTracerSelectors();
    });
    document.getElementById('ct-target')?.addEventListener('change', () => {
      const cur = (activeSheet()?.components || []).find((c) => c.instanceId === document.getElementById('ct-target')?.value);
      if (!cur) return;
      const vs = document.getElementById('ct-vstart'), ve = document.getElementById('ct-vstop');
      const ss = document.getElementById('ct-sstart'), se = document.getElementById('ct-sstop');
      if (cur.deviceKindId === 'spice.bjt') { if (vs) vs.value = '0'; if (ve) ve.value = '10'; if (ss) ss.value = '1e-5'; if (se) se.value = '9e-5'; }
      else if (cur.deviceKindId === 'spice.diode') { if (vs) vs.value = '0'; if (ve) ve.value = '1.2'; if (ss) ss.value = '25'; if (se) se.value = '25'; }
    });
    document.getElementById('btn-ct-run')?.addEventListener('click', runCurveTracer);
    document.getElementById('btn-ct-clear')?.addEventListener('click', () => {
      liveCtrl.curveTracerData = null;
      const kpi = document.getElementById('ct-kpi-bar'); if (kpi) kpi.innerHTML = '';
      renderLiveCanvasFrame();
    });

    function drawPoleZeroMap(canvas, pz) {
      if (!canvas || !pz) return;
      const dpr = window.devicePixelRatio || 1;
      const w = Math.max(240, canvas.clientWidth || canvas.width || 600);
      const h = Math.max(180, canvas.clientHeight || canvas.height || 260);
      if (canvas.width !== Math.round(w * dpr) || canvas.height !== Math.round(h * dpr)) {
        canvas.width = Math.round(w * dpr);
        canvas.height = Math.round(h * dpr);
      }
      const ctx = canvas.getContext('2d');
      if (!ctx) return;
      ctx.save();
      ctx.scale(dpr, dpr);
      ctx.fillStyle = '#070c17';
      ctx.fillRect(0, 0, w, h);

      const poles = Array.isArray(pz.poles) ? pz.poles : [];
      const zeros = Array.isArray(pz.zeros) ? pz.zeros : [];
      const allPts = [...poles, ...zeros];
      let maxRe = 10, minRe = -10, maxIm = 10;
      allPts.forEach((p) => {
        const re = Number(p.real ?? p.re ?? p.sigma ?? 0);
        const im = Number(p.imag ?? p.im ?? p.omega ?? 0);
        if (Number.isFinite(re)) { maxRe = Math.max(maxRe, re * 1.25); minRe = Math.min(minRe, re * 1.25); }
        if (Number.isFinite(im)) { maxIm = Math.max(maxIm, Math.abs(im) * 1.25); }
      });
      maxRe = Math.max(maxRe, Math.abs(minRe) * 0.25);
      const padL = 54, padR = 24, padT = 30, padB = 34;
      const pw = w - padL - padR, ph = h - padT - padB;
      const xOf = (re) => padL + ((re - minRe) / Math.max(1e-9, maxRe - minRe)) * pw;
      const yOf = (im) => padT + ph * 0.5 - (im / Math.max(1e-9, maxIm)) * (ph * 0.45);

      // Shade RHP unstable region
      const xZero = xOf(0);
      if (xZero < padL + pw) {
        ctx.fillStyle = 'rgba(239, 68, 68, 0.08)';
        ctx.fillRect(Math.max(padL, xZero), padT, padL + pw - Math.max(padL, xZero), ph);
      }

      // Grid & axes
      ctx.strokeStyle = 'rgba(148, 163, 184, 0.16)';
      ctx.lineWidth = 1;
      for (let gi = 0; gi <= 4; gi++) {
        const gx = padL + (pw * gi) / 4;
        ctx.beginPath(); ctx.moveTo(gx, padT); ctx.lineTo(gx, padT + ph); ctx.stroke();
        const gy = padT + (ph * gi) / 4;
        ctx.beginPath(); ctx.moveTo(padL, gy); ctx.lineTo(padL + pw, gy); ctx.stroke();
      }
      ctx.strokeStyle = 'rgba(248, 113, 113, 0.7)';
      ctx.setLineDash([5, 4]);
      ctx.beginPath(); ctx.moveTo(xZero, padT); ctx.lineTo(xZero, padT + ph); ctx.stroke();
      ctx.setLineDash([]);
      ctx.strokeStyle = 'rgba(148, 163, 184, 0.5)';
      ctx.beginPath(); ctx.moveTo(padL, yOf(0)); ctx.lineTo(padL + pw, yOf(0)); ctx.stroke();

      // Plot zeros (cyan circles)
      zeros.forEach((z) => {
        const x = xOf(Number(z.real ?? z.re ?? 0));
        const y = yOf(Number(z.imag ?? z.im ?? 0));
        ctx.strokeStyle = '#22d3ee';
        ctx.lineWidth = 2.2;
        ctx.beginPath(); ctx.arc(x, y, 6.5, 0, Math.PI * 2); ctx.stroke();
      });
      // Plot poles (red crosses)
      poles.forEach((p) => {
        const re = Number(p.real ?? p.re ?? 0);
        const im = Number(p.imag ?? p.im ?? 0);
        const x = xOf(re), y = yOf(im);
        ctx.strokeStyle = re > 0 ? '#ff3b30' : '#f43f5e';
        ctx.lineWidth = 2.5;
        ctx.beginPath();
        ctx.moveTo(x - 6, y - 6); ctx.lineTo(x + 6, y + 6);
        ctx.moveTo(x + 6, y - 6); ctx.lineTo(x - 6, y + 6);
        ctx.stroke();
        const wn = Math.hypot(re, im);
        const q = Math.abs(re) > 1e-12 ? (wn / (2 * Math.abs(re))) : 999;
        if (poles.length <= 6) {
          ctx.fillStyle = '#fda4af';
          ctx.font = '10px monospace';
          ctx.fillText(`f=${fmtSi(wn / (2 * Math.PI), 'Hz')} Q=${q.toFixed(2)}`, x + 9, y - 4);
        }
      });

      // Header badge
      ctx.fillStyle = '#e2e8f0';
      ctx.font = 'bold 11px monospace';
      ctx.fillText(`s-Plane Pole-Zero Map (${poles.length} poles ×, ${zeros.length} zeros ○)`, padL, 18);
      const stable = pz.stable !== false;
      ctx.fillStyle = stable ? '#22c55e' : '#ef4444';
      ctx.font = 'bold 11px monospace';
      ctx.fillText(stable ? 'LHP STABLE' : 'RHP UNSTABLE!', w - 132, 18);
      ctx.fillStyle = '#94a3b8';
      ctx.font = '10px monospace';
      ctx.fillText('Real (σ rad/s)', padL + pw / 2 - 42, h - 10);
      ctx.fillText('jω', xZero + 4, padT + 12);
      ctx.restore();
    }

    function drawNoiseHudOverlay(canvas, data) {
      if (!canvas || !data) return;
      const series = data.series || {};
      const keys = Object.keys(series);
      const okey = keys.find((k) => k.toLowerCase().includes('onoise')) || keys[0];
      if (!okey) return;
      const ys = series[okey] || [];
      const ax = data.axis || [];
      let rmsSq = 0, peak = 0;
      for (let i = 0; i < ys.length; i++) {
        const y = Math.abs(Number(ys[i] || 0));
        if (y > peak) peak = y;
        if (i > 0 && i < ax.length) {
          const df = Math.max(0, Number(ax[i]) - Number(ax[i - 1]));
          const y0 = Math.abs(Number(ys[i - 1] || 0));
          rmsSq += 0.5 * (y0 * y0 + y * y) * df;
        }
      }
      const vrms = Math.sqrt(Math.max(0, rmsSq));
      const ctx = canvas.getContext('2d');
      if (!ctx) return;
      const dpr = window.devicePixelRatio || 1;
      ctx.save();
      ctx.scale(dpr, dpr);
      ctx.fillStyle = 'rgba(15, 23, 42, 0.88)';
      ctx.strokeStyle = '#a855f7';
      ctx.lineWidth = 1;
      const x = Math.max(12, (canvas.clientWidth || 600) - 256);
      ctx.fillRect(x, 12, 242, 54);
      ctx.strokeRect(x, 12, 242, 54);
      ctx.fillStyle = '#d8b4fe';
      ctx.font = 'bold 10.5px monospace';
      ctx.fillText('NOISE HUD (.NOISE)', x + 10, 28);
      ctx.fillStyle = '#e2e8f0';
      ctx.font = '10px monospace';
      ctx.fillText(`Int RMS: ${fmtSi(vrms, 'Vrms')}`, x + 10, 44);
      ctx.fillText(`Peak: ${fmtSi(peak, 'V/√Hz')}`, x + 10, 58);
      ctx.restore();
    }

    function drawMonteCarloHistogram(canvas, mc) {
      if (!canvas || !mc || !Array.isArray(mc.bins) || mc.bins.length === 0) return;
      const dpr = window.devicePixelRatio || 1;
      const w = Math.max(260, canvas.clientWidth || canvas.width || 600);
      const h = Math.max(180, canvas.clientHeight || canvas.height || 260);
      if (canvas.width !== Math.round(w * dpr) || canvas.height !== Math.round(h * dpr)) {
        canvas.width = Math.round(w * dpr);
        canvas.height = Math.round(h * dpr);
      }
      const ctx = canvas.getContext('2d');
      if (!ctx) return;
      ctx.save();
      ctx.scale(dpr, dpr);
      ctx.fillStyle = '#070c17';
      ctx.fillRect(0, 0, w, h);

      const bins = mc.bins;
      const padL = 48, padR = 24, padT = 36, padB = 38;
      const pw = w - padL - padR, ph = h - padT - padB;
      const maxC = Math.max(1, ...bins.map((b) => Number(b.count || 0)));
      const bw = pw / bins.length;
      const vMin = Number(mc.min ?? bins[0].low);
      const vMax = Number(mc.max ?? bins[bins.length - 1].high);
      const span = Math.max(1e-12, vMax - vMin);
      const xOf = (v) => padL + ((v - vMin) / span) * pw;

      bins.forEach((b, i) => {
        const bh = (Number(b.count || 0) / maxC) * (ph * 0.88);
        const x = padL + i * bw + 2;
        const y = padT + ph - bh;
        ctx.fillStyle = 'rgba(56, 189, 248, 0.55)';
        ctx.strokeStyle = '#38bdf8';
        ctx.lineWidth = 1;
        ctx.fillRect(x, y, Math.max(2, bw - 4), bh);
        ctx.strokeRect(x, y, Math.max(2, bw - 4), bh);
      });

      // Gaussian fit overlay
      const mean = Number(mc.mean || 0), sd = Number(mc.std_dev || 0);
      if (sd > 1e-15) {
        const binW = span / bins.length;
        const scale = Number(mc.runs || 1) * binW / (sd * Math.sqrt(2 * Math.PI));
        ctx.strokeStyle = '#fbbf24';
        ctx.lineWidth = 2;
        ctx.beginPath();
        for (let si = 0; si <= 80; si++) {
          const vx = vMin + (span * si) / 80;
          const z = (vx - mean) / sd;
          const cnt = scale * Math.exp(-0.5 * z * z);
          const gx = padL + (pw * si) / 80;
          const gy = padT + ph - (cnt / maxC) * (ph * 0.88);
          if (si === 0) ctx.moveTo(gx, gy); else ctx.lineTo(gx, gy);
        }
        ctx.stroke();
      }

      // Spec limits
      [mc.lower_spec, mc.upper_spec].forEach((lim) => {
        if (lim == null || !Number.isFinite(Number(lim))) return;
        const lx = xOf(Number(lim));
        if (lx >= padL && lx <= padL + pw) {
          ctx.strokeStyle = '#ef4444';
          ctx.setLineDash([4, 3]);
          ctx.beginPath(); ctx.moveTo(lx, padT); ctx.lineTo(lx, padT + ph); ctx.stroke();
          ctx.setLineDash([]);
        }
      });

      ctx.fillStyle = '#e2e8f0';
      ctx.font = 'bold 11px monospace';
      ctx.fillText(`Monte Carlo: ${mc.signal} [${mc.metric}] · N=${mc.runs} · ±${Number(mc.tolerance_pct).toFixed(1)}%`, padL, 18);
      ctx.fillStyle = '#4ade80';
      ctx.font = '10.5px monospace';
      ctx.fillText(`Yield ${Number(mc.yield_pct || 0).toFixed(1)}% · Cp ${Number(mc.cp || 0).toFixed(2)} · Cpk ${Number(mc.cpk || 0).toFixed(2)} · μ=${fmtSi(mean, '')} σ=${fmtSi(sd, '')}`, padL, 32);
      ctx.fillStyle = '#94a3b8';
      ctx.font = '10px monospace';
      ctx.fillText(fmtSi(vMin, ''), padL, h - 12);
      ctx.fillText(fmtSi(vMax, ''), padL + pw - 42, h - 12);
      ctx.restore();
    }

    async function runSchematicMonteCarlo() {
      const btn = document.getElementById('btn-mc-run');
      if (btn) btn.disabled = true;
      try {
        const mode = document.getElementById('schem-analysis')?.value || 'op';
        const sig = [...schemProbed][0] || 'v(out)';
        const lslRaw = document.getElementById('mc-lsl')?.value;
        const uslRaw = document.getElementById('mc-usl')?.value;
        const payload = {
          document: currentSchem,
          analysisMode: (mode === 'tran' || mode === 'ac') ? mode : 'op',
          signal: sig,
          metric: document.getElementById('mc-metric')?.value || 'final',
          runs: Number(document.getElementById('mc-runs')?.value || 20),
          tolerancePct: Number(document.getElementById('mc-tol')?.value || 5),
          seed: Number(document.getElementById('mc-seed')?.value || 42),
          lowerSpec: (lslRaw !== '' && lslRaw != null) ? Number(lslRaw) : null,
          upperSpec: (uslRaw !== '' && uslRaw != null) ? Number(uslRaw) : null
        };
        const resp = await fetch('/api/schematic/monte-carlo', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify(payload)
        });
        const data = await resp.json();
        if (!resp.ok || data.ok === false) {
          document.getElementById('erc-status').textContent = `Monte Carlo error: ${data.error || resp.status}`;
          return;
        }
        liveCtrl.paramSweep = null;
        liveCtrl.curveTracerData = null;
        liveCtrl.mcData = data;
        const kpi = document.getElementById('mc-kpi-bar');
        if (kpi) kpi.textContent = `Yield ${Number(data.yield_pct).toFixed(1)}% · Cp=${Number(data.cp).toFixed(2)} · Cpk=${Number(data.cpk).toFixed(2)}`;
        const canvas = document.getElementById('schem-canvas');
        if (canvas) drawMonteCarloHistogram(canvas, data);
      } finally {
        if (btn) btn.disabled = false;
      }
    }

    document.getElementById('btn-monte-carlo')?.addEventListener('click', () => {
      const bar = document.getElementById('mc-studio-bar');
      if (!bar) return;
      const open = bar.style.display === 'none' || !bar.style.display;
      bar.style.display = open ? 'flex' : 'none';
    });
    document.getElementById('btn-mc-run')?.addEventListener('click', runSchematicMonteCarlo);
    document.getElementById('btn-mc-clear')?.addEventListener('click', () => {
      liveCtrl.mcData = null;
      const kpi = document.getElementById('mc-kpi-bar'); if (kpi) kpi.textContent = '';
      renderSchemPlot();
    });
    document.getElementById('btn-live-waterfall')?.addEventListener('click', (e) => {
      liveCtrl.waterfallMode = !liveCtrl.waterfallMode;
      e.currentTarget.classList.toggle('primary', liveCtrl.waterfallMode);
      if (liveCtrl.waterfallMode) {
        liveCtrl.liveFftMode = false;
        liveCtrl.curveTracerData = null;
        document.getElementById('btn-live-fft')?.classList.remove('primary');
        refreshLiveSpectrum();
      } else renderLiveCanvasFrame();
    });
    document.getElementById('btn-live-siggen')?.addEventListener('click', (e) => {
      const p = document.getElementById('siggen-panel');
      if (!p) return;
      const open = p.style.display === 'none' || !p.style.display;
      p.style.display = open ? 'flex' : 'none';
      e.currentTarget.classList.toggle('primary', open);
      if (open) syncSigGenSources();
    });
    ['sg-src', 'sg-wave', 'sg-amp', 'sg-offset', 'sg-freq', 'sg-duty'].forEach((id) => {
      document.getElementById(id)?.addEventListener('input', applySigGenToSource);
      document.getElementById(id)?.addEventListener('change', applySigGenToSource);
    });
    document.getElementById('btn-sg-sweep-toggle')?.addEventListener('click', (e) => {
      liveCtrl.sgSweepActive = !liveCtrl.sgSweepActive;
      e.currentTarget.classList.toggle('primary', liveCtrl.sgSweepActive);
      e.currentTarget.textContent = liveCtrl.sgSweepActive ? 'Stop Sweep' : 'Sweep Hz';
      if (liveCtrl.sgSweepTimer) { clearInterval(liveCtrl.sgSweepTimer); liveCtrl.sgSweepTimer = null; }
      if (liveCtrl.sgSweepActive) {
        liveCtrl.sgSweepFrac = 0;
        liveCtrl.sgSweepTimer = setInterval(() => {
          if (!liveCtrl.sgSweepActive) return;
          const f0 = Math.max(1, Number(document.getElementById('sg-sweep-start')?.value) || 50);
          const f1 = Math.max(f0 * 2, Number(document.getElementById('sg-sweep-stop')?.value) || 5000);
          liveCtrl.sgSweepFrac = (liveCtrl.sgSweepFrac + 0.04) % 1.0;
          const lf = Math.log10(f0) + liveCtrl.sgSweepFrac * (Math.log10(f1) - Math.log10(f0));
          const fEl = document.getElementById('sg-freq');
          if (fEl) fEl.value = String(Math.max(1, Math.min(5, lf)));
          applySigGenToSource();
        }, 160);
      }
    });
    (() => {
      const canvas = document.getElementById('schem-canvas');
      if (!canvas) return;
      canvas.addEventListener('pointerdown', (e) => {
        if (!liveCtrl.cursorsOn || liveCtrl.bodeMode || liveCtrl.liveFftMode || liveCtrl.xyMode) return;
        const rect = canvas.getBoundingClientRect();
        const padL = 52, padR = 14;
        const pw = Math.max(20, rect.width - padL - padR);
        const mx = e.clientX - rect.left;
        const x1 = padL + liveCtrl.cursor1Frac * pw;
        const x2 = padL + liveCtrl.cursor2Frac * pw;
        if (Math.abs(mx - x1) <= 14) { liveCtrl.cursorDrag = 1; canvas.setPointerCapture(e.pointerId); e.stopPropagation(); }
        else if (Math.abs(mx - x2) <= 14) { liveCtrl.cursorDrag = 2; canvas.setPointerCapture(e.pointerId); e.stopPropagation(); }
      });
      canvas.addEventListener('pointermove', (e) => {
        if (!liveCtrl.cursorDrag) return;
        const rect = canvas.getBoundingClientRect();
        const padL = 52, padR = 14;
        const pw = Math.max(20, rect.width - padL - padR);
        const f = Math.max(0, Math.min(1, (e.clientX - rect.left - padL) / pw));
        if (liveCtrl.cursorDrag === 1) liveCtrl.cursor1Frac = f;
        else liveCtrl.cursor2Frac = f;
        renderLiveCanvasFrame();
      });
      const endDrag = () => { liveCtrl.cursorDrag = 0; };
      canvas.addEventListener('pointerup', endDrag);
      canvas.addEventListener('pointercancel', endDrag);
    })();
    document.getElementById('hud-dmm')?.addEventListener('click', (e) => {
      liveCtrl.dmmOpen = !liveCtrl.dmmOpen;
      e.currentTarget.classList.toggle('active', liveCtrl.dmmOpen);
      const hud = document.getElementById('dmm-hud');
      if (hud) hud.style.display = liveCtrl.dmmOpen ? 'block' : 'none';
      updateFloatingDmm(liveCtrl.lastSignals, liveCtrl.rollSeries || lastSchemResult?.series || {}, liveCtrl.rollAxis || lastSchemResult?.axis || []);
    });
    document.getElementById('btn-dmm-close')?.addEventListener('click', () => {
      liveCtrl.dmmOpen = false;
      liveCtrl.dmmPick = null;
      liveCtrl.dmmPickComp = false;
      document.getElementById('hud-dmm')?.classList.remove('active');
      const hud = document.getElementById('dmm-hud');
      if (hud) hud.style.display = 'none';
      updateFloatingDmm(liveCtrl.lastSignals, liveCtrl.rollSeries || lastSchemResult?.series || {}, liveCtrl.rollAxis || lastSchemResult?.axis || []);
    });
    ['v', 'i', 'p'].forEach((m) => {
      document.getElementById(`btn-dmm-mode-${m}`)?.addEventListener('click', () => {
        liveCtrl.dmmMode = m;
        liveCtrl.dmmPick = null;
        if (m !== 'v' && !liveCtrl.dmmTargetComp) {
          const first = activeSheet()?.components?.[0]?.instanceId;
          if (first) liveCtrl.dmmTargetComp = first;
        }
        updateFloatingDmm(liveCtrl.lastSignals, liveCtrl.rollSeries || lastSchemResult?.series || {}, liveCtrl.rollAxis || lastSchemResult?.axis || []);
      });
    });
    document.getElementById('btn-dmm-pick-comp')?.addEventListener('click', () => {
      liveCtrl.dmmPickComp = !liveCtrl.dmmPickComp;
      liveCtrl.dmmPick = null;
      updateFloatingDmm(liveCtrl.lastSignals, liveCtrl.rollSeries || lastSchemResult?.series || {}, liveCtrl.rollAxis || lastSchemResult?.axis || []);
    });
    document.getElementById('btn-dmm-pos')?.addEventListener('click', () => {
      liveCtrl.dmmPickComp = false;
      liveCtrl.dmmPick = liveCtrl.dmmPick === 'pos' ? null : 'pos';
      updateFloatingDmm(liveCtrl.lastSignals, liveCtrl.rollSeries || lastSchemResult?.series || {}, liveCtrl.rollAxis || lastSchemResult?.axis || []);
    });
    document.getElementById('btn-dmm-neg')?.addEventListener('click', () => {
      liveCtrl.dmmPickComp = false;
      liveCtrl.dmmPick = liveCtrl.dmmPick === 'neg' ? null : 'neg';
      updateFloatingDmm(liveCtrl.lastSignals, liveCtrl.rollSeries || lastSchemResult?.series || {}, liveCtrl.rollAxis || lastSchemResult?.axis || []);
    });
    (() => {
      const hud = document.getElementById('dmm-hud');
      const head = document.getElementById('dmm-drag-head');
      if (!hud || !head) return;
      let drag = false, dx = 0, dy = 0;
      head.addEventListener('pointerdown', (e) => {
        if (e.target.id === 'btn-dmm-close') return;
        drag = true; dx = e.clientX - hud.offsetLeft; dy = e.clientY - hud.offsetTop;
        hud.style.right = 'auto';
        head.setPointerCapture?.(e.pointerId);
      });
      head.addEventListener('pointermove', (e) => {
        if (!drag) return;
        hud.style.left = Math.max(4, e.clientX - dx) + 'px';
        hud.style.top = Math.max(36, e.clientY - dy) + 'px';
      });
      head.addEventListener('pointerup', () => { drag = false; });
    })();
    document.getElementById('btn-schem-xy')?.addEventListener('click', (e) => {
      liveCtrl.xyMode = !liveCtrl.xyMode;
      e.currentTarget.classList.toggle('primary', liveCtrl.xyMode);
      const bar = document.getElementById('schem-xy-bar');
      if (bar) bar.style.display = liveCtrl.xyMode ? 'flex' : 'none';
      if (liveCtrl.running) renderLiveCanvasFrame(); else renderSchemPlot();
    });
    document.getElementById('sel-xy-x')?.addEventListener('change', (e) => {
      liveCtrl.xyX = e.target.value;
      if (liveCtrl.running) renderLiveCanvasFrame(); else renderSchemPlot();
    });
    document.getElementById('sel-xy-y')?.addEventListener('change', (e) => {
      liveCtrl.xyY = e.target.value;
      if (liveCtrl.running) renderLiveCanvasFrame(); else renderSchemPlot();
    });

    document.getElementById('btn-bypass')?.addEventListener('click', cycleBypassSelected);
    document.getElementById('btn-power-flow')?.addEventListener('click', async () => {
      const bar = document.getElementById('power-flow-banner');
      if (!bar) return;
      if (bar.style.display === 'flex') { bar.style.display = 'none'; return; }
      bar.style.display = 'flex';
      bar.textContent = 'Computing power & SOA ledger...';
      const resp = await fetch('/api/schematic/power-soa', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ document: currentSchem })
      });
      const ps = await resp.json();
      if (resp.ok) renderPowerFlowBanner(ps);
      else bar.textContent = 'Power/SOA error: ' + (ps.error || resp.status);
    });

    document.getElementById('btn-auto-step')?.addEventListener('click', async () => {
      const resp = await fetch('/api/schematic/auto-timestep', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ document: currentSchem })
      });
      const data = await resp.json();
      if (resp.ok) {
        liveCtrl.dtS = data.step_s;
        updateNotesChip([data.reason]);
        alert(`Auto Timestep Advisor:\n${data.reason}`);
      } else {
        alert('Auto Step failed: ' + (data.error || resp.status));
      }
    });

    document.getElementById('btn-import-ext')?.addEventListener('click', () => document.getElementById('file-import-ext')?.click());
    document.getElementById('file-import-ext')?.addEventListener('change', async (e) => {
      const file = e.target.files?.[0];
      if (!file) return;
      const text = await file.text();
      const resp = await fetch('/api/schematic/import-external', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ fileName: file.name, content: text })
      });
      const data = await resp.json();
      e.target.value = '';
      if (!resp.ok) { alert('Import failed: ' + (data.error || resp.status)); return; }
      pushUndo();
      currentSchem = data.document;
      activeSheetId = currentSchem.rootSheet?.sheetId || 'root';
      selectedInstance = null;
      updateNotesChip([`Imported ${data.source_format}: ${data.mapped_component_count} parts, ${data.net_count} nets`, ...(data.warnings || [])]);
      refreshAllSchematicViews();
      runSchematicSim();
    });

    document.getElementById('btn-html-report')?.addEventListener('click', async () => {
      const resp = await fetch('/api/report/html', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          circuitName: currentSchem.name || 'Spice V2 Schematic',
          document: currentSchem,
          notes: liveCtrl.notes
        })
      });
      const data = await resp.json();
      if (!resp.ok) { alert('Report error: ' + (data.error || resp.status)); return; }
      const blob = new Blob([data.html], { type: 'text/html' });
      const url = URL.createObjectURL(blob);
      const a = document.createElement('a');
      a.href = url;
      a.download = `${(currentSchem.name || 'spice-report').replace(/\s+/g, '_')}.report.html`;
      a.click();
      setTimeout(() => URL.revokeObjectURL(url), 4000);
    });

    document.getElementById('btn-share-interactive-html')?.addEventListener('click', async () => {
      const resp = await fetch('/api/schematic/export-interactive-html', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          document: currentSchem,
          analysis: document.getElementById('schem-analysis')?.value || 'tran',
          datasetId: lastSchemResult?.dataset_id || null,
          colorWiresByVoltage: document.getElementById('chk-live-look')?.checked ?? true,
          activeSheetId: activeSheet()?.sheetId || 'root'
        })
      });
      if (!resp.ok) { alert('Interactive Share export failed: ' + resp.status); return; }
      const html = await resp.text();
      const blob = new Blob([html], { type: 'text/html' });
      const url = URL.createObjectURL(blob);
      const a = document.createElement('a');
      a.href = url;
      a.download = `${(currentSchem.name || 'spice_circuit').replace(/\s+/g, '_')}_interactive.html`;
      a.click();
      setTimeout(() => URL.revokeObjectURL(url), 4000);
    });

    document.getElementById('inp-sig-filter')?.addEventListener('input', (e) => {
      const q = (e.target.value || '').trim().toLowerCase();
      document.querySelectorAll('#schem-signals .chip').forEach((chip) => {
        chip.style.display = (!q || chip.textContent.toLowerCase().includes(q)) ? '' : 'none';
      });
    });

    document.getElementById('schem-signals')?.addEventListener('mouseover', (e) => {
      const chip = e.target.closest('.chip');
      const svg = getSchematicSvg();
      if (!svg) return;
      const m = chip ? chip.textContent.match(/v\(([^)]+)\)/i) : null;
      svg.querySelectorAll('g.spice-net').forEach((netG) => {
        const dn = (netG.getAttribute('data-net') || '').toLowerCase();
        const en = (netG.getAttribute('data-effective-net') || dn).toLowerCase();
        const hit = !!(m && (dn === m[1].toLowerCase() || en === m[1].toLowerCase()));
        netG.classList.toggle('live-hover', hit);
      });
    });
    document.getElementById('schem-signals')?.addEventListener('mouseleave', () => {
      const svg = getSchematicSvg();
      if (!svg) return;
      svg.querySelectorAll('g.spice-net.live-hover').forEach((el) => el.classList.remove('live-hover'));
    });

    document.getElementById('schem-notes-chip')?.addEventListener('click', () => {
      if (liveCtrl.notes.length > 0) alert('Spice V2 Simulation & Audit Notes:\n\n• ' + liveCtrl.notes.join('\n• '));
    });

    // 17 Interactive Engineering Calculators Modal
    const CALC_DEFS = [
      { id: 'rc', name: '1. RC Low/High-Pass Filter', fields: [['R (Ω)', 1000], ['C (F)', 1e-6]], calc: (a, b) => `fc = ${fmtSiAxis(1 / (2 * Math.PI * a * b), 'Hz')} · τ = ${fmtSiAxis(a * b, 's')}` },
      { id: 'rl', name: '2. RL Filter Cutoff', fields: [['R (Ω)', 100], ['L (H)', 1e-3]], calc: (a, b) => `fc = ${fmtSiAxis(a / (2 * Math.PI * b), 'Hz')} · τ = ${fmtSiAxis(b / a, 's')}` },
      { id: 'lc', name: '3. LC Resonant Tank', fields: [['L (H)', 10e-6], ['C (F)', 100e-9]], calc: (a, b) => `f0 = ${fmtSiAxis(1 / (2 * Math.PI * Math.sqrt(a * b)), 'Hz')} · Z0 = ${fmtSiAxis(Math.sqrt(a / b), 'Ω')}` },
      { id: 'div', name: '4. Voltage Divider', fields: [['Vin (V)', 12], ['R1 (Ω)', 10000], ['R2 (Ω)', 4700]], calc: (v, r1, r2) => `Vout = ${(v * r2 / (r1 + r2)).toFixed(4)} V · Rth = ${fmtSiAxis((r1 * r2) / (r1 + r2), 'Ω')}` },
      { id: 'opni', name: '5. Non-Inverting Op-Amp', fields: [['Rf (Ω)', 20000], ['Rg (Ω)', 10000]], calc: (rf, rg) => `Av = ${(1 + rf / rg).toFixed(3)} V/V (${(20 * Math.log10(1 + rf / rg)).toFixed(2)} dB)` },
      { id: 'opin', name: '6. Inverting Op-Amp', fields: [['Rf (Ω)', 20000], ['Rin (Ω)', 10000]], calc: (rf, ri) => `Av = ${(-rf / ri).toFixed(3)} V/V (${(20 * Math.log10(rf / ri)).toFixed(2)} dB)` },
      { id: 'buck', name: '7. Buck Converter Sizing', fields: [['Vin (V)', 12], ['Vout (V)', 5], ['fsw (Hz)', 100000], ['ΔI (A)', 0.5]], calc: (vi, vo, f, di) => `D = ${(100 * vo / vi).toFixed(1)}% · L = ${fmtSiAxis((vi - vo) * (vo / vi) / (f * di), 'H')}` },
      { id: 'boost', name: '8. Boost Converter Sizing', fields: [['Vin (V)', 5], ['Vout (V)', 12], ['fsw (Hz)', 100000], ['ΔI (A)', 0.5]], calc: (vi, vo, f, di) => `D = ${(100 * (1 - vi / vo)).toFixed(1)}% · L = ${fmtSiAxis(vi * (1 - vi / vo) / (f * di), 'H')}` },
      { id: 'led', name: '9. LED Series Resistor', fields: [['Vs (V)', 5], ['Vf (V)', 2.1], ['If (A)', 0.02]], calc: (vs, vf, i) => `R = ${fmtSiAxis((vs - vf) / i, 'Ω')} · P_R = ${fmtSiAxis((vs - vf) * i, 'W')}` },
      { id: 'therm', name: '10. Thermal Junction Temp', fields: [['Ta (°C)', 25], ['Pd (W)', 1.5], ['RθJA (°C/W)', 62]], calc: (ta, p, r) => `Tj = ${(ta + p * r).toFixed(1)} °C` },
      { id: 'dbm', name: '11. dBm ↔ Watts / Vrms (50Ω)', fields: [['Power (dBm)', 10]], calc: (dbm) => { const w = Math.pow(10, (dbm - 30) / 10); return `P = ${fmtSiAxis(w, 'W')} · Vrms = ${fmtSiAxis(Math.sqrt(w * 50), 'V')}`; } },
      { id: 'ipc', name: '12. IPC-2221 Trace Width (1oz)', fields: [['Current (A)', 2.0], ['ΔT (°C)', 10]], calc: (i, dt) => { const areaMil2 = Math.pow(i / (0.048 * Math.pow(dt, 0.44)), 1 / 0.725); const wMil = areaMil2 / 1.378; return `External Width ≈ ${wMil.toFixed(1)} mil (${(wMil * 0.0254).toFixed(2)} mm)`; } },
      { id: 'pad', name: '13. Pi Attenuator Pad', fields: [['Atten (dB)', 6], ['Z0 (Ω)', 50]], calc: (db, z0) => { const k = Math.pow(10, db / 20); const r1 = z0 * (k + 1) / (k - 1); const r2 = z0 * (k * k - 1) / (2 * k); return `Rshunt = ${r1.toFixed(2)} Ω · Rseries = ${r2.toFixed(2)} Ω`; } },
      { id: '555', name: '14. 555 Astable Timer', fields: [['R1 (Ω)', 1000], ['R2 (Ω)', 10000], ['C (F)', 100e-9]], calc: (r1, r2, c) => `f = ${fmtSiAxis(1.44 / ((r1 + 2 * r2) * c), 'Hz')} · Duty = ${(100 * (r1 + r2) / (r1 + 2 * r2)).toFixed(1)}%` },
      { id: 'snub', name: '15. RC Snubber Network', fields: [['Lparasitic (H)', 100e-9], ['Cparasitic (F)', 200e-12]], calc: (l, c) => `Rsnub ≈ ${fmtSiAxis(Math.sqrt(l / c), 'Ω')} · Csnub ≈ ${fmtSiAxis(3 * c, 'F')}` },
      { id: 'lmatch', name: '16. L-Match Network (Rs < Rl)', fields: [['Rs (Ω)', 50], ['Rl (Ω)', 200], ['f (Hz)', 100e6]], calc: (rs, rl, f) => { const q = Math.sqrt(Math.max(0, rl / rs - 1)); const w = 2 * Math.PI * f; return `Q = ${q.toFixed(2)} · Lser = ${fmtSiAxis((q * rs) / w, 'H')} · Cshunt = ${fmtSiAxis(q / (w * rl), 'F')}`; } },
      { id: 'react', name: '17. Capacitive & Inductive Reactance', fields: [['f (Hz)', 1000], ['C (F)', 1e-6], ['L (H)', 10e-3]], calc: (f, c, l) => `Xc = ${fmtSiAxis(1 / (2 * Math.PI * f * c), 'Ω')} · Xl = ${fmtSiAxis(2 * Math.PI * f * l, 'Ω')}` }
    ];

    document.getElementById('btn-calculators')?.addEventListener('click', () => {
      let modal = document.getElementById('calc-modal');
      if (!modal) {
        modal = document.createElement('div');
        modal.id = 'calc-modal';
        modal.style.cssText = 'position:fixed;inset:0;background:rgba(2,6,23,0.75);display:flex;align-items:center;justify-content:center;z-index:9999';
        modal.innerHTML = `<div style="background:#0f172a;border:1px solid #334155;border-radius:12px;width:620px;max-width:94vw;max-height:85vh;overflow:auto;padding:18px;color:#f1f5f9">
          <div style="display:flex;justify-content:space-between;align-items:center;margin-bottom:12px">
            <h3 style="margin:0;font-size:15px">Spice V2 Engineering Calculators (17 Tools)</h3>
            <button id="calc-close" class="icon-btn">Close</button>
          </div>
          <select id="calc-select" style="width:100%;margin-bottom:12px;padding:6px;background:#1e293b;color:#f1f5f9;border:1px solid #334155;border-radius:6px"></select>
          <div id="calc-fields" style="display:grid;grid-template-columns:1fr 1fr;gap:8px;margin-bottom:12px"></div>
          <div id="calc-out" style="padding:10px 12px;background:#1e293b;border:1px solid #38bdf8;border-radius:8px;font-weight:700;font-size:13px"></div>
        </div>`;
        document.body.appendChild(modal);
        const sel = modal.querySelector('#calc-select');
        CALC_DEFS.forEach((c, idx) => {
          const opt = document.createElement('option');
          opt.value = String(idx);
          opt.textContent = c.name;
          sel.appendChild(opt);
        });
        function renderCalc(idx) {
          const def = CALC_DEFS[idx];
          const box = modal.querySelector('#calc-fields');
          box.innerHTML = '';
          const inputs = def.fields.map(([lbl, defVal]) => {
            const wrap = document.createElement('label');
            wrap.style.cssText = 'display:flex;flex-direction:column;font-size:11.5px;gap:4px';
            wrap.innerHTML = `<span>${lbl}</span><input type="number" step="any" value="${defVal}" style="padding:5px;background:#1e293b;color:#f1f5f9;border:1px solid #334155;border-radius:6px">`;
            box.appendChild(wrap);
            return wrap.querySelector('input');
          });
          const recompute = () => {
            const vals = inputs.map((i) => Number(i.value));
            modal.querySelector('#calc-out').textContent = def.calc(...vals);
          };
          inputs.forEach((i) => i.addEventListener('input', recompute));
          recompute();
        }
        sel.addEventListener('change', () => renderCalc(Number(sel.value)));
        modal.querySelector('#calc-close').addEventListener('click', () => { modal.style.display = 'none'; });
        renderCalc(0);
      }
      modal.style.display = 'flex';
    });

    // Global shortcuts: Ctrl+Shift+D = Bypass Part, Alt+E = Power Flow Ledger
    window.addEventListener('keydown', (e) => {
      if ((e.ctrlKey || e.metaKey) && e.shiftKey && e.key.toLowerCase() === 'd') {
        e.preventDefault();
        cycleBypassSelected();
      } else if (e.altKey && e.key.toLowerCase() === 'e') {
        e.preventDefault();
        document.getElementById('btn-power-flow')?.click();
      }
    });

    // ---- PHASE 2: DIGITS, LIVE TOLERANCE BAND, MINIMAP, PIN/WIRE TOOLTIP, EXAMPLES(1005), PART WIZARD, MODEL COMPARE & MCU BUCK ----
    document.getElementById('sel-wave-digits')?.addEventListener('change', (e) => {
      window.__spiceWaveDigits = e.target.value;
      if (typeof schemWaveViewer !== 'undefined' && schemWaveViewer?.render) schemWaveViewer.render();
      applyLiveLookOverlay(liveCtrl.lastSignals, liveCtrl.lastPowerSoa, liveCtrl.lastNetCurrents);
    });

    document.getElementById('btn-tol-band')?.addEventListener('click', async () => {
      const btn = document.getElementById('btn-tol-band');
      if (btn) btn.textContent = 'Tol...';
      try {
        const resp = await fetch('/api/schematic/tolerance-band', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ document: currentSchem, toleranceFraction: 0.05, corners: 9 })
        });
        const data = await resp.json();
        if (!resp.ok) throw new Error(data.error || resp.status);
        const canvas = document.getElementById('schem-canvas');
        if (canvas && typeof drawPlot === 'function') {
          drawPlot(canvas, data.axis, { [data.signal]: data.mean }, [data.signal], false, false, false, {
            min: data.min, max: data.max, mean: data.mean, plus3_sigma: data.plus3_sigma, minus3_sigma: data.minus3_sigma
          });
        }
        updateNotesChip([`Live Tolerance Band (±${data.tolerance_pct.toFixed(1)}%, ${data.run_count} corners) on ${data.signal}`]);
      } catch (err) {
        alert('Tolerance Band error: ' + err.message);
      } finally {
        if (btn) btn.textContent = 'Tol Band';
      }
    });

    // Rich Pin / Wire / Component hover live V/I/W/Pk-Pk tooltip + live-colored Schematic Minimap
    (function setupStageTooltipAndMinimap() {
      const stage = document.getElementById('schem-stage');
      const svgHost = document.getElementById('svg-host');
      if (!stage || !svgHost) return;
      const tip = document.createElement('div');
      tip.id = 'schem-hover-tip';
      tip.style.cssText = 'position:fixed;pointer-events:none;z-index:9000;display:none;background:rgba(10,16,30,0.96);border:1px solid #38bdf8;border-radius:8px;padding:6px 10px;font-size:11px;line-height:1.45;color:#f1f5f9;font-family:monospace;box-shadow:0 6px 20px rgba(0,0,0,0.45);max-width:340px';
      document.body.appendChild(tip);

      function getTransientStatsForNet(dispNet, effNet) {
        const sr = typeof lastSchemResult !== 'undefined' ? lastSchemResult : null;
        if (!sr || sr.is_complex || !sr.series) return null;
        const cands = [`v(${(effNet || dispNet).toLowerCase()})`, `v(${(dispNet || '').toLowerCase()})`];
        for (const [k, arr] of Object.entries(sr.series)) {
          if (cands.includes(k.toLowerCase()) && Array.isArray(arr) && arr.length > 2) {
            let mn = Infinity, mx = -Infinity;
            for (let i = 0; i < arr.length; i++) {
              if (arr[i] < mn) mn = arr[i];
              if (arr[i] > mx) mx = arr[i];
            }
            if (Number.isFinite(mn) && Number.isFinite(mx)) return { min: mn, max: mx, pp: mx - mn };
          }
        }
        return null;
      }

      let lastHoveredNet = null;
      stage.addEventListener('mousemove', (e) => {
        const pinEl = e.target.closest?.('circle.spice-pin');
        const netEl = e.target.closest?.('g.spice-net');
        const instEl = e.target.closest?.('g.spice-component');
        const ps = liveCtrl.lastPowerSoa;
        const sigs = liveCtrl.lastSignals || {};

        if (lastHoveredNet && lastHoveredNet !== netEl) {
          lastHoveredNet.classList.remove('live-hover');
          lastHoveredNet = null;
        }
        if (netEl) {
          netEl.classList.add('live-hover');
          lastHoveredNet = netEl;
        }

        const placeTip = () => {
          tip.style.display = 'block';
          tip.style.left = Math.min(window.innerWidth - 350, e.clientX + 16) + 'px';
          tip.style.top = Math.min(window.innerHeight - 90, e.clientY + 16) + 'px';
        };

        if (pinEl) {
          const inst = pinEl.getAttribute('data-instance') || '';
          const pin = pinEl.getAttribute('data-pin') || '';
          const dispNet = pinEl.getAttribute('data-net') || '';
          const effNet = pinEl.getAttribute('data-effective-net') || dispNet;
          const v = lookupNetVoltage(sigs, dispNet, effNet) ?? Number(pinEl.getAttribute('data-voltage'));
          const col = Number.isFinite(v) ? voltageToLiveColor(v, liveCtrl.maxAbsV) : '#64748b';
          const rec = (ps && Array.isArray(ps.components))
            ? ps.components.find((c) => (c.id || '').toLowerCase() === inst.toLowerCase())
            : null;
          const sw = `<span style="display:inline-block;width:8px;height:8px;border-radius:50%;background:${col};margin-right:5px;vertical-align:middle"></span>`;
          let html = `<div>${sw}<b>${inst}.${pin}</b> · Net <b>${dispNet || 'unconnected'}</b></div>`;
          if (Number.isFinite(v)) html += `<div>V = <b style="color:${col}">${fmtSiAxis(v, 'V')}</b></div>`;
          if (rec) html += `<div>I(${rec.id}) = <b>${fmtSiAxis(rec.currentA, 'A')}</b> · P = <b>${fmtSiAxis(rec.powerW, 'W')}</b>${rec.overstressed ? ' <span style="color:#f87171">[SOA!]</span>' : ''}</div>`;
          tip.innerHTML = html;
          placeTip();
          return;
        }

        if (instEl) {
          const id = instEl.getAttribute('data-instance') || '';
          const kind = instEl.getAttribute('data-kind') || '';
          const bypass = instEl.getAttribute('data-bypass') || '';
          const rec = (ps && Array.isArray(ps.components))
            ? ps.components.find((c) => (c.id || '').toLowerCase() === id.toLowerCase())
            : null;
          const curAttr = Number(instEl.getAttribute('data-current'));
          const pwrAttr = Number(instEl.getAttribute('data-power'));
          const iVal = rec ? rec.currentA : (Number.isFinite(curAttr) ? curAttr : NaN);
          const pVal = rec ? rec.powerW : (Number.isFinite(pwrAttr) ? pwrAttr : NaN);
          let html = `<div><b>${id}</b> <span style="color:#94a3b8">(${kind.replace('spice.', '')})</span>${bypass ? ` <span style="color:#fbbf24">[${bypass.toUpperCase()}]</span>` : ''}</div>`;
          if (rec && Number.isFinite(rec.voltageV)) html += `<div>ΔV = <b>${fmtSiAxis(rec.voltageV, 'V')}</b> · I = <b>${fmtSiAxis(iVal, 'A')}</b></div>`;
          else if (Number.isFinite(iVal)) html += `<div>I = <b>${fmtSiAxis(iVal, 'A')}</b></div>`;
          if (Number.isFinite(pVal)) {
            const soaTag = rec?.overstressed ? ' <span style="color:#f87171;font-weight:700">[SOA OVERSTRESS]</span>' : ' <span style="color:#4ade80">[SOA OK]</span>';
            html += `<div>P = <b>${fmtSiAxis(pVal, 'W')}</b>${soaTag}</div>`;
          }
          tip.innerHTML = html;
          placeTip();
          return;
        }

        if (netEl) {
          const dispNet = netEl.getAttribute('data-net') || '';
          const effNet = netEl.getAttribute('data-effective-net') || dispNet;
          const v = lookupNetVoltage(sigs, dispNet, effNet) ?? Number(netEl.getAttribute('data-voltage'));
          const iNet = lookupNetCurrent(liveCtrl.lastNetCurrents, dispNet, effNet);
          const col = Number.isFinite(v) ? voltageToLiveColor(v, liveCtrl.maxAbsV) : '#64748b';
          const sw = `<span style="display:inline-block;width:9px;height:9px;border-radius:50%;background:${col};margin-right:5px;vertical-align:middle"></span>`;
          let html = `<div>${sw}<b>Net: ${dispNet}</b></div>`;
          if (Number.isFinite(v)) html += `<div>V = <b style="color:${col}">${fmtSiAxis(v, 'V')}</b>${Math.abs(iNet) > 1e-9 ? ` · I ≈ <b>${fmtSiAxis(Math.abs(iNet), 'A')}</b>` : ''}</div>`;
          const stats = getTransientStatsForNet(dispNet, effNet);
          if (stats && stats.pp > 1e-6) {
            html += `<div style="color:#94a3b8">Min ${fmtSiAxis(stats.min, 'V')} · Max ${fmtSiAxis(stats.max, 'V')} · Pk-Pk ${fmtSiAxis(stats.pp, 'V')}</div>`;
          }
          tip.innerHTML = html;
          placeTip();
          return;
        }
        tip.style.display = 'none';
      });
      stage.addEventListener('mouseleave', () => {
        tip.style.display = 'none';
        if (lastHoveredNet) { lastHoveredNet.classList.remove('live-hover'); lastHoveredNet = null; }
      });

      const mini = document.createElement('div');
      mini.id = 'schem-minimap';
      mini.title = 'Live Schematic Overview';
      mini.style.cssText = 'position:absolute;right:12px;bottom:76px;width:154px;height:96px;background:rgba(10,16,30,0.90);border:1px solid #334155;border-radius:8px;overflow:hidden;pointer-events:none;padding:3px;z-index:20;box-shadow:0 4px 14px rgba(0,0,0,0.35)';
      if (getComputedStyle(stage).position === 'static') stage.style.position = 'relative';
      stage.appendChild(mini);
      const syncMinimap = () => {
        const svg = getSchematicSvg();
        if (!svg) return;
        const clone = svg.cloneNode(true);
        clone.setAttribute('width', '148');
        clone.setAttribute('height', '90');
        clone.querySelectorAll('.spice-wire-flow').forEach((n) => n.remove());
        mini.innerHTML = '';
        mini.appendChild(clone);
      };
      window.__syncSchemMinimap = syncMinimap;
      new MutationObserver(syncMinimap).observe(svgHost, { childList: true });
      syncMinimap();
    })();

    // Helper for Phase 2 modals
    function createToolModal(id, title, bodyHtml) {
      let modal = document.getElementById(id);
      if (!modal) {
        modal = document.createElement('div');
        modal.id = id;
        modal.style.cssText = 'position:fixed;inset:0;background:rgba(2,6,23,0.78);display:flex;align-items:center;justify-content:center;z-index:9999';
        modal.innerHTML = `<div style="background:#0f172a;border:1px solid #334155;border-radius:12px;width:760px;max-width:95vw;max-height:88vh;overflow:auto;padding:18px;color:#f1f5f9">
          <div style="display:flex;justify-content:space-between;align-items:center;margin-bottom:12px">
            <h3 style="margin:0;font-size:15px">${title}</h3>
            <button data-close="1" class="icon-btn">Close</button>
          </div>
          ${bodyHtml}
        </div>`;
        modal.querySelector('[data-close="1"]').addEventListener('click', () => { modal.style.display = 'none'; });
        document.body.appendChild(modal);
      }
      modal.style.display = 'flex';
      return modal;
    }

    // 1. Curated Examples Browser (1,005 circuits across 26 categories)
    document.getElementById('btn-examples-120')?.addEventListener('click', async () => {
      const modal = createToolModal('examples-120-modal', 'Spice V2 Curated Examples Library (1,005 Verified Circuits · 26 Categories)', `
        <div style="display:flex;gap:8px;margin-bottom:8px;align-items:center">
          <select id="ex120-cat" style="padding:6px;background:#1e293b;color:#f1f5f9;border:1px solid #334155;border-radius:6px"><option value="all">All Categories (1,005)</option></select>
          <input id="ex120-q" placeholder="Search 1,005 circuits (e.g. buck, riaa, xtal, pid, pdn, igbt, gyrator, i2c)..." style="flex:1;padding:6px;background:#1e293b;color:#f1f5f9;border:1px solid #334155;border-radius:6px" />
          <span id="ex120-count" style="font-size:11px;color:#94a3b8;white-space:nowrap"></span>
        </div>
        <div id="ex120-list" style="display:grid;grid-template-columns:1fr 1fr;gap:8px;max-height:62vh;overflow:auto"></div>
      `);
      const catSel = modal.querySelector('#ex120-cat');
      const qInp = modal.querySelector('#ex120-q');
      const countEl = modal.querySelector('#ex120-count');
      const listEl = modal.querySelector('#ex120-list');
      async function refreshEx() {
        const url = `/api/examples?category=${encodeURIComponent(catSel.value)}&q=${encodeURIComponent(qInp.value)}`;
        const data = await (await fetch(url)).json();
        if (catSel.options.length <= 1 && Array.isArray(data.categories)) {
          const counts = data.category_counts || {};
          data.categories.forEach((c) => {
            const o = document.createElement('option');
            o.value = c;
            o.textContent = counts[c] ? `${c} (${counts[c]})` : c;
            catSel.appendChild(o);
          });
        }
        const rows = data.examples || [];
        const shown = rows.slice(0, 200);
        if (countEl) countEl.textContent = rows.length > 200 ? `Showing 200 of ${rows.length}` : `${rows.length} circuits`;
        listEl.innerHTML = '';
        shown.forEach((ex) => {
          const card = document.createElement('div');
          card.style.cssText = 'background:#1e293b;border:1px solid #334155;border-radius:8px;padding:10px;display:flex;flex-direction:column;gap:5px';
          const noteHtml = ex.notes ? `<div style="font-size:10.5px;color:#cbd5e1;opacity:0.85">${ex.notes}</div>` : '';
          card.innerHTML = `<div style="font-weight:700;font-size:12.5px;color:#38bdf8">${ex.name}</div><div style="font-size:11px;color:#94a3b8">${ex.description}</div>${noteHtml}<div style="font-size:10px;color:#64748b">${ex.category} · ${ex.family || ex.category} · ${ex.analysis.toUpperCase()}</div><div style="display:flex;gap:6px;margin-top:4px"><button data-act="schem" class="icon-btn primary" style="padding:3px 8px;font-size:10.5px;flex:1">Open in Schematic</button><button data-act="deck" class="icon-btn" style="padding:3px 8px;font-size:10.5px;flex:1">Open Deck</button></div>`;
          card.querySelector('[data-act="deck"]').addEventListener('click', (ev) => {
            ev.stopPropagation();
            modal.style.display = 'none';
            const ed = document.getElementById('deck-editor');
            if (ed) ed.value = ex.netlist;
            document.querySelector('.tab-btn[data-tab="deck"]')?.click();
            if (typeof runDeckSim === 'function') runDeckSim();
          });
          card.querySelector('[data-act="schem"]').addEventListener('click', async (ev) => {
            ev.stopPropagation();
            const btn = ev.currentTarget;
            btn.textContent = 'Laying out...';
            try {
              const resp = await fetch('/api/schematic/auto-layout', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ netlist: ex.netlist, name: ex.id || ex.name })
              });
              const data = await resp.json();
              if (!resp.ok) throw new Error(data.error || resp.status);
              modal.style.display = 'none';
              if (typeof stopLiveSessionCleanly === 'function') stopLiveSessionCleanly();
              pushUndo();
              currentSchem = data.document;
              activeSheetId = currentSchem.rootSheet?.sheetId || 'root';
              selectedInstance = null;
              zoomState = { scale: 1.0, vb: null, baseVb: null };
              document.querySelector('.tab-btn[data-tab="schematic"]')?.click();
              refreshAllSchematicViews();
              if (typeof syncLiveFgSources === 'function') syncLiveFgSources();
              fitCanvas();
              updateNotesChip([`Auto-laid out ${data.component_count} parts across ${data.net_count} nets from '${ex.id}'`]);
              runSchematicSim();
            } catch (err) {
              alert('Auto-layout failed: ' + err.message);
              btn.textContent = 'Open in Schematic';
            }
          });
          listEl.appendChild(card);
        });
      }
      if (!modal.dataset.wired) {
        modal.dataset.wired = '1';
        catSel.addEventListener('change', refreshEx);
        qInp.addEventListener('input', refreshEx);
      }
      refreshEx();
    });

    // 2. Part Wizard Modal (Datasheet -> Calibrated SPICE .MODEL / .SUBCKT)
    document.getElementById('btn-part-wizard')?.addEventListener('click', () => {
      const modal = createToolModal('part-wizard-modal', 'Spice V2 Part Wizard (Datasheet → Calibrated SPICE Model)', `
        <div style="display:grid;grid-template-columns:1fr 1fr;gap:8px;margin-bottom:10px">
          <label style="font-size:11.5px">Device Family
            <select id="pw-fam" style="width:100%;padding:6px;background:#1e293b;color:#f1f5f9;border:1px solid #334155;border-radius:6px">
              <option value="diode">Diode (Si / Fast)</option>
              <option value="led">LED</option>
              <option value="zener">Zener Diode</option>
              <option value="schottky">Schottky Diode</option>
              <option value="npn">BJT NPN</option>
              <option value="pnp">BJT PNP</option>
              <option value="nmos">Power MOSFET NMOS</option>
              <option value="pmos">Power MOSFET PMOS</option>
              <option value="opamp">Op-Amp Macromodel</option>
              <option value="ldo">LDO Regulator</option>
              <option value="njf">JFET NJF</option>
            </select>
          </label>
          <label style="font-size:11.5px">Model Name
            <input id="pw-name" value="WIZ_1N4148" style="width:100%;padding:6px;background:#1e293b;color:#f1f5f9;border:1px solid #334155;border-radius:6px" />
          </label>
        </div>
        <div id="pw-params" style="display:grid;grid-template-columns:1fr 1fr 1fr;gap:8px;margin-bottom:10px"></div>
        <button id="pw-run" class="icon-btn sim-btn" style="margin-bottom:10px">Synthesize SPICE Model</button>
        <div id="pw-summary" style="font-size:12px;color:#4ade80;margin-bottom:6px"></div>
        <pre id="pw-card" style="background:#020617;border:1px solid #334155;border-radius:8px;padding:10px;font-size:11.5px;overflow:auto"></pre>
      `);
      const presets = {
        diode: [['vf_v', 0.72], ['if_a', 0.01], ['rs_ohm', 0.5], ['bv_v', 100]],
        led: [['vf_v', 2.1], ['if_a', 0.02], ['rs_ohm', 5.0]],
        zener: [['vf_v', 0.75], ['bv_v', 5.1], ['ibv_a', 0.005]],
        schottky: [['vf_v', 0.35], ['if_a', 0.1], ['rs_ohm', 0.2]],
        npn: [['hfe', 180], ['vaf_v', 100], ['ft_mhz', 300]],
        pnp: [['hfe', 140], ['vaf_v', 80], ['ft_mhz', 200]],
        nmos: [['vth_v', 1.8], ['rds_on_ohm', 0.04], ['vgs_test_v', 10]],
        pmos: [['vth_v', 2.0], ['rds_on_ohm', 0.08], ['vgs_test_v', 10]],
        opamp: [['aol_db', 100], ['gbw_hz', 5e6], ['rout_ohm', 50]],
        ldo: [['vout_v', 3.3], ['dropout_v', 0.3], ['iq_ma', 1.0]],
        njf: [['vp_v', 2.5], ['idss_ma', 10.0], ['lambda', 0.01]]
      };
      const famSel = modal.querySelector('#pw-fam');
      const box = modal.querySelector('#pw-params');
      function drawFields() {
        box.innerHTML = '';
        (presets[famSel.value] || []).forEach(([k, v]) => {
          const l = document.createElement('label');
          l.style.cssText = 'font-size:11px;display:flex;flex-direction:column;gap:3px';
          l.innerHTML = `<span>${k}</span><input data-k="${k}" type="number" step="any" value="${v}" style="padding:5px;background:#1e293b;color:#f1f5f9;border:1px solid #334155;border-radius:6px" />`;
          box.appendChild(l);
        });
      }
      if (!modal.dataset.wired) {
        modal.dataset.wired = '1';
        famSel.addEventListener('change', drawFields);
        modal.querySelector('#pw-run').addEventListener('click', async () => {
          const prms = {};
          box.querySelectorAll('input[data-k]').forEach((i) => { prms[i.dataset.k] = Number(i.value); });
          const resp = await fetch('/api/library/part-wizard', {
            method: 'POST', headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ deviceFamily: famSel.value, modelName: modal.querySelector('#pw-name').value, datasheetParams: prms })
          });
          const data = await resp.json();
          modal.querySelector('#pw-summary').textContent = data.summary || data.error || '';
          modal.querySelector('#pw-card').textContent = data.spiceCard || '';
        });
        drawFields();
      }
    });

    // 3. Model Compare Modal (C++26 Side-by-Side Device Curve Overlay)
    document.getElementById('btn-model-compare')?.addEventListener('click', () => {
      const modal = createToolModal('model-compare-modal', 'Spice V2 Model Compare (Native C++26 Characterization Bench)', `
        <div style="display:flex;gap:8px;margin-bottom:10px">
          <select id="mc-fam" style="padding:6px;background:#1e293b;color:#f1f5f9;border:1px solid #334155;border-radius:6px">
            <option value="diode">Diodes (Si vs Schottky vs LED)</option>
            <option value="nmos">MOSFETs (Logic-Level vs Power)</option>
            <option value="opamp">Op-Amps (1 MHz vs 10 MHz GBW)</option>
          </select>
          <button id="mc-run" class="icon-btn sim-btn">Run C++26 Comparison Bench</button>
        </div>
        <div id="mc-svg-wrap" style="background:#020617;border:1px solid #334155;border-radius:8px;padding:8px;margin-bottom:10px"></div>
        <div id="mc-table" style="font-size:12px"></div>
      `);
      if (!modal.dataset.wired) {
        modal.dataset.wired = '1';
        modal.querySelector('#mc-run').addEventListener('click', async () => {
          const fam = modal.querySelector('#mc-fam').value;
          const samples = fam === 'diode'
            ? [
                { modelName: 'D_SCHOTTKY', spiceCard: '.MODEL D_SCHOTTKY D(IS=1e-7 N=1.05 RS=0.2)' },
                { modelName: 'D_1N4148', spiceCard: '.MODEL D_1N4148 D(IS=2.52e-9 N=1.75 RS=0.57)' },
                { modelName: 'D_RED_LED', spiceCard: '.MODEL D_RED_LED D(IS=1e-18 N=2.0 RS=4.0)' }
              ]
            : fam === 'nmos'
            ? [
                { modelName: 'M_LOGIC', spiceCard: '.MODEL M_LOGIC NMOS(LEVEL=1 VTO=1.0 KP=10 LAMBDA=0.01)' },
                { modelName: 'M_POWER', spiceCard: '.MODEL M_POWER NMOS(LEVEL=1 VTO=2.5 KP=25 LAMBDA=0.01)' }
              ]
            : [
                { modelName: 'OP_1MHZ', spiceCard: '.SUBCKT OP_1MHZ inp inn out\nRin inp inn 1e7\nG1 0 m inp inn 100\nRp m 0 1k\nCp m 0 15.9u\nE1 o 0 m 0 1\nRout o out 50\n.ENDS' },
                { modelName: 'OP_10MHZ', spiceCard: '.SUBCKT OP_10MHZ inp inn out\nRin inp inn 1e7\nG1 0 m inp inn 100\nRp m 0 1k\nCp m 0 1.59u\nE1 o 0 m 0 1\nRout o out 50\n.ENDS' }
              ];
          const resp = await fetch('/api/library/model-compare', {
            method: 'POST', headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ deviceFamily: fam, models: samples })
          });
          const data = await resp.json();
          const colors = ['#38bdf8', '#4ade80', '#f472b6'];
          const profs = data.profiles || [];
          let xMin = Infinity, xMax = -Infinity, yMin = Infinity, yMax = -Infinity;
          profs.forEach((p) => {
            p.axis.forEach((x) => { if (Number.isFinite(x)) { xMin = Math.min(xMin, x); xMax = Math.max(xMax, x); } });
            p.values.forEach((y) => { if (Number.isFinite(y)) { yMin = Math.min(yMin, y); yMax = Math.max(yMax, y); } });
          });
          if (xMax === xMin) xMax += 1; if (yMax === yMin) yMax += 1;
          const W = 680, H = 200, pad = 34;
          const paths = profs.map((p, idx) => {
            const pts = p.axis.map((x, i) => {
              const px = pad + ((x - xMin) / (xMax - xMin)) * (W - 2 * pad);
              const py = H - pad - ((p.values[i] - yMin) / (yMax - yMin)) * (H - 2 * pad);
              return `${px.toFixed(1)},${py.toFixed(1)}`;
            }).join(' ');
            return `<polyline fill="none" stroke="${colors[idx % 3]}" stroke-width="2" points="${pts}" />`;
          }).join('');
          modal.querySelector('#mc-svg-wrap').innerHTML = `<svg viewBox="0 0 ${W} ${H}" width="100%">${paths}</svg>`;
          modal.querySelector('#mc-table').innerHTML = profs.map((p, idx) =>
            `<div style="margin:4px 0"><span style="color:${colors[idx % 3]};font-weight:700">${p.modelName}</span>: ` +
            Object.entries(p.keyFigures || {}).map(([k, v]) => `${k}=${Number(v).toPrecision(4)}`).join(' · ') + '</div>'
          ).join('');
        });
      }
    });

    // 4. Programmable Digital Buck MCU-in-the-Loop Modal
    document.getElementById('btn-mcu-buck')?.addEventListener('click', () => {
      const modal = createToolModal('mcu-buck-modal', 'Digital Buck Converter — Programmable PI-PWM MCU in the Loop (C++26 LiveSession)', `
        <div style="display:grid;grid-template-columns:repeat(4,1fr);gap:8px;margin-bottom:10px;font-size:11.5px">
          <label>Vin (V)<input id="mcu-vin" type="number" step="0.5" value="12" style="width:100%;padding:5px;background:#1e293b;color:#f1f5f9;border:1px solid #334155;border-radius:6px"/></label>
          <label>Target Vout (V)<input id="mcu-vref" type="number" step="0.1" value="5.0" style="width:100%;padding:5px;background:#1e293b;color:#f1f5f9;border:1px solid #334155;border-radius:6px"/></label>
          <label>PI Kp<input id="mcu-kp" type="number" step="0.01" value="0.06" style="width:100%;padding:5px;background:#1e293b;color:#f1f5f9;border:1px solid #334155;border-radius:6px"/></label>
          <label>PI Ki<input id="mcu-ki" type="number" step="10" value="140" style="width:100%;padding:5px;background:#1e293b;color:#f1f5f9;border:1px solid #334155;border-radius:6px"/></label>
        </div>
        <button id="mcu-run" class="icon-btn sim-btn" style="margin-bottom:10px">&#9654; Run Closed-Loop MCU Co-Simulation</button>
        <div id="mcu-summary" style="font-size:12px;color:#4ade80;margin-bottom:8px"></div>
        <div id="mcu-plot" style="background:#020617;border:1px solid #334155;border-radius:8px;padding:8px"></div>
      `);
      if (!modal.dataset.wired) {
        modal.dataset.wired = '1';
        modal.querySelector('#mcu-run').addEventListener('click', async () => {
          const resp = await fetch('/api/schematic/simulate-mcu', {
            method: 'POST', headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({
              vinVolts: Number(modal.querySelector('#mcu-vin').value),
              targetVoutVolts: Number(modal.querySelector('#mcu-vref').value),
              kp: Number(modal.querySelector('#mcu-kp').value),
              ki: Number(modal.querySelector('#mcu-ki').value),
              loadStepTimeS: 2.5e-3,
              loadStepResistanceOhms: 5.0
            })
          });
          const d = await resp.json();
          modal.querySelector('#mcu-summary').textContent = d.summary || d.error || '';
          if (Array.isArray(d.time_s) && d.time_s.length > 1) {
            const W = 680, H = 200, pad = 28;
            const tMax = d.time_s[d.time_s.length - 1] || 1;
            const vMax = Math.max(6, ...d.vout_v) * 1.1;
            const vPts = d.time_s.map((t, i) => `${(pad + (t / tMax) * (W - 2 * pad)).toFixed(1)},${(H - pad - (d.vout_v[i] / vMax) * (H - 2 * pad)).toFixed(1)}`).join(' ');
            const dPts = d.time_s.map((t, i) => `${(pad + (t / tMax) * (W - 2 * pad)).toFixed(1)},${(H - pad - (d.duty_pct[i] / 100) * (H - 2 * pad)).toFixed(1)}`).join(' ');
            modal.querySelector('#mcu-plot').innerHTML =
              `<svg viewBox="0 0 ${W} ${H}" width="100%">` +
              `<polyline fill="none" stroke="#38bdf8" stroke-width="2" points="${vPts}" />` +
              `<polyline fill="none" stroke="#fbbf24" stroke-width="1.5" stroke-dasharray="4 3" points="${dPts}" />` +
              `<text x="34" y="18" fill="#38bdf8" font-size="11">V(out) final=${d.final_vout_v.toFixed(3)}V</text>` +
              `<text x="220" y="18" fill="#fbbf24" font-size="11">MCU PWM Duty=${d.final_duty_pct.toFixed(1)}%</text></svg>`;
          }
        });
      }
    });

    // ---- WAVE 12: RF VNA / SMITH CHART & HARMONIC BALANCE STUDIO ----
    let lastVnaData = null;

    function drawSmithChartSvg(s11) {
      const sz = 240, cx = 120, cy = 120, R = 98;
      let svg = `<svg viewBox="0 0 ${sz} ${sz}" width="240" height="240">`;
      svg += `<circle cx="${cx}" cy="${cy}" r="${R}" fill="#0f172a" stroke="#475569" stroke-width="1.4" />`;
      svg += `<line x1="${cx - R}" y1="${cy}" x2="${cx + R}" y2="${cy}" stroke="#334155" stroke-width="1" />`;
      // Constant resistance circles: r = 0.2, 0.5, 1, 2, 5
      [0.2, 0.5, 1.0, 2.0, 5.0].forEach(rv => {
        const cr = R / (1 + rv);
        const ccx = cx + R - cr;
        svg += `<circle cx="${ccx.toFixed(1)}" cy="${cy}" r="${cr.toFixed(1)}" fill="none" stroke="#1e293b" stroke-width="1" />`;
      });
      // Constant reactance arcs clipped to unit circle
      svg += `<defs><clipPath id="smith-clip"><circle cx="${cx}" cy="${cy}" r="${R}" /></clipPath></defs>`;
      svg += `<g clip-path="url(#smith-clip)">`;
      [0.5, 1.0, 2.0].forEach(xv => {
        const xr = R / xv;
        svg += `<circle cx="${cx + R}" cy="${(cy - xr).toFixed(1)}" r="${xr.toFixed(1)}" fill="none" stroke="#1e293b" stroke-width="1" />`;
        svg += `<circle cx="${cx + R}" cy="${(cy + xr).toFixed(1)}" r="${xr.toFixed(1)}" fill="none" stroke="#1e293b" stroke-width="1" />`;
      });
      if (Array.isArray(s11) && s11.length > 0) {
        const pts = s11.map(p => `${(cx + p.re * R).toFixed(1)},${(cy - p.im * R).toFixed(1)}`).join(' ');
        svg += `<polyline fill="none" stroke="#38bdf8" stroke-width="2" points="${pts}" />`;
        const p0 = s11[0], pn = s11[s11.length - 1];
        svg += `<circle cx="${(cx + p0.re * R).toFixed(1)}" cy="${(cy - p0.im * R).toFixed(1)}" r="3.5" fill="#22c55e" />`;
        svg += `<circle cx="${(cx + pn.re * R).toFixed(1)}" cy="${(cy - pn.im * R).toFixed(1)}" r="3.5" fill="#f43f5e" />`;
      }
      svg += `</g>`;
      svg += `<text x="${cx}" y="14" text-anchor="middle" fill="#94a3b8" font-family="monospace" font-size="9">Smith S11 (G=start, R=stop)</text>`;
      svg += `</svg>`;
      return svg;
    }

    function drawVnaBodeSvg(freqs, s11, s21) {
      const W = 520, H = 220, padL = 44, padR = 16, padT = 24, padB = 28;
      if (!Array.isArray(freqs) || freqs.length < 2) return '<div style="color:#64748b">No sweep data</div>';
      const lf0 = Math.log10(Math.max(1e-3, freqs[0]));
      const lf1 = Math.log10(Math.max(1e-3, freqs[freqs.length - 1]));
      const dbMin = -60, dbMax = 5;
      const mapX = f => padL + ((Math.log10(Math.max(1e-3, f)) - lf0) / Math.max(1e-9, lf1 - lf0)) * (W - padL - padR);
      const mapY = db => padT + ((dbMax - Math.max(dbMin, Math.min(dbMax, db))) / (dbMax - dbMin)) * (H - padT - padB);
      let svg = `<svg viewBox="0 0 ${W} ${H}" width="100%" height="220">`;
      [-60, -40, -20, -10, -3, 0].forEach(db => {
        const y = mapY(db).toFixed(1);
        svg += `<line x1="${padL}" y1="${y}" x2="${W - padR}" y2="${y}" stroke="${db === 0 ? '#475569' : '#1e293b'}" stroke-width="1" />`;
        svg += `<text x="${padL - 4}" y="${(Number(y) + 3).toFixed(1)}" text-anchor="end" fill="#94a3b8" font-family="monospace" font-size="9">${db}</text>`;
      });
      if (Array.isArray(s11)) {
        const pts11 = freqs.map((f, i) => `${mapX(f).toFixed(1)},${mapY(s11[i].db).toFixed(1)}`).join(' ');
        svg += `<polyline fill="none" stroke="#f59e0b" stroke-width="1.8" points="${pts11}" />`;
      }
      if (Array.isArray(s21)) {
        const pts21 = freqs.map((f, i) => `${mapX(f).toFixed(1)},${mapY(s21[i].db).toFixed(1)}`).join(' ');
        svg += `<polyline fill="none" stroke="#38bdf8" stroke-width="2" points="${pts21}" />`;
      }
      svg += `<text x="${padL + 6}" y="14" fill="#38bdf8" font-family="monospace" font-size="10">S21 (dB)</text>`;
      svg += `<text x="${padL + 72}" y="14" fill="#f59e0b" font-family="monospace" font-size="10">S11 (dB)</text>`;
      svg += `<text x="${padL}" y="${H - 8}" fill="#64748b" font-family="monospace" font-size="9">${freqs[0].toExponential(1)} Hz</text>`;
      svg += `<text x="${W - padR}" y="${H - 8}" text-anchor="end" fill="#64748b" font-family="monospace" font-size="9">${freqs[freqs.length - 1].toExponential(1)} Hz</text>`;
      svg += `</svg>`;
      return svg;
    }

    async function runRfVna() {
      const kpi = document.getElementById('vna-kpi-bar');
      const smith = document.getElementById('vna-smith-host');
      const bode = document.getElementById('vna-bode-host');
      const s2pBtn = document.getElementById('btn-vna-s2p');
      if (kpi) kpi.textContent = 'Running .SP sweep...';
      try {
        const resp = await fetch('/api/schematic/rf-vna', {
          method: 'POST', headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({
            document: currentSchem,
            fStartHz: Number(document.getElementById('vna-fstart')?.value || 1e6),
            fStopHz: Number(document.getElementById('vna-fstop')?.value || 2e9),
            numPoints: Number(document.getElementById('vna-pts')?.value || 101),
            logSweep: true,
            z0Ohms: Number(document.getElementById('vna-z0')?.value || 50)
          })
        });
        const d = await resp.json();
        if (!resp.ok || !d.ok) {
          if (kpi) kpi.textContent = 'ERR: ' + (d.error || resp.status);
          return;
        }
        lastVnaData = d;
        if (s2pBtn) s2pBtn.disabled = !d.touchstone;
        if (smith) smith.innerHTML = drawSmithChartSvg(d.s11);
        if (bode) bode.innerHTML = drawVnaBodeSvg(d.frequencies_hz, d.s11, d.s21);
        const minVswr = Array.isArray(d.vswr) && d.vswr.length ? Math.min(...d.vswr).toFixed(2) : 'n/a';
        const minS21 = Array.isArray(d.s21) && d.s21.length ? Math.min(...d.s21.map(p => p.db)).toFixed(1) : 'n/a';
        if (kpi) kpi.textContent = `${d.port_count}-port Z0=${d.z0_ohms}Ω · min VSWR=${minVswr} · min S21=${minS21} dB`;
      } catch (err) {
        if (kpi) kpi.textContent = 'ERR: ' + err.message;
      }
    }

    function drawHbSpectrumSvg(spectrum) {
      const W = 440, H = 180, padL = 42, padR = 12, padT = 22, padB = 26;
      if (!Array.isArray(spectrum) || spectrum.length === 0) return '<div style="color:#64748b">No spectrum</div>';
      const minDb = -100, maxDb = 10;
      const bw = (W - padL - padR) / spectrum.length;
      let svg = `<svg viewBox="0 0 ${W} ${H}" width="100%" height="180">`;
      [-100, -80, -60, -40, -20, 0].forEach(db => {
        const y = padT + ((maxDb - db) / (maxDb - minDb)) * (H - padT - padB);
        svg += `<line x1="${padL}" y1="${y.toFixed(1)}" x2="${W - padR}" y2="${y.toFixed(1)}" stroke="#1e293b" stroke-width="1" />`;
        svg += `<text x="${padL - 4}" y="${(y + 3).toFixed(1)}" text-anchor="end" fill="#94a3b8" font-family="monospace" font-size="9">${db}</text>`;
      });
      spectrum.forEach((bin, i) => {
        const db = Math.max(minDb, Math.min(maxDb, bin.dbv));
        const y = padT + ((maxDb - db) / (maxDb - minDb)) * (H - padT - padB);
        const h = (H - padB) - y;
        const x = padL + i * bw + 4;
        const col = bin.harmonic === 1 ? '#38bdf8' : (bin.harmonic === 0 ? '#94a3b8' : '#f59e0b');
        svg += `<rect x="${x.toFixed(1)}" y="${y.toFixed(1)}" width="${Math.max(4, bw - 8).toFixed(1)}" height="${Math.max(1, h).toFixed(1)}" fill="${col}" rx="2" />`;
        svg += `<text x="${(x + Math.max(4, bw - 8) / 2).toFixed(1)}" y="${H - 10}" text-anchor="middle" fill="#cbd5e1" font-family="monospace" font-size="9">H${bin.harmonic}</text>`;
      });
      svg += `<text x="${padL + 4}" y="13" fill="#fcd34d" font-family="monospace" font-size="10">Harmonic Spectrum (dBV)</text>`;
      svg += `</svg>`;
      return svg;
    }

    function drawHbWaveformSvg(ts, vs) {
      const W = 440, H = 180, padL = 42, padR = 12, padT = 22, padB = 26;
      if (!Array.isArray(ts) || !Array.isArray(vs) || vs.length < 2) return '<div style="color:#64748b">No waveform</div>';
      const t0 = ts[0], t1 = ts[ts.length - 1] || 1;
      const vMin = Math.min(...vs), vMax = Math.max(...vs);
      const span = Math.max(1e-6, vMax - vMin);
      const pts = ts.map((t, i) => {
        const x = padL + ((t - t0) / Math.max(1e-18, t1 - t0)) * (W - padL - padR);
        const y = padT + ((vMax + 0.1 * span - vs[i]) / (1.2 * span)) * (H - padT - padB);
        return `${x.toFixed(1)},${y.toFixed(1)}`;
      }).join(' ');
      let svg = `<svg viewBox="0 0 ${W} ${H}" width="100%" height="180">`;
      svg += `<polyline fill="none" stroke="#4ade80" stroke-width="2" points="${pts}" />`;
      svg += `<text x="${padL + 4}" y="13" fill="#4ade80" font-family="monospace" font-size="10">Steady-State Waveform (${vMin.toFixed(3)}V..${vMax.toFixed(3)}V)</text>`;
      svg += `</svg>`;
      return svg;
    }

    async function runHbStudio() {
      const kpi = document.getElementById('hb-kpi-bar');
      const specHost = document.getElementById('hb-spectrum-host');
      const waveHost = document.getElementById('hb-wave-host');
      if (kpi) kpi.textContent = 'Solving .HB...';
      try {
        const resp = await fetch('/api/schematic/harmonic-balance', {
          method: 'POST', headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({
            document: currentSchem,
            fundamentalHz: Number(document.getElementById('hb-f0')?.value || 1e6),
            harmonics: Number(document.getElementById('hb-harms')?.value || 7),
            outSignal: (document.getElementById('hb-sig')?.value || 'v(out)').trim()
          })
        });
        const d = await resp.json();
        if (!resp.ok || !d.ok) {
          if (kpi) kpi.textContent = 'ERR: ' + (d.error || resp.status);
          return;
        }
        if (specHost) specHost.innerHTML = drawHbSpectrumSvg(d.spectrum);
        if (waveHost) waveHost.innerHTML = drawHbWaveformSvg(d.waveform_t_s, d.waveform_v);
        if (kpi) kpi.textContent = `${d.signal} · iters=${d.iterations} · THD=${Number(d.thd_percent).toFixed(2)}%`;
      } catch (err) {
        if (kpi) kpi.textContent = 'ERR: ' + err.message;
      }
    }

    document.getElementById('btn-rf-vna')?.addEventListener('click', () => {
      const bar = document.getElementById('rf-vna-bar');
      if (!bar) return;
      const open = bar.style.display === 'none' || !bar.style.display;
      bar.style.display = open ? 'flex' : 'none';
      if (open) runRfVna();
    });
    document.getElementById('btn-vna-close')?.addEventListener('click', () => {
      const bar = document.getElementById('rf-vna-bar'); if (bar) bar.style.display = 'none';
    });
    document.getElementById('btn-vna-run')?.addEventListener('click', runRfVna);
    document.getElementById('btn-vna-s2p')?.addEventListener('click', () => {
      if (lastVnaData?.touchstone) downloadText(`${currentSchem?.name || 'dut'}.s2p`, lastVnaData.touchstone);
    });
    document.getElementById('btn-hb-studio')?.addEventListener('click', () => {
      const bar = document.getElementById('hb-studio-bar');
      if (!bar) return;
      const open = bar.style.display === 'none' || !bar.style.display;
      bar.style.display = open ? 'flex' : 'none';
      if (open) runHbStudio();
    });
    document.getElementById('btn-hb-close')?.addEventListener('click', () => {
      const bar = document.getElementById('hb-studio-bar'); if (bar) bar.style.display = 'none';
    });
    document.getElementById('btn-hb-run')?.addEventListener('click', runHbStudio);
    document.getElementById('schem-preset')?.addEventListener('change', e => {
      const v = e.target.value;
      if (v === 'rf_pi_matching_50ohm' || v === 'rf_tline_stub_filter') {
        const bar = document.getElementById('rf-vna-bar'); if (bar) bar.style.display = 'flex';
        setTimeout(runRfVna, 50);
      } else if (v === 'rf_diode_mixer_hb') {
        const bar = document.getElementById('hb-studio-bar'); if (bar) bar.style.display = 'flex';
        setTimeout(runHbStudio, 50);
      }
    });

    boot();
  </script>
</body>
</html>
""";
}
