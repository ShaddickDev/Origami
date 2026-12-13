// Popular-shell Dynamic Island / Notch (Caelestia / Noctalia / End-4 / NotchNook
// inspired) embedded inside the installed Omarchy bar. Keeps native widgets
// mounted in foldDeck for shortcuts, popouts and tray items while providing a
// glanceable flush Notch with interactive workspace pills, album art + equalizer
// bookends, live volume/track HUD, and a perpendicular drop-out Control Centre.
Rectangle {
  id: foldPill
  property bool expanded: barWindow.foldRevealed && foldWidgetMode
  property bool panelOpen: barWindow.foldPanelOpen
  property bool foldWidgetMode: false
  property bool vertical: root.vertical
  property bool island: root.foldShape === "island"
  property color accent: Commons.Color.accent
  Behavior on accent { ColorAnimation { duration: root.colorFadeDuration; easing.type: root.colorFadeEasing } }
  property color ink: root.foldReadableInk(root.background, root.barForeground)
  Behavior on ink { ColorAnimation { duration: root.colorFadeDuration; easing.type: root.colorFadeEasing } }
  property color onAccent: root.foldLum(accent) > 0.42 ? "#0d1017" : "#f8fafc"
  property string family: root.fontFamily
  property var player: root.foldMedia ? root.foldMedia.activePlayer : null
  property int level: root.foldVolume
  property bool muted: root.foldMuted
  property bool playing: !!player && !!player.isPlaying
  property string artUrl: playing && player.trackArtUrl ? String(player.trackArtUrl) : ""
  property string trackTitle: player && player.trackTitle ? String(player.trackTitle) : ""
  property string trackArtist: player && player.trackArtist ? String(player.trackArtist) : ""
  property string song: playing ? [trackArtist, trackTitle].filter(s => !!s).join("  ·  ") : ""
  property bool ready: false
  readonly property bool activitiesOn: root.foldActivities
  readonly property bool showingActivity: activitiesOn && (volumeTimer.running || songTimer.running)
  readonly property bool volumeMode: activitiesOn && volumeTimer.running
  readonly property bool songMode: activitiesOn && !volumeMode && songTimer.running && song !== ""
  readonly property var activeMonitor: Hyprland.monitorFor(barWindow.screen)
  readonly property int activeWsId: activeMonitor && activeMonitor.activeWorkspace ? activeMonitor.activeWorkspace.id : -1
  readonly property string activeWs: activeMonitor && activeMonitor.activeWorkspace ? String(activeMonitor.activeWorkspace.name || activeMonitor.activeWorkspace.id) : ""
  readonly property var monitorWorkspaces: {
    const out = []
    const vals = Hyprland.workspaces ? Hyprland.workspaces.values : []
    const monId = activeMonitor ? activeMonitor.id : -1
    for (let i = 0; i < vals.length; ++i) {
      const ws = vals[i]
      if (!ws || ws.id <= 0) continue
      if (monId >= 0 && ws.monitor && ws.monitor.id !== monId) continue
      out.push(ws)
    }
    out.sort((a, b) => a.id - b.id)
    if (out.length === 0 && activeWsId > 0)
      out.push({ id: activeWsId, name: activeWs })
    return out.slice(0, 7)
  }
  readonly property real span: vertical ? parent.height : parent.width
  readonly property real thickness: vertical ? parent.width : parent.height
  readonly property int shoulder: Math.min(13, Math.round(thickness / 2))
  readonly property real wsStripWidth: Math.min(136, monitorWorkspaces.length * 16 + 22)
  readonly property real compact: volumeMode
      ? 232
      : songMode
          ? Math.min(420, title.implicitWidth + 132)
          : panelOpen
              ? Math.min(436, Math.max(280, span * 0.34))
              : (playing ? Math.max(228, wsStripWidth + 150) : Math.max(182, wsStripWidth + 108))
  // Inline native widget deck (accessible via the Control Centre "Widgets" toggle)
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
  Behavior on extent { enabled: foldPill.island; NumberAnimation { duration: (foldPill.expanded || foldPill.panelOpen) ? 240 : 170; easing.type: Easing.OutCubic } }

  // Flush screen-edge Notch placement (supports dragging islandOffset 0..1 with shoulder clamping)
  readonly property real activeOffset: root.foldLiveIslandOffset >= 0 ? root.foldLiveIslandOffset : root.foldIslandOffset
  readonly property real clampedPos: {
    const pad = shoulder + 6
    const maxPos = Math.max(pad, span - extent - pad)
    return Math.max(pad, Math.min(maxPos, Math.round(span * activeOffset - extent / 2)))
  }
  x: vertical ? 0 : clampedPos
  y: vertical ? clampedPos : 0
  width: vertical ? thickness : extent
  height: vertical ? extent : thickness

  // Flush screen-edge Notch corners: 0 against screen bezel, pill radius on outer corners
  readonly property string flushEdge: barWindow.surfaceEdge
  readonly property real outerRadius: Math.round(thickness / 2)
  topLeftRadius: flushEdge === "top" || flushEdge === "left" ? 0 : outerRadius
  topRightRadius: flushEdge === "top" || flushEdge === "right" ? 0 : outerRadius
  bottomLeftRadius: flushEdge === "bottom" || flushEdge === "left" ? 0 : outerRadius
  bottomRightRadius: flushEdge === "bottom" || flushEdge === "right" ? 0 : outerRadius

  color: root.transparent ? Qt.alpha(root.background, 0.78) : (root.foldGlass
      ? Qt.alpha(root.background, root.foldGlassStyle === "liquid"
          ? Math.max(0.38, root.foldGlassOpacity * 0.72)
          : root.foldGlassStyle === "clear" ? Math.max(0.28, root.foldGlassOpacity * 0.58) : root.foldGlassOpacity)
      : (root.glassy ? root.glassBackground : root.background))
  Behavior on color { ColorAnimation { duration: root.colorFadeDuration; easing.type: root.colorFadeEasing } }
  border.width: 0
  visible: island
  clip: true

  // Smooth concave shoulder fillets curving from screen bezel into Notch sides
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

  // Subtle Apple Liquid Glass inner sheen & specular outer hairline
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
      GradientStop { position: 0.0; color: Qt.alpha("#ffffff", 0.07 + 0.09 * root.foldHighlights) }
      GradientStop { position: 0.55; color: Qt.alpha("#ffffff", 0.0) }
      GradientStop { position: 1.0; color: Qt.alpha("#ffffff", 0.05 * root.foldHighlights) }
    }
  }

  // Inline Native Omarchy Widget Deck (shown when user toggles Widgets mode)
  Item {
    width: foldPill.extent
    height: foldPill.thickness
    anchors.centerIn: parent
    rotation: foldPill.vertical ? 90 : 0
    enabled: foldPill.expanded
    opacity: foldPill.expanded ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: 130 } }

    FoldChoice {
      pill: foldPill
      x: 4
      width: foldPill.nav
      label: "‹"
      onChosen: {
        if (foldPill.browsing) foldPill.page = -1
        else foldPill.foldWidgetMode = false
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
  onIslandChanged: if (!island) {
    volumeTimer.stop()
    songTimer.stop()
    barWindow.foldPanelOpen = false
    foldWidgetMode = false
  }
  Timer { interval: 900; running: true; onTriggered: foldPill.ready = true }
  Timer { id: volumeTimer; interval: 1800 }
  Timer { id: songTimer; interval: 4000 }

  // Whole-Notch gesture area:
  // - Click toggles the popular-shell Dynamic Island Control Centre panel
  // - Middle-click mutes PipeWire sink
  // - Wheel cycles Hyprland workspaces (or adjusts volume in Volume HUD)
  // - Drag past 10px moves Notch along edge (snapping to 50%) or to another screen edge
  MouseArea {
    anchors.fill: parent
    enabled: foldPill.island && !foldPill.expanded
    acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
    property real pressX: 0
    property real pressY: 0
    property bool dragged: false
    onPressed: (mouse) => { pressX = mouse.x; pressY = mouse.y; dragged = false }
    onPositionChanged: (mouse) => {
      if (!(pressedButtons & Qt.LeftButton)) return
      if (!dragged && Math.hypot(mouse.x - pressX, mouse.y - pressY) < 10) return
      dragged = true
      barWindow.foldPanelOpen = false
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
      } else if (mouse.button === Qt.RightButton) {
        barWindow.foldPanelOpen = false
        foldPill.foldWidgetMode = !foldPill.foldWidgetMode
        if (foldPill.foldWidgetMode) barWindow.foldRevealed = true
      } else {
        foldPill.foldWidgetMode = false
        barWindow.foldPanelOpen = !barWindow.foldPanelOpen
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

  // Glanceable Dynamic Island Surface (always visible at rest & when Control Centre is open)
  Item {
    anchors.centerIn: parent
    width: foldPill.extent
    height: foldPill.thickness
    rotation: foldPill.vertical ? (root.position === "left" ? -90 : 90) : 0
    clip: true
    opacity: foldPill.expanded ? 0 : 1
    Behavior on opacity { NumberAnimation { duration: 110 } }

    // Default / Media / Song HUD layout
    Item {
      anchors.fill: parent
      anchors.leftMargin: 12
      anchors.rightMargin: 12
      visible: !foldPill.volumeMode

      // Left side: Album art (when playing) + interactive Workspace Pill Dots
      Row {
        id: leftCluster
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
        spacing: 7

        // Album Art button (click toggles play/pause directly!)
        Rectangle {
          visible: foldPill.playing && foldPill.activitiesOn
          anchors.verticalCenter: parent.verticalCenter
          readonly property int artSz: Math.max(16, Math.round(foldPill.thickness * 0.62))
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
          MouseArea {
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            onClicked: {
              if (foldPill.player && typeof foldPill.player.togglePlaying === "function")
                foldPill.player.togglePlaying()
            }
          }
        }

        // Interactive Caelestia/Noctalia-style Workspace Pills
        Row {
          visible: !foldPill.songMode
          anchors.verticalCenter: parent.verticalCenter
          spacing: 4
          Repeater {
            model: foldPill.monitorWorkspaces
            delegate: Rectangle {
              required property var modelData
              readonly property bool active: modelData.id === foldPill.activeWsId
              anchors.verticalCenter: parent.verticalCenter
              height: active ? 18 : 7
              width: active ? Math.max(20, wsTxt.implicitWidth + 10) : 7
              radius: height / 2
              color: active ? foldPill.accent : Qt.alpha(foldPill.ink, wsHover.hovered ? 0.65 : 0.30)
              Behavior on width { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
              Behavior on height { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
              Behavior on color { ColorAnimation { duration: 150 } }
              Text {
                id: wsTxt
                anchors.centerIn: parent
                visible: parent.active
                text: String(modelData.name || modelData.id)
                textFormat: Text.PlainText
                color: foldPill.onAccent
                font.family: foldPill.family
                font.pixelSize: 10
                font.weight: Font.Bold
              }
              HoverHandler { id: wsHover }
              MouseArea {
                anchors.fill: parent
                anchors.margins: -3
                cursorShape: Qt.PointingHandCursor
                onClicked: Hyprland.dispatch("workspace " + modelData.id)
              }
            }
          }
        }
      }

      // Centre: Crisp Clock or Live Song Banner
      Text {
        id: title
        anchors.centerIn: parent
        width: Math.max(0, Math.min(implicitWidth, parent.width - leftCluster.width - rightCluster.width - 18))
        horizontalAlignment: Text.AlignHCenter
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

      // Right side: Live 4-bar Equalizer when playing, or Mute dot + Control Centre indicator
      Row {
        id: rightCluster
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        spacing: 6

        Row {
          visible: foldPill.playing && foldPill.activitiesOn
          anchors.verticalCenter: parent.verticalCenter
          spacing: 2
          height: 14
          Repeater {
            model: 4
            delegate: Rectangle {
              id: waveBar
              required property int index
              width: 2.5
              height: [5, 11, 13, 7][index]
              anchors.verticalCenter: parent.verticalCenter
              radius: width / 2
              color: foldPill.accent
              SequentialAnimation on scale {
                running: foldPill.island && foldPill.playing && !foldPill.expanded && (!root.foldHide || foldPill.showingActivity)
                loops: Animation.Infinite
                NumberAnimation { to: 0.35; duration: 165 + index * 29; easing.type: Easing.OutCubic }
                NumberAnimation { to: 1.12; duration: 215 - index * 19; easing.type: Easing.OutCubic }
                onStopped: waveBar.scale = 1
              }
            }
          }
        }

        // Muted indicator dot when audio is muted
        Rectangle {
          visible: foldPill.muted && !foldPill.playing
          anchors.verticalCenter: parent.verticalCenter
          width: 7; height: 7; radius: 3.5
          color: Commons.Color.urgent || "#e5534b"
        }

        // Subtle Control Centre chevron (rotates cleanly when panel opens)
        Text {
          anchors.verticalCenter: parent.verticalCenter
          text: "▾"
          font.pixelSize: 11
          color: Qt.alpha(foldPill.ink, foldPill.panelOpen ? 0.95 : 0.62)
          rotation: foldPill.panelOpen ? 180 : 0
          Behavior on rotation { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
        }
      }
    }

    // Live Volume HUD Banner
    Row {
      anchors.centerIn: parent
      spacing: 10
      visible: foldPill.volumeMode
      Text {
        anchors.verticalCenter: parent.verticalCenter
        text: foldPill.muted ? "🔇" : (foldPill.level > 50 ? "🔊" : "🔉")
        font.pixelSize: 12
        color: foldPill.ink
      }
      Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        width: 112; height: 6; radius: 3
        color: Qt.alpha(foldPill.ink, 0.22)
        Rectangle {
          width: parent.width * (foldPill.muted ? 0 : Math.min(1, Math.max(0, foldPill.level / 100)))
          height: parent.height; radius: 3
          color: foldPill.accent
          Behavior on width { NumberAnimation { duration: 100 } }
        }
      }
      Text {
        anchors.verticalCenter: parent.verticalCenter
        text: foldPill.muted ? "Muted" : foldPill.level + "%"
        font.family: foldPill.family
        font.pixelSize: 12
        font.weight: Font.DemiBold
        color: foldPill.ink
      }
    }
  }
}
