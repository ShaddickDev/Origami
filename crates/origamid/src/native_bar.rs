//! Adapt the installed shell's bar, keeping its widget host and gestures.
//! Only the local copy is changed. The module ledger owns all three files.
use crate::{
    ctx::Ctx,
    error::{fail, At, Result},
    ledger::Store,
};
use serde_json::{json, Map, Value};
use std::{fs, path::Path};

pub const REVISION: &str = "0.8.0";

pub fn revision_fingerprint() -> String {
    let upstream = fs::read_to_string("/usr/share/omarchy/shell/plugins/bar/Bar.qml").unwrap_or_default();
    crate::hypr::fingerprint(&format!("{REVISION}:{upstream}"))
}

const SETTINGS: &str = r##"
  readonly property var foldMedia: shell && typeof shell.firstPartyServiceFor === "function"
      ? shell.firstPartyServiceFor("omarchy.media") : null
  readonly property var foldNotifications: shell && typeof shell.firstPartyServiceFor === "function"
      ? shell.firstPartyServiceFor("omarchy.notifications") : null
  readonly property var foldNightlight: shell && typeof shell.firstPartyServiceFor === "function"
      ? shell.firstPartyServiceFor("omarchy.nightlight") : null
  readonly property var foldIdle: shell && typeof shell.firstPartyServiceFor === "function"
      ? shell.firstPartyServiceFor("omarchy.idle") : null
  readonly property bool foldDnd: !!foldNotifications?.doNotDisturb
  readonly property bool foldNightlightOn: !!foldNightlight?.enabled
  readonly property bool foldStayAwake: !!foldIdle?.stayAwake
  function foldToggleDnd() {
    if (foldNotifications && typeof foldNotifications.setDoNotDisturb === "function")
      foldNotifications.setDoNotDisturb(!foldNotifications.doNotDisturb)
    else
      Quickshell.execDetached(["omarchy-toggle-notification-silencing"])
  }
  function foldToggleNightlight() {
    if (foldNightlight && typeof foldNightlight.setNightlight === "function")
      foldNightlight.setNightlight(!foldNightlight.enabled)
    else
      Quickshell.execDetached(["omarchy-toggle-nightlight"])
  }
  function foldToggleIdle() {
    if (foldIdle && typeof foldIdle.setIdleEnabled === "function")
      foldIdle.setIdleEnabled(foldIdle.stayAwake)
    else
      Quickshell.execDetached(["omarchy-toggle-idle"])
  }
  readonly property bool foldBarReady: root.shell !== null && root.barWidgetRegistry !== fallbackBarWidgetRegistry && !!root.barConfig && typeof root.barConfig.layout === "object"
  onFoldBarReadyChanged: if (foldBarReady) applyBarConfig()
  readonly property var foldSink: foldShape === "island" ? Pipewire.defaultAudioSink : null
  PwObjectTracker { objects: root.foldSink ? [root.foldSink] : [] }
  readonly property int foldVolume: foldSink?.audio ? Math.round(foldSink.audio.volume * 100) : -1
  readonly property bool foldMuted: !!foldSink?.audio?.muted
  property string foldShape: __FOLD_SHAPE__
  property bool foldAutoHide: __FOLD_HIDE__
  readonly property bool foldHide: foldAutoHide || (foldShape === "island" && foldIslandAction === "hide")
  property int foldGap: __FOLD_GAP__
  property int foldThickness: __FOLD_THICKNESS__
  property int foldWidthPct: __FOLD_WIDTH_PCT__
  property int foldRoundness: __FOLD_ROUNDNESS__
  property int foldRounding: __FOLD_ROUNDING__
  property string foldMotion: __FOLD_MOTION__
  property real foldIslandOffset: __FOLD_ISLAND_OFFSET__
  property int foldIslandCurve: __FOLD_ISLAND_CURVE__
  property int foldIslandRadius: __FOLD_ISLAND_RADIUS__
  property string foldIslandAction: __FOLD_ISLAND_ACTION__
  property bool foldClock24h: __FOLD_CLOCK24H__
  property bool foldActivities: __FOLD_ACTIVITIES__
  property bool foldGlass: __FOLD_GLASS__
  property string foldGlassStyle: __FOLD_GLASS_STYLE__
  property real foldGlassOpacity: __FOLD_GLASS_OPACITY__
  property real foldHighlights: __FOLD_HIGHLIGHTS__
  // Live drag/resize state (Omagami-style zero-jitter direct mouse control)
  property bool foldResizing: false
  property int foldLiveThickness: 0
  property int foldLiveWidthPct: 0
  property real foldLiveIslandOffset: -1
  property bool foldDraggingBar: false
  property string foldDragEdge: ""
  function foldSaveSetting(key, val) {
    Quickshell.execDetached(["origamid", "setting", "set", String(key), String(val)])
  }
  function foldLum(c) {
    const lin = (x) => x <= 0.04045 ? x / 12.92 : Math.pow((x + 0.055) / 1.055, 2.4)
    return 0.2126 * lin(c.r) + 0.7152 * lin(c.g) + 0.0722 * lin(c.b)
  }
  function foldReadableInk(bg, fg) {
    const lb = foldLum(bg)
    const lf = foldLum(fg)
    const ratio = (Math.max(lb, lf) + 0.05) / (Math.min(lb, lf) + 0.05)
    const minRatio = root.foldGlass ? 6.0 : 4.5
    if (ratio >= minRatio) return fg
    return lb > 0.40 ? "#0d1017" : "#f8fafc"
  }
  // Unified Noctalia-style single-path S-curve Notch/Island renderer (zero separate edge seams).
  function foldDrawNotch(ctx, edge, bodyW, bodyH, curvePx, outerR, fillColor, liquidGlass, highlights) {
    ctx.reset()
    const horiz = (edge === "top" || edge === "bottom")
    const c = Math.max(0, Math.min(curvePx, horiz ? Math.floor(bodyW * 0.45) : Math.floor(bodyH * 0.45)))
    const r = Math.max(0, Math.min(outerR, horiz ? Math.min(bodyH - 1, bodyW / 2) : Math.min(bodyW - 1, bodyH / 2)))
    const sc = horiz ? Math.min(c, Math.max(0, bodyH - r)) : Math.min(c, Math.max(0, bodyW - r))

    function traceOpen() {
      ctx.beginPath()
      if (edge === "top") {
        ctx.moveTo(0, 0)
        if (c > 0 && sc > 0) ctx.bezierCurveTo(c * 0.58, 0, c, sc * 0.42, c, sc)
        else ctx.lineTo(c, 0)
        ctx.lineTo(c, bodyH - r)
        if (r > 0) ctx.quadraticCurveTo(c, bodyH, c + r, bodyH)
        ctx.lineTo(c + bodyW - r, bodyH)
        if (r > 0) ctx.quadraticCurveTo(c + bodyW, bodyH, c + bodyW, bodyH - r)
        ctx.lineTo(c + bodyW, sc)
        if (c > 0 && sc > 0) ctx.bezierCurveTo(c + bodyW, sc * 0.42, c + bodyW + c * 0.42, 0, bodyW + 2 * c, 0)
        else ctx.lineTo(bodyW + 2 * c, 0)
      } else if (edge === "bottom") {
        ctx.moveTo(0, bodyH)
        if (c > 0 && sc > 0) ctx.bezierCurveTo(c * 0.58, bodyH, c, bodyH - sc * 0.42, c, bodyH - sc)
        else ctx.lineTo(c, bodyH)
        ctx.lineTo(c, r)
        if (r > 0) ctx.quadraticCurveTo(c, 0, c + r, 0)
        ctx.lineTo(c + bodyW - r, 0)
        if (r > 0) ctx.quadraticCurveTo(c + bodyW, 0, c + bodyW, r)
        ctx.lineTo(c + bodyW, bodyH - sc)
        if (c > 0 && sc > 0) ctx.bezierCurveTo(c + bodyW, bodyH - sc * 0.42, c + bodyW + c * 0.42, bodyH, bodyW + 2 * c, bodyH)
        else ctx.lineTo(bodyW + 2 * c, bodyH)
      } else if (edge === "left") {
        ctx.moveTo(0, 0)
        if (c > 0 && sc > 0) ctx.bezierCurveTo(0, c * 0.58, sc * 0.42, c, sc, c)
        else ctx.lineTo(0, c)
        ctx.lineTo(bodyW - r, c)
        if (r > 0) ctx.quadraticCurveTo(bodyW, c, bodyW, c + r)
        ctx.lineTo(bodyW, c + bodyH - r)
        if (r > 0) ctx.quadraticCurveTo(bodyW, c + bodyH, bodyW - r, c + bodyH)
        ctx.lineTo(sc, c + bodyH)
        if (c > 0 && sc > 0) ctx.bezierCurveTo(sc * 0.42, c + bodyH, 0, c + bodyH + c * 0.42, 0, bodyH + 2 * c)
        else ctx.lineTo(0, bodyH + 2 * c)
      } else {
        ctx.moveTo(bodyW, 0)
        if (c > 0 && sc > 0) ctx.bezierCurveTo(bodyW, c * 0.58, bodyW - sc * 0.42, c, bodyW - sc, c)
        else ctx.lineTo(bodyW, c)
        ctx.lineTo(r, c)
        if (r > 0) ctx.quadraticCurveTo(0, c, 0, c + r)
        ctx.lineTo(0, c + bodyH - r)
        if (r > 0) ctx.quadraticCurveTo(0, c + bodyH, r, c + bodyH)
        ctx.lineTo(bodyW - sc, c + bodyH)
        if (c > 0 && sc > 0) ctx.bezierCurveTo(bodyW - sc * 0.42, c + bodyH, bodyW, c + bodyH + c * 0.42, bodyW, bodyH + 2 * c)
        else ctx.lineTo(bodyW, bodyH + 2 * c)
      }
    }

    // 1. Unified closed fill + optional clipped Liquid Glass sheen
    ctx.save()
    traceOpen()
    ctx.closePath()
    ctx.fillStyle = fillColor
    ctx.fill()
    if (liquidGlass) {
      ctx.clip()
      const grad = horiz
          ? ctx.createLinearGradient(0, edge === "top" ? 0 : bodyH, 0, edge === "top" ? bodyH : 0)
          : ctx.createLinearGradient(edge === "left" ? 0 : bodyW, 0, edge === "left" ? bodyW : 0, 0)
      grad.addColorStop(0.0, "rgba(255,255,255," + (0.06 + 0.07 * highlights).toFixed(3) + ")")
      grad.addColorStop(0.45, "rgba(255,255,255,0)")
      grad.addColorStop(1.0, "rgba(255,255,255," + (0.04 * highlights).toFixed(3) + ")")
      ctx.fillStyle = grad
      ctx.fillRect(0, 0, horiz ? bodyW + 2 * c : bodyW, horiz ? bodyH : bodyH + 2 * c)
    }
    ctx.restore()

    // 2. Single continuous hairline stroke along ONLY the outer curve (never along bezel, never vertical seams)
    if (liquidGlass) {
      ctx.save()
      traceOpen()
      ctx.strokeStyle = "rgba(255,255,255," + (0.14 + 0.20 * highlights).toFixed(3) + ")"
      ctx.lineWidth = 1.0
      ctx.stroke()
      ctx.restore()
    }
  }
  FileView {
    id: foldSettingsFile
    path: (Quickshell.env("XDG_CONFIG_HOME") || root.home + "/.config") + "/origami/settings.json"
    watchChanges: true
    printErrors: false
    Component.onCompleted: reload()
    onFileChanged: reload()
    onLoaded: {
      try {
        const settings = JSON.parse(text())
        root.foldShape = settings["bar.style"] || "strip"
        root.foldAutoHide = settings["bar.autohide"] === true
        root.foldGap = typeof settings["bar.gap"] === "number" ? Math.max(0, Math.min(24, Math.round(settings["bar.gap"]))) : 6
        root.foldThickness = typeof settings["bar.thickness"] === "number" ? (settings["bar.thickness"] > 0 ? Math.max(24, Math.min(80, Math.round(settings["bar.thickness"]))) : 0) : 0
        root.foldWidthPct = typeof settings["bar.width"] === "number" ? Math.max(15, Math.min(100, Math.round(settings["bar.width"]))) : 100
        root.foldRoundness = typeof settings["bar.roundness"] === "number" ? Math.max(0, Math.min(100, Math.round(settings["bar.roundness"]))) : 100
        root.foldRounding = typeof settings["frames.rounding"] === "number" ? Math.max(0, Math.min(30, Math.round(settings["frames.rounding"]))) : 0
        root.foldMotion = typeof settings["interface.motion"] === "string" ? settings["interface.motion"] : "full"
        root.foldIslandOffset = typeof settings["bar.islandOffset"] === "number" ? Math.max(0.0, Math.min(1.0, settings["bar.islandOffset"] / 100.0)) : 0.5
        root.foldIslandCurve = typeof settings["bar.islandCurve"] === "number" ? Math.max(0, Math.min(36, Math.round(settings["bar.islandCurve"]))) : 16
        root.foldIslandRadius = typeof settings["bar.islandRadius"] === "number" ? Math.max(0, Math.min(32, Math.round(settings["bar.islandRadius"]))) : 16
        root.foldIslandAction = typeof settings["bar.islandAction"] === "string" ? settings["bar.islandAction"] : "click"
        root.foldClock24h = settings["bar.clock24h"] !== false
        root.foldActivities = settings["bar.islandActivities"] !== false
        root.foldGlass = settings["glass.enabled"] !== false
        root.foldGlassStyle = settings["glass.style"] || "frosted"
        root.foldGlassOpacity = typeof settings["glass.opacity"] === "number" ? Math.max(0.2, Math.min(1.0, settings["glass.opacity"] / 100)) : 0.78
        root.foldHighlights = typeof settings["glass.highlights"] === "number" ? Math.max(0.0, Math.min(1.0, settings["glass.highlights"] / 100)) : 0.85
        if (!root.foldResizing) {
          root.foldLiveThickness = 0
          root.foldLiveWidthPct = 0
        }
        if (!root.foldDraggingBar) root.foldLiveIslandOffset = -1
      } catch (error) { console.warn("Origami bar settings", error) }
    }
  }
  // QSaveFile atomic renames replace the inode; periodic backup reload guarantees live sync never stalls.
  Timer {
    interval: 1400
    repeat: true
    running: true
    onTriggered: if (!root.foldResizing && !root.foldDraggingBar) foldSettingsFile.reload()
  }
"##;

const REVEAL: &str = r#"
    Region { id: foldInput; item: foldPill }
    property bool foldRevealed: false
    property bool foldPanelOpen: false
    property bool foldMorphActive: false
    property int foldFrozenReserve: 0
    readonly property bool foldHeld: foldHover.hovered || foldPanelOpen || foldMorphActive || dragActive || root.foldResizing || root.foldDraggingBar || !!root.activePopout
    onFoldHeldChanged: {
      if (foldHeld) { foldDelay.stop(); foldRevealed = true }
      else foldDelay.restart()
    }
    Timer { id: foldDelay; interval: 420; onTriggered: barWindow.foldRevealed = barWindow.foldHeld }
    HoverHandler { id: foldHover; parent: barStrip; blocking: false }
    // Omagami Notch Island is flush to the screen edge (edgeGap = 0); Floating uses foldGap.
    readonly property int foldEdgeGap: root.foldShape === "floating" ? root.foldGap : 0
    readonly property real foldSlideTarget: root.barHidden ? -(surfaceThickness + foldEdgeGap) :
        root.foldHide && !foldRevealed && !(foldPill.island && foldPill.showingActivity) ? 4 - surfaceThickness : 0
    property real foldSlide: foldSlideTarget
    Behavior on foldSlide { NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }
    readonly property real foldWidthRatio: root.foldShape === "floating"
        ? Math.max(0.15, Math.min(1.0, (root.foldLiveWidthPct > 0 ? root.foldLiveWidthPct : root.foldWidthPct) / 100.0))
        : 1.0
    function foldNearestEdge(px, py) {
      const w = Math.max(1, screen ? screen.width : 1920)
      const h = Math.max(1, screen ? screen.height : 1080)
      const dTop = py / h
      const dBottom = (h - py) / h
      const dLeft = px / w
      const dRight = (w - px) / w
      const m = Math.min(dTop, dBottom, dLeft, dRight)
      if (m === dTop) return "top"
      if (m === dBottom) return "bottom"
      if (m === dLeft) return "left"
      return "right"
    }
"#;

const INTERACTIVE_HANDLES: &str = r#"
      transform: Translate {
        x: barWindow.surfaceEdge === "left" ? barWindow.foldSlide : (barWindow.surfaceEdge === "right" ? -barWindow.foldSlide : 0)
        y: barWindow.surfaceEdge === "top" ? barWindow.foldSlide : (barWindow.surfaceEdge === "bottom" ? -barWindow.foldSlide : 0)
      }
      // Whole-bar drag behind widgets: drag past 10px to move to any screen edge
      // (or slide Island along its edge, snapping to 50% centre).
      MouseArea {
        id: foldBarDragArea
        anchors.fill: parent
        z: -1
        enabled: !root.barHidden
        acceptedButtons: Qt.LeftButton
        cursorShape: root.foldDraggingBar ? Qt.ClosedHandCursor : Qt.ArrowCursor
        property real pressX: 0
        property real pressY: 0
        property bool moved: false
        onPressed: (mouse) => {
          pressX = mouse.x; pressY = mouse.y; moved = false
        }
        onPositionChanged: (mouse) => {
          if (!pressed) return
          const dx = mouse.x - pressX
          const dy = mouse.y - pressY
          if (!moved && Math.hypot(dx, dy) < 10) return
          moved = true
          root.foldDraggingBar = true
          const p = mapToItem(null, mouse.x, mouse.y)
          const sw = Math.max(1, barWindow.screen ? barWindow.screen.width : barStrip.width)
          const sh = Math.max(1, barWindow.screen ? barWindow.screen.height : barStrip.height)
          const gx = barWindow.surfaceEdge === "right" ? sw - barWindow.thickness + p.x : p.x
          const gy = barWindow.surfaceEdge === "bottom" ? sh - barWindow.thickness + p.y : p.y
          root.foldDragEdge = barWindow.foldNearestEdge(gx, gy)
          if (root.foldShape === "island" && root.foldDragEdge === barWindow.surfaceEdge) {
            let off = root.vertical ? (gy / sh) : (gx / sw)
            off = Math.max(0.05, Math.min(0.95, off))
            if (Math.abs(off - 0.5) < 0.04) off = 0.5
            root.foldLiveIslandOffset = off
          }
        }
        onReleased: {
          if (moved) {
            const targetEdge = root.foldDragEdge
            const off = root.foldLiveIslandOffset
            root.foldDraggingBar = false
            root.foldDragEdge = ""
            if (targetEdge && targetEdge !== barWindow.surfaceEdge) {
              root.foldLiveIslandOffset = -1
              root.foldSaveSetting("bar.position", targetEdge)
            } else if (root.foldShape === "island" && off >= 0) {
              root.foldIslandOffset = off
              root.foldLiveIslandOffset = -1
              root.foldSaveSetting("bar.islandOffset", Math.round(off * 100))
            }
          }
        }
        onCanceled: {
          root.foldDraggingBar = false
          root.foldDragEdge = ""
          root.foldLiveIslandOffset = -1
        }
      }
      // Omagami-style direct mouse EdgeGrips: inner edge resizes thickness (24..80px),
      // start/end edges resize Floating bar length (15..100%) symmetrically. Double-click resets.
      MouseArea {
        id: foldThicknessGrip
        z: 50
        enabled: !root.barHidden && (!foldPill.island || !foldPill.expanded)
        cursorShape: root.vertical ? Qt.SizeHorCursor : Qt.SizeVerCursor
        x: root.vertical ? (barWindow.surfaceEdge === "left" ? parent.width - 5 : 0) : (foldPill.island ? foldPill.x : foldBgRect.x)
        y: root.vertical ? (foldPill.island ? foldPill.y : foldBgRect.y) : (barWindow.surfaceEdge === "top" ? parent.height - 5 : 0)
        width: root.vertical ? 5 : (foldPill.island ? foldPill.width : foldBgRect.width)
        height: root.vertical ? (foldPill.island ? foldPill.height : foldBgRect.height) : 5
        property real startCoord: 0
        property int startThick: 32
        onPressed: (mouse) => {
          const p = mapToItem(null, mouse.x, mouse.y)
          startCoord = root.vertical ? p.x : p.y
          startThick = root.barSize
          barWindow.foldFrozenReserve = barWindow.exclusiveZone
          root.foldResizing = true
          root.foldLiveThickness = startThick
        }
        onPositionChanged: (mouse) => {
          if (!pressed || !root.foldResizing) return
          const p = mapToItem(null, mouse.x, mouse.y)
          const sign = (barWindow.surfaceEdge === "top" || barWindow.surfaceEdge === "left") ? 1 : -1
          const delta = ((root.vertical ? p.x : p.y) - startCoord) * sign
          root.foldLiveThickness = Math.max(24, Math.min(80, Math.round(startThick + delta)))
        }
        onReleased: {
          if (!root.foldResizing) return
          const next = root.foldLiveThickness
          root.foldThickness = next
          root.foldResizing = false
          root.foldSaveSetting("bar.thickness", next)
        }
        onDoubleClicked: {
          root.foldResizing = false
          root.foldLiveThickness = 0
          root.foldThickness = 0
          root.foldSaveSetting("bar.thickness", 0)
        }
      }
      Repeater {
        model: root.foldShape === "floating" ? [-1, 1] : []
        delegate: MouseArea {
          required property int modelData
          z: 50
          cursorShape: root.vertical ? Qt.SizeVerCursor : Qt.SizeHorCursor
          x: root.vertical ? 0 : (modelData < 0 ? foldBgRect.x - 4 : foldBgRect.x + foldBgRect.width - 4)
          y: root.vertical ? (modelData < 0 ? foldBgRect.y - 4 : foldBgRect.y + foldBgRect.height - 4) : 0
          width: root.vertical ? parent.width : 8
          height: root.vertical ? 8 : parent.height
          property real startCoord: 0
          property real startSpan: 0
          onPressed: (mouse) => {
            const p = mapToItem(null, mouse.x, mouse.y)
            startCoord = root.vertical ? p.y : p.x
            startSpan = root.vertical ? foldBgRect.height : foldBgRect.width
            barWindow.foldFrozenReserve = barWindow.exclusiveZone
            root.foldResizing = true
            root.foldLiveWidthPct = root.foldWidthPct
          }
          onPositionChanged: (mouse) => {
            if (!pressed || !root.foldResizing) return
            const p = mapToItem(null, mouse.x, mouse.y)
            const full = Math.max(1, root.vertical ? barStrip.height : barStrip.width)
            const delta = ((root.vertical ? p.y : p.x) - startCoord) * modelData
            const nextLen = Math.max(full * 0.15, Math.min(full, startSpan + delta * 2))
            root.foldLiveWidthPct = Math.max(15, Math.min(100, Math.round(nextLen * 100 / full)))
          }
          onReleased: {
            if (!root.foldResizing) return
            const next = root.foldLiveWidthPct
            root.foldWidthPct = next
            root.foldResizing = false
            root.foldSaveSetting("bar.width", next)
          }
          onDoubleClicked: {
            root.foldResizing = false
            root.foldLiveWidthPct = 0
            root.foldWidthPct = 100
            root.foldSaveSetting("bar.width", 100)
          }
        }
      }
"#;

fn baked_settings(s: &Map<String, Value>) -> String {
    let shape = s
        .get("bar.style")
        .and_then(Value::as_str)
        .filter(|v| matches!(*v, "strip" | "island" | "floating"))
        .unwrap_or("strip");
    let hide = s.get("bar.autohide").and_then(Value::as_bool).unwrap_or(false);
    let gap = s.get("bar.gap").and_then(Value::as_i64).unwrap_or(6).clamp(0, 24);
    let thickness = match s.get("bar.thickness").and_then(Value::as_i64) {
        Some(n) if n > 0 => n.clamp(24, 80),
        _ => 0,
    };
    let width_pct = s.get("bar.width").and_then(Value::as_i64).unwrap_or(100).clamp(15, 100);
    let roundness = s.get("bar.roundness").and_then(Value::as_i64).unwrap_or(100).clamp(0, 100);
    let rounding = s.get("frames.rounding").and_then(Value::as_i64).unwrap_or(0).clamp(0, 30);
    let motion = s
        .get("interface.motion")
        .and_then(Value::as_str)
        .filter(|v| matches!(*v, "full" | "reduced" | "off"))
        .unwrap_or("full");
    let island_offset = (s.get("bar.islandOffset").and_then(Value::as_f64).unwrap_or(50.0) / 100.0).clamp(0.0, 1.0);
    let island_curve = s.get("bar.islandCurve").and_then(Value::as_i64).unwrap_or(16).clamp(0, 36);
    let island_radius = s.get("bar.islandRadius").and_then(Value::as_i64).unwrap_or(16).clamp(0, 32);
    let island_action = s
        .get("bar.islandAction")
        .and_then(Value::as_str)
        .filter(|v| matches!(*v, "click" | "hover" | "hide"))
        .unwrap_or("click");
    let clock24h = s.get("bar.clock24h").and_then(Value::as_bool).unwrap_or(true);
    let activities = s.get("bar.islandActivities").and_then(Value::as_bool).unwrap_or(true);
    let glass = s.get("glass.enabled").and_then(Value::as_bool).unwrap_or(true);
    let glass_style = s
        .get("glass.style")
        .and_then(Value::as_str)
        .filter(|v| matches!(*v, "frosted" | "liquid" | "clear"))
        .unwrap_or("frosted");
    let glass_opacity = (s.get("glass.opacity").and_then(Value::as_f64).unwrap_or(78.0) / 100.0).clamp(0.2, 1.0);
    let highlights = (s.get("glass.highlights").and_then(Value::as_f64).unwrap_or(85.0) / 100.0).clamp(0.0, 1.0);

    SETTINGS
        .replace("__FOLD_SHAPE__", &format!("\"{shape}\""))
        .replace("__FOLD_HIDE__", if hide { "true" } else { "false" })
        .replace("__FOLD_GAP__", &gap.to_string())
        .replace("__FOLD_THICKNESS__", &thickness.to_string())
        .replace("__FOLD_WIDTH_PCT__", &width_pct.to_string())
        .replace("__FOLD_ROUNDNESS__", &roundness.to_string())
        .replace("__FOLD_ROUNDING__", &rounding.to_string())
        .replace("__FOLD_MOTION__", &format!("\"{motion}\""))
        .replace("__FOLD_ISLAND_OFFSET__", &format!("{island_offset:.3}"))
        .replace("__FOLD_ISLAND_CURVE__", &island_curve.to_string())
        .replace("__FOLD_ISLAND_RADIUS__", &island_radius.to_string())
        .replace("__FOLD_ISLAND_ACTION__", &format!("\"{island_action}\""))
        .replace("__FOLD_CLOCK24H__", if clock24h { "true" } else { "false" })
        .replace("__FOLD_ACTIVITIES__", if activities { "true" } else { "false" })
        .replace("__FOLD_GLASS__", if glass { "true" } else { "false" })
        .replace("__FOLD_GLASS_STYLE__", &format!("\"{glass_style}\""))
        .replace("__FOLD_GLASS_OPACITY__", &format!("{glass_opacity:.3}"))
        .replace("__FOLD_HIGHLIGHTS__", &format!("{highlights:.3}"))
}

fn style(source: &str, settings: &Map<String, Value>) -> String {
    let loader = "sourceComponent: root.vertical ? verticalBar : horizontalBar";
    let mask = "mask: underFullscreen && !dragActive ? noInputRegion : null";
    if ![loader, mask, "id: barStrip", "id: barWindow", "id: root"]
        .iter()
        .all(|hook| source.contains(hook))
    {
        return source.to_owned();
    }
    let settings_block = baked_settings(settings);
    let mut qml = format!("import Quickshell.Services.Pipewire\n{source}")
        .replacen(
            "readonly property int barSize: vertical ? Style.bar.sizeVertical : Style.bar.sizeHorizontal",
            "readonly property int barSize: root.foldLiveThickness > 0 ? root.foldLiveThickness : (root.foldThickness > 0 ? root.foldThickness : (vertical ? Style.bar.sizeVertical : Style.bar.sizeHorizontal))",
            1,
        )
        .replacen(
            "opacity: barWindow.settle === \"\" && !barWindow.resizeDue ? 1 : 0",
            "opacity: root.foldBarReady && barWindow.settle === \"\" && !barWindow.resizeDue ? 1 : 0",
            1,
        )
        .replacen(mask, "mask: underFullscreen && !dragActive ? noInputRegion : (foldPill.island && (!root.foldHide || foldRevealed)) ? foldInput : null", 1)
        .replacen("anchors.fill: parent\n        sourceComponent: root.vertical ? verticalBar : horizontalBar",
            r#"id: foldDeck
        active: root.foldBarReady
        readonly property bool folded: foldPill.island
        readonly property bool floating: root.foldShape === "floating"
        readonly property real room: Math.max(0, foldPill.extent - foldPill.nav - 16 - (foldPill.overflow ? foldPill.nav : 0))
        readonly property real travel: Math.max(0, foldPill.contentLength + 16 - room)
        width: folded && !root.vertical ? room : (floating && !root.vertical ? Math.max(0, foldBgRect.width - 12) : parent.width)
        height: folded && root.vertical ? room : (floating && root.vertical ? Math.max(0, foldBgRect.height - 12) : parent.height)
        x: folded && !root.vertical ? foldPill.x + foldPill.nav + 6 : (floating && !root.vertical ? foldBgRect.x + 6 : 0)
        y: folded && root.vertical ? foldPill.y + foldPill.nav + 6 : (floating && root.vertical ? foldBgRect.y + 6 : 0)
        clip: folded || floating
        sourceComponent: root.vertical ? verticalBar : horizontalBar"#, 1)
        .replacen(loader, &format!(r#"{loader}
        opacity: !foldPill.island || foldPill.browsing ? 1 : 0
        enabled: !foldPill.island || foldPill.browsing
        Behavior on opacity {{
          enabled: foldPill.island
          SequentialAnimation {{
            PauseAnimation {{ duration: foldPill.browsing ? 95 : 0 }}
            NumberAnimation {{ duration: 110 }}
          }}
        }}"#), 1)
        .replacen("id: barStrip\n", &format!("id: barStrip\n{}{}", INTERACTIVE_HANDLES, include_str!("Island.qml")), 1)
        .replacen("    PopupWindow {\n      id: tooltipWindow", &format!("{}\n    PopupWindow {{\n      id: tooltipWindow", include_str!("IslandPanel.qml")), 1)
        .replacen("id: root\n", &format!("id: root\n{settings_block}{}", include_str!("FoldChoice.qml")), 1)
        .replacen("id: barWindow\n", &format!("id: barWindow\n{REVEAL}"), 1)
        .replace(
            "exclusiveZone: surfaceThickness",
            "exclusiveZone: root.foldResizing ? foldFrozenReserve : (root.foldHide ? 0 : surfaceThickness + (root.foldShape === \"floating\" ? root.foldGap : 0))",
        )
        .replace(
            "root.barHidden && barWindow.surfaceEdge",
            "barWindow.surfaceEdge",
        )
        .replace(
            "? -barWindow.surfaceThickness : 0",
            "? barWindow.foldEdgeGap : 0",
        );
    // Measure each group at its natural size, including expanded tray items.
    // Move only the content inside the clipped loader on narrow screens.
    for pool in ["horizontalPool", "verticalPool"] {
        let hook = format!("anchors.fill: parent\n\n        WidgetPool {{ id: {pool} }}");
        qml = qml.replace(&hook, &format!(r#"anchors.fill: parent
        readonly property var selectedGroup: [foldLeft, foldCenter, rightModules][foldPill.page] ?? null
        readonly property real groupLength: !selectedGroup ? 0 : root.vertical ? selectedGroup.implicitHeight : selectedGroup.implicitWidth
        readonly property real extra: foldPill.overflow ? foldDeck.travel : 0
        readonly property real shift: Math.min(extra, foldPill.offset)
        anchors.leftMargin: root.vertical ? 0 : -shift
        anchors.rightMargin: root.vertical ? 0 : shift - extra
        anchors.topMargin: root.vertical ? -shift : 0
        anchors.bottomMargin: root.vertical ? shift - extra : 0
        WidgetPool {{ id: {pool} }}"#));
    }
    qml = qml
        .replace("        CenterModules {\n", "        CenterModules {\n          id: foldCenter\n")
        .replace("        LeftModules {\n", "        LeftModules {\n          id: foldLeft\n")
        .replace("        RightModules {\n          window: barWindow\n          pool: verticalPool", "        RightModules {\n          id: rightModules\n          window: barWindow\n          pool: verticalPool")
        .replace("id: centerRoot\n", "id: centerRoot\n    implicitWidth: foldSections.implicitWidth\n    implicitHeight: foldSections.implicitHeight\n")
        .replace("    CenterSections {\n      anchors.fill: parent", "    CenterSections {\n      id: foldSections\n      besideRight: root.foldShape === \"island\"\n      anchors.centerIn: parent\n      width: besideRight ? implicitWidth : parent.width\n      height: besideRight ? implicitHeight : parent.height");
    // Keep every native slot alive for IPC while showing one group.
    for (group, page) in [
        ("LeftModules", 0),
        ("CenterModules", 1),
        ("RightModules", 2),
    ] {
        let hook = format!("        {group} {{\n");
        qml = qml.replace(
            &hook,
            &format!("{hook}          visible: !foldPill.island || foldPill.page === {page}\n"),
        );
    }
    qml = qml
        .replace(
            "drawn: !barWindow.centerBesideRight",
            "drawn: foldPill.island || !barWindow.centerBesideRight",
        )
        .replace(
            "active: barWindow.centerBesideRight",
            "active: !foldPill.island && barWindow.centerBesideRight",
        );
    let fill = "anchors.fill: parent\n        color: root.transparent ? \"transparent\" : (root.glassy ? root.glassBackground : root.background)";
    qml = qml.replacen(
        fill,
        r##"id: foldBgRect
        readonly property real floatMargin: !root.vertical && root.foldShape === "floating" ? root.foldGap : 0
        readonly property real floatSpan: root.foldShape === "floating"
            ? Math.max(Math.min((root.vertical ? parent.height : parent.width) - root.foldGap * 2, 220),
                       Math.round(((root.vertical ? parent.height : parent.width) - root.foldGap * 2) * barWindow.foldWidthRatio))
            : (root.vertical ? parent.height : parent.width)
        x: root.vertical ? 0 : (root.foldShape === "floating" ? Math.round((parent.width - floatSpan) / 2) : 0)
        y: root.vertical ? (root.foldShape === "floating" ? Math.round((parent.height - floatSpan) / 2) : 0) : 0
        width: root.vertical ? parent.width : floatSpan
        height: root.vertical ? floatSpan : parent.height
        color: root.transparent ? "transparent" : (root.foldGlass ? Qt.alpha(root.background, root.foldGlassStyle === "liquid" ? Math.max(0.24, root.foldGlassOpacity * 0.58) : root.foldGlassStyle === "clear" ? Math.max(0.18, root.foldGlassOpacity * 0.44) : root.foldGlassOpacity) : (root.glassy ? root.glassBackground : root.background))
        visible: root.foldShape !== "island"
        radius: root.foldShape === "floating" ? Math.round((barWindow.thickness / 2) * (root.foldRoundness / 100.0)) : 0
        border.width: root.foldShape === "floating" && !root.transparent ? 1 : 0
        border.color: root.foldGlass && root.foldGlassStyle === "liquid" ? Qt.alpha("#ffffff", 0.24 + 0.34 * root.foldHighlights) : Qt.alpha(root.barForeground, 0.25)"##,
        1,
    );
    // Keep the Quake console fill aligned with floating/island geometry so it never bleeds a square strip.
    qml = qml.replacen(
        "visible: opacity > 0 && (root.transparent || root.glassy)",
        r#"visible: root.foldShape !== "island" && opacity > 0 && (root.transparent || root.glassy)
        x: foldBgRect.x; y: foldBgRect.y; width: foldBgRect.width; height: foldBgRect.height
        radius: foldBgRect.radius"#,
        1,
    );
    qml
}

pub fn install(ctx: &Ctx, store: &mut Store, edge: &str, settings: &Map<String, Value>) -> Result<()> {
    let source = Path::new("/usr/share/omarchy/shell/plugins/bar");
    // Older shells without the full-bar API keep their native bar.
    if !source.join("Bar.qml").is_file() || !source.join("BarModel.js").is_file() {
        return Ok(());
    }
    let dir = ctx.expand("~/.config/omarchy/plugins/origami.bar")?;
    if dir.exists() && fs::read_dir(&dir).at(&dir)?.next().is_some() {
        return fail("origami.bar plugin directory is already in use");
    }
    let qml = source.join("Bar.qml");
    let model = source.join("BarModel.js");
    let manifest = json!({"schemaVersion":1,"id":"origami.bar","name":"Origami bar",
        "version":"0.2.0","author":"Origami","description":"Origami with Omarchy widgets",
        "kinds":["bar"],"entryPoints":{"bar":"Bar.qml"},"omarchy":{"clonedFrom":"omarchy.bar"}});
    // Write BarModel.js and Bar.qml before manifest.json so Omarchy's plugin
    // scanner never discovers an incomplete plugin directory.
    for (name, data) in [
        ("BarModel.js", fs::read(&model).at(&model)?),
        (
            "Bar.qml",
            style(&fs::read_to_string(&qml).at(&qml)?, settings).into_bytes(),
        ),
        ("manifest.json", serde_json::to_vec_pretty(&manifest)?),
    ] {
        store.write_file("origami.bar", &dir.join(name), &data, 0o644)?;
    }
    let shell = ctx.expand("~/.config/omarchy/shell.json")?;
    store.json_set("origami.bar", &shell, "/bar/position", json!(edge))?;
    store.json_set("origami.bar", &shell, "/bar/id", json!("origami.bar"))
}

/// Atomically updates the installed `Bar.qml` and `BarModel.js` in place without
/// deleting `~/.config/omarchy/plugins/origami.bar/` or flipping `/bar/id`.
pub fn update_in_place(ctx: &Ctx, store: &mut Store, settings: &Map<String, Value>) -> Result<bool> {
    let source = Path::new("/usr/share/omarchy/shell/plugins/bar");
    if !source.join("Bar.qml").is_file() || !source.join("BarModel.js").is_file() {
        return Ok(false);
    }
    let dir = ctx.expand("~/.config/omarchy/plugins/origami.bar")?;
    if !dir.join("Bar.qml").is_file() {
        return Ok(false);
    }
    let qml = source.join("Bar.qml");
    let model = source.join("BarModel.js");
    let styled = style(&fs::read_to_string(&qml).at(&qml)?, settings).into_bytes();
    let model_bytes = fs::read(&model).at(&model)?;
    let ok_model = store.write_file_in_place("origami.bar", &dir.join("BarModel.js"), &model_bytes, 0o644)?;
    let ok_qml = store.write_file_in_place("origami.bar", &dir.join("Bar.qml"), &styled, 0o644)?;
    Ok(ok_model && ok_qml)
}
