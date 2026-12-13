// Omagami-inspired flush screen-edge Notch Island embedded inside the installed
// Omarchy bar. Keeps native widgets mounted so shortcuts, popouts and tray items
// continue working while adding concave shoulder fillets, along-edge placement,
// live-activity album art + equalizer bookends, and theme-synced color transitions.
Rectangle {
  id: foldPill
  property bool expanded: barWindow.foldRevealed
  property bool vertical: root.vertical
  property bool island: root.foldShape === "island"
  property color accent: Commons.Color.accent
  Behavior on accent { ColorAnimation { duration: root.colorFadeDuration; easing.type: root.colorFadeEasing } }
  property color ink: root.foldReadableInk(root.background, root.barForeground)
  Behavior on ink { ColorAnimation { duration: root.colorFadeDuration; easing.type: root.colorFadeEasing } }
  property string family: root.fontFamily
  property var player: root.foldMedia ? root.foldMedia.activePlayer : null
  property int level: root.foldVolume
  property bool muted: root.foldMuted
  property bool playing: !!player && !!player.isPlaying
  property string artUrl: playing && player.trackArtUrl ? String(player.trackArtUrl) : ""
  property string song: playing ? [player.trackArtist, player.trackTitle].filter(s => !!s).join("  ·  ") : ""
  property bool ready: false
  readonly property bool activitiesOn: root.foldActivities
  readonly property bool showingActivity: activitiesOn && (volumeTimer.running || songTimer.running)
  readonly property bool volumeMode: activitiesOn && volumeTimer.running
  readonly property bool songMode: activitiesOn && !volumeMode && songTimer.running && song !== ""
  readonly property var activeMonitor: Hyprland.monitorFor(barWindow.screen)
  readonly property string activeWs: activeMonitor && activeMonitor.activeWorkspace ? String(activeMonitor.activeWorkspace.name || activeMonitor.activeWorkspace.id) : ""
  readonly property real span: vertical ? parent.height : parent.width
  readonly property real thickness: vertical ? parent.width : parent.height
  readonly property int shoulder: Math.min(12, Math.round(thickness / 2))
  readonly property real compact: volumeMode ? 204 : songMode ? Math.min(400, title.implicitWidth + 108) : (playing ? 168 : 118)
  // Keep navigation and controls on separate views, remembering the last section.
  property int page: -1
  property int lastPage: 0
  readonly property bool browsing: expanded && page >= 0
  readonly property real nav: 32
  readonly property real limit: Math.min(520, span * 0.84)
  readonly property real menuSize: Math.min(316, limit)
  readonly property real contentLength: foldDeck.item?.groupLength ?? 0
  readonly property bool overflow: browsing && contentLength + nav + 24 > limit
  property real offset: 0
  property real extent: Math.min(limit, expanded ? Math.max(menuSize, contentLength + nav + 24) : compact)
  onExpandedChanged: if (!expanded) page = -1
  onPageChanged: {
    offset = 0
    if (page >= 0) lastPage = page
  }
  onContentLengthChanged: offset = 0
  Behavior on extent { enabled: foldPill.island; NumberAnimation { duration: foldPill.expanded ? 240 : 160; easing.type: Easing.OutCubic } }

  // Omagami Notch placement along screen edge (supports dragging islandOffset 0..1 with shoulder clamping)
  readonly property real activeOffset: root.foldLiveIslandOffset >= 0 ? root.foldLiveIslandOffset : root.foldIslandOffset
  readonly property real clampedPos: {
    const pad = shoulder + 4
    const maxPos = Math.max(pad, span - extent - pad)
    return Math.max(pad, Math.min(maxPos, Math.round(span * activeOffset - extent / 2)))
  }
  x: vertical ? 0 : clampedPos
  y: vertical ? clampedPos : 0
  width: vertical ? thickness : extent
  height: vertical ? extent : thickness

  // Flush screen-edge Notch corners: 0 against the bezel, half-thickness radius on outer corners.
  readonly property string flushEdge: barWindow.surfaceEdge
  readonly property real outerRadius: Math.round(thickness / 2)
  topLeftRadius: flushEdge === "top" || flushEdge === "left" ? 0 : outerRadius
  topRightRadius: flushEdge === "top" || flushEdge === "right" ? 0 : outerRadius
  bottomLeftRadius: flushEdge === "bottom" || flushEdge === "left" ? 0 : outerRadius
  bottomRightRadius: flushEdge === "bottom" || flushEdge === "right" ? 0 : outerRadius

  color: root.transparent ? Qt.alpha(root.background, 0.72) : (root.foldGlass
      ? Qt.alpha(root.background, root.foldGlassStyle === "liquid"
          ? Math.max(0.32, root.foldGlassOpacity * 0.68)
          : root.foldGlassStyle === "clear" ? Math.max(0.24, root.foldGlassOpacity * 0.54) : root.foldGlassOpacity)
      : (root.glassy ? root.glassBackground : root.background))
  Behavior on color { ColorAnimation { duration: root.colorFadeDuration; easing.type: root.colorFadeEasing } }
  border.width: 0
  visible: island
  clip: true

  // Omagami concave shoulder fillets curving seamlessly from screen bezel into Notch sides.
  Repeater {
    model: foldPill.island ? ["start", "end"] : []
    delegate: Canvas {
      parent: barStrip
      visible: foldPill.island && !root.barHidden
      required property string modelData
      readonly property int s: foldPill.shoulder
      readonly property string edge: foldPill.flushEdge
      readonly property bool atStart: modelData === "start"
      property color fill: foldPill.color
      onFillChanged: requestPaint()
      onEdgeChanged: requestPaint()
      onSChanged: requestPaint()
      width: s
      height: s
      x: (edge === "top" || edge === "bottom")
        ? (atStart ? foldPill.x - s : foldPill.x + foldPill.width)
        : (edge === "left" ? foldPill.x : foldPill.x + foldPill.width - s)
      y: (edge === "left" || edge === "right")
        ? (atStart ? foldPill.y - s : foldPill.y + foldPill.height)
        : (edge === "top" ? foldPill.y : foldPill.y + foldPill.height - s)
      readonly property real cx: (edge === "top" || edge === "bottom") ? (atStart ? s : 0) : (edge === "left" ? 0 : s)
      readonly property real cy: (edge === "left" || edge === "right") ? (atStart ? s : 0) : (edge === "top" ? 0 : s)
      onPaint: {
        const ctx = getContext("2d")
        ctx.reset()
        ctx.fillStyle = fill
        ctx.beginPath()
        ctx.moveTo(cx, cy)
        const ex = cx === 0 ? s : 0
        const ey = cy === 0 ? s : 0
        const alongX = edge === "top" || edge === "bottom"
        const p1x = alongX ? ex : cx
        const p1y = alongX ? cy : ey
        const p2x = alongX ? cx : ex
        const p2y = alongX ? ey : cy
        const a0 = Math.atan2(p1y - ey, p1x - ex)
        const a1 = Math.atan2(p2y - ey, p2x - ex)
        let d = a1 - a0
        while (d > Math.PI) d -= 2 * Math.PI
        while (d <= -Math.PI) d += 2 * Math.PI
        ctx.lineTo(p1x, p1y)
        ctx.arc(ex, ey, s, a0, a1, d < 0)
        ctx.closePath()
        ctx.fill()
      }
    }
  }

  // Subtle Apple Liquid Glass specular inner sheen along outer notch edge
  Rectangle {
    anchors.fill: parent
    topLeftRadius: foldPill.topLeftRadius
    topRightRadius: foldPill.topRightRadius
    bottomLeftRadius: foldPill.bottomLeftRadius
    bottomRightRadius: foldPill.bottomRightRadius
    color: "transparent"
    visible: root.foldGlass && root.foldGlassStyle === "liquid"
    border.width: 1
    border.color: Qt.alpha("#ffffff", 0.14 + 0.22 * root.foldHighlights)
    gradient: Gradient {
      orientation: foldPill.vertical ? Gradient.Horizontal : Gradient.Vertical
      GradientStop { position: 0.0; color: Qt.alpha("#ffffff", 0.06 + 0.08 * root.foldHighlights) }
      GradientStop { position: 0.55; color: Qt.alpha("#ffffff", 0.0) }
      GradientStop { position: 1.0; color: Qt.alpha("#ffffff", 0.05 * root.foldHighlights) }
    }
  }

  Item {
    width: foldPill.extent
    height: foldPill.thickness
    anchors.centerIn: parent
    rotation: foldPill.vertical ? 90 : 0
    enabled: foldPill.expanded
    opacity: foldPill.expanded ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: 120 } }

    FoldChoice {
      pill: foldPill
      x: 4
      width: foldPill.nav
      label: foldPill.browsing ? "‹" : ""
      onChosen: {
        if (foldPill.browsing) foldPill.page = -1
        else Quickshell.execDetached(["origami", "--page", "home"])
      }
      Canvas {
        visible: !foldPill.browsing
        anchors.centerIn: parent
        width: 16; height: 16
        property color tint: foldPill.accent
        onTintChanged: requestPaint()
        onPaint: {
          const c = getContext("2d")
          c.reset()
          c.fillStyle = tint
          c.beginPath(); c.moveTo(1,6); c.lineTo(5,2); c.lineTo(15,6); c.lineTo(8,15); c.fill()
          c.fillStyle = "#65ffffff"
          c.beginPath(); c.moveTo(5,2); c.lineTo(11,2); c.lineTo(15,6); c.lineTo(6,6); c.fill()
          c.fillStyle = "#60000000"
          c.beginPath(); c.moveTo(6,6); c.lineTo(15,6); c.lineTo(8,15); c.fill()
        }
      }
    }
    Row {
      x: foldPill.nav + 6
      height: parent.height
      width: Math.max(0, parent.width - x - 6)
      visible: !foldPill.browsing
      Repeater {
        model: ["Workspaces", "Clock", "System"]
        FoldChoice {
          pill: foldPill
          required property int index
          required property string modelData
          label: modelData
          width: parent.width * [0.42, 0.27, 0.31][index]
          onChosen: foldPill.page = index
        }
      }
    }
    FoldChoice {
      pill: foldPill
      visible: foldPill.overflow
      width: foldPill.nav
      x: parent.width - width - 4
      label: foldPill.offset >= foldDeck.travel ? "↶" : "›"
      onChosen: foldPill.offset = foldPill.offset >= foldDeck.travel ? 0 :
        Math.min(foldDeck.travel, foldPill.offset + Math.max(1, foldDeck.room - 42))
    }
  }

  function showVolume() {
    if (island && ready && activitiesOn && level >= 0) volumeTimer.restart()
  }
  onLevelChanged: showVolume()
  onMutedChanged: showVolume()
  onSongChanged: {
    if (island && ready && activitiesOn && song !== "") songTimer.restart()
    else songTimer.stop()
  }
  onIslandChanged: if (!island) { volumeTimer.stop(); songTimer.stop() }
  Timer { interval: 900; running: true; onTriggered: foldPill.ready = true }
  Timer { id: volumeTimer; interval: 1800 }
  Timer { id: songTimer; interval: 4000 }

  // Compact gestures: wheel switches workspaces (or adjusts volume in volume HUD),
  // left-click toggles play/pause or opens last section, middle-click mutes,
  // drag past 10px moves the Notch along the edge or to any other screen edge.
  MouseArea {
    anchors.fill: parent
    enabled: foldPill.island && !foldPill.expanded
    acceptedButtons: Qt.LeftButton | Qt.MiddleButton
    property real pressX: 0
    property real pressY: 0
    property bool dragged: false
    onPressed: (mouse) => { pressX = mouse.x; pressY = mouse.y; dragged = false }
    onPositionChanged: (mouse) => {
      if (!(pressedButtons & Qt.LeftButton)) return
      if (!dragged && Math.hypot(mouse.x - pressX, mouse.y - pressY) < 10) return
      dragged = true
      root.foldDraggingBar = true
      const p = mapToItem(null, mouse.x, mouse.y)
      const sw = Math.max(1, barWindow.screen ? barWindow.screen.width : barStrip.width)
      const sh = Math.max(1, barWindow.screen ? barWindow.screen.height : barStrip.height)
      const gx = barWindow.surfaceEdge === "right" ? sw - barWindow.thickness + p.x : p.x
      const gy = barWindow.surfaceEdge === "bottom" ? sh - barWindow.thickness + p.y : p.y
      root.foldDragEdge = barWindow.foldNearestEdge(gx, gy)
      if (root.foldDragEdge === barWindow.surfaceEdge) {
        let off = root.vertical ? (gy / sh) : (gx / sw)
        off = Math.max(0.05, Math.min(0.95, off))
        if (Math.abs(off - 0.5) < 0.04) off = 0.5
        root.foldLiveIslandOffset = off
      }
    }
    onReleased: (mouse) => {
      if (dragged) {
        const edge = root.foldDragEdge
        const off = root.foldLiveIslandOffset
        root.foldDraggingBar = false
        root.foldDragEdge = ""
        if (edge && edge !== barWindow.surfaceEdge) {
          root.foldLiveIslandOffset = -1
          root.foldSaveSetting("bar.position", edge)
        } else if (off >= 0) {
          root.foldIslandOffset = off
          root.foldLiveIslandOffset = -1
          root.foldSaveSetting("bar.islandOffset", Math.round(off * 100))
        }
        return
      }
      if (mouse.button === Qt.MiddleButton) {
        if (root.foldSink && root.foldSink.audio)
          root.foldSink.audio.muted = !root.foldSink.audio.muted
      } else if (foldPill.playing && foldPill.player && typeof foldPill.player.togglePlaying === "function") {
        foldPill.player.togglePlaying()
      } else {
        barWindow.foldRevealed = true
        foldPill.page = foldPill.lastPage
      }
    }
    onWheel: (wheel) => {
      const step = wheel.angleDelta.y > 0 ? 1 : -1
      if (foldPill.volumeMode && root.foldSink && root.foldSink.audio) {
        const next = Math.max(0, Math.min(1.5, root.foldSink.audio.volume + step * 0.05))
        root.foldSink.audio.volume = next
      } else {
        Hyprland.dispatch(step > 0 ? "workspace e-1" : "workspace e+1")
      }
    }
  }

  Item {
    anchors.centerIn: parent
    width: foldPill.extent
    height: foldPill.thickness
    rotation: foldPill.vertical ? (root.position === "left" ? -90 : 90) : 0
    clip: true
    opacity: foldPill.expanded ? 0 : 1
    Behavior on opacity { NumberAnimation { duration: 100 } }

    // Omagami symmetric live-activity bookends: album art at start, 4-bar equalizer at end
    Row {
      anchors.centerIn: parent
      spacing: 9
      visible: !foldPill.volumeMode
      Rectangle {
        visible: foldPill.playing && foldPill.activitiesOn
        anchors.verticalCenter: parent.verticalCenter
        readonly property int artSz: Math.max(14, Math.round(foldPill.thickness * 0.62))
        width: artSz; height: artSz
        radius: Math.round(artSz * 0.28)
        color: Qt.alpha(foldPill.accent, 0.28)
        clip: true
        Image {
          anchors.fill: parent
          source: foldPill.artUrl
          fillMode: Image.PreserveAspectCrop
          visible: status === Image.Ready
        }
        Text {
          anchors.centerIn: parent
          visible: foldPill.artUrl === ""
          text: "♪"
          color: foldPill.ink
          font.pixelSize: Math.max(10, Math.round(parent.height * 0.6))
        }
      }
      Rectangle {
        visible: !foldPill.songMode && foldPill.activeWs !== ""
        anchors.verticalCenter: parent.verticalCenter
        height: 18
        width: Math.max(18, wsLabel.implicitWidth + 10)
        radius: 9
        color: Qt.alpha(foldPill.accent, 0.24)
        border.width: 1
        border.color: Qt.alpha(foldPill.accent, 0.55)
        Text {
          id: wsLabel
          anchors.centerIn: parent
          text: foldPill.activeWs
          textFormat: Text.PlainText
          color: foldPill.ink
          font.family: foldPill.family
          font.pixelSize: 11
          font.weight: Font.Bold
        }
      }
      Text {
        id: title
        anchors.verticalCenter: parent.verticalCenter
        width: Math.max(0, Math.min(implicitWidth, foldPill.extent - (foldPill.playing ? 104 : 62)))
        text: foldPill.songMode ? foldPill.song : Qt.formatTime(now, root.foldClock24h ? "hh:mm" : "h:mm ap")
        property date now: new Date()
        Timer { interval: 1000; repeat: true; running: foldPill.island && !foldPill.expanded; onTriggered: title.now = new Date() }
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: foldPill.ink
        font.family: foldPill.family
        font.pixelSize: 13
        font.weight: Font.DemiBold
      }
      Row {
        anchors.verticalCenter: parent.verticalCenter
        spacing: 2
        height: 14
        Repeater {
          model: foldPill.playing ? 4 : 1
          Rectangle {
            id: waveBar
            required property int index
            width: foldPill.playing ? 2.5 : 6
            height: !foldPill.playing ? 6 : [5, 11, 13, 7][index]
            anchors.verticalCenter: parent.verticalCenter
            radius: width / 2
            color: foldPill.accent
            SequentialAnimation on scale {
              running: foldPill.island && foldPill.playing && !foldPill.expanded && (!root.foldHide || foldPill.showingActivity)
              loops: Animation.Infinite
              NumberAnimation { to: 0.35; duration: 170 + index * 29; easing.type: Easing.OutCubic }
              NumberAnimation { to: 1.12; duration: 220 - index * 19; easing.type: Easing.OutCubic }
              onStopped: waveBar.scale = 1
            }
          }
        }
      }
    }
    Row {
      anchors.centerIn: parent
      spacing: 10
      visible: foldPill.volumeMode
      Text {
        anchors.verticalCenter: parent.verticalCenter
        text: foldPill.muted ? "Muted" : foldPill.level + "%"
        font.family: foldPill.family
        font.pixelSize: 13
        font.weight: Font.DemiBold
        color: foldPill.ink
      }
      Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        width: 104; height: 6; radius: 3
        color: Qt.alpha(foldPill.ink, 0.22)
        Rectangle {
          width: parent.width * (foldPill.muted ? 0 : Math.min(1, Math.max(0, foldPill.level / 100)))
          height: parent.height; radius: 3
          color: foldPill.accent
          Behavior on width { NumberAnimation { duration: 100 } }
        }
      }
    }
  }
}
