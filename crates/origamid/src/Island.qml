Item {
  id: foldPill
  property bool expanded: barWindow.foldRevealed && foldWidgetMode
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
  readonly property var activeMonitor: Hyprland.monitorFor(barWindow.screen) || Hyprland.focusedMonitor
  readonly property int activeWsId: activeMonitor && activeMonitor.activeWorkspace ? activeMonitor.activeWorkspace.id : -1
  readonly property int monitorBlock: activeWsId > 0 ? Math.floor((activeWsId - 1) / 10) : 0

  function wsSlotLabel(ws) {
    if (!ws) return ""
    const raw = String(ws.name || ws.id || "")
    if (/^\d+$/.test(raw)) {
      const n = parseInt(raw, 10)
      if (n > 0) return String(((n - 1) % 10) + 1)
    }
    return raw
  }

  readonly property var monitorWorkspaces: {
    const out = []
    const vals = Hyprland.workspaces ? Hyprland.workspaces.values : []
    const monName = activeMonitor ? String(activeMonitor.name || "") : ""
    const monId = activeMonitor ? activeMonitor.id : -1
    for (let i = 0; i < vals.length; ++i) {
      const ws = vals[i]
      if (!ws || ws.id <= 0) continue
      const onThisMon = ws.monitor
          ? ((monName !== "" && String(ws.monitor.name || "") === monName) || (monId >= 0 && ws.monitor.id === monId))
          : (Math.floor((ws.id - 1) / 10) === monitorBlock)
      if (!onThisMon) continue
      out.push(ws)
    }
    out.sort((a, b) => a.id - b.id)
    if (out.length === 0 && activeWsId > 0)
      out.push({ id: activeWsId, name: String(activeWsId) })
    const active = out.findIndex(ws => ws.id === activeWsId)
    const first = Math.max(0, Math.min(active - 3, out.length - 7))
    return out.slice(first, first + 7)
  }

  readonly property real span: vertical ? parent.height : parent.width
  readonly property real thickness: vertical ? parent.width : parent.height
  readonly property real outerRadius: Math.max(0, Math.min(Math.round(thickness / 2), root.foldIslandRadius))
  readonly property real compact: volumeMode
      ? 232
      : songMode
          ? Math.min(420, title.implicitWidth + 132)
          : (playing && activitiesOn ? 158 : root.foldClock24h ? 96 : 122)

  // Inline native widget deck (accessible via the expanded panel "Widgets" icon)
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
  Behavior on extent { enabled: foldPill.island; NumberAnimation { duration: foldPill.expanded ? 240 : 170; easing.type: Easing.OutCubic } }

  readonly property real activeOffset: root.foldLiveIslandOffset >= 0 ? root.foldLiveIslandOffset : root.foldIslandOffset
  readonly property real clampedPos: {
    const pad = barWindow.foldEdgeGap + 4
    const maxPos = Math.max(pad, span - extent - pad)
    return Math.max(pad, Math.min(maxPos, Math.round(span * activeOffset - extent / 2)))
  }
  x: vertical ? 0 : clampedPos
  y: vertical ? clampedPos : 0
  width: vertical ? thickness : extent
  height: vertical ? extent : thickness

  property color color: root.transparent ? Qt.alpha(root.background, 0.78) : (root.foldGlass
      ? Qt.alpha(root.background, root.foldGlassStyle === "liquid"
          ? Math.max(0.78, root.foldGlassOpacity)
          : root.foldGlassStyle === "clear" ? Math.max(0.28, root.foldGlassOpacity * 0.58) : root.foldGlassOpacity)
      : (root.glassy ? root.glassBackground : root.background))
  Behavior on color { ColorAnimation { duration: root.colorFadeDuration; easing.type: root.colorFadeEasing } }

  visible: island
  opacity: barWindow.foldMorphActive ? 0 : 1
  clip: true

  Rectangle {
    anchors.fill: parent
    radius: foldPill.outerRadius
    color: foldPill.color
    border.width: root.foldGlass ? 1 : 0
    border.color: Qt.alpha(foldPill.ink, 0.06 + root.foldHighlights * 0.08)
  }

  // Hover-to-open support when Island behaviour is set to "hover"
  HoverHandler {
    id: pillHover
    enabled: foldPill.island && !foldPill.expanded && root.foldIslandAction === "hover"
    onHoveredChanged: {
      if (hovered && !barWindow.foldPanelOpen && !root.foldDraggingBar && !root.foldResizing)
        hoverOpenTimer.restart()
      else
        hoverOpenTimer.stop()
    }
  }
  Timer {
    id: hoverOpenTimer
    interval: 120
    onTriggered: {
      if (foldPill.island && pillHover.hovered && root.foldIslandAction === "hover" && !foldPill.expanded && !root.foldDraggingBar && !root.foldResizing) {
        foldPill.foldWidgetMode = false
        barWindow.foldPanelOpen = true
      }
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
    hoverOpenTimer.stop()
    barWindow.foldPanelOpen = false
    foldWidgetMode = false
  }
  Timer { interval: 900; running: true; onTriggered: foldPill.ready = true }
  Timer { id: volumeTimer; interval: 1800 }
  Timer { id: songTimer; interval: 4000 }

  // Whole-island gesture area:
  // - Click expands/collapses the Island
  // - Middle-click mutes PipeWire sink
  // - Right-click toggles inline native Omarchy widgets
  // - Wheel cycles Hyprland workspaces (or adjusts volume in Volume HUD)
  // - Drag past 10px moves island along edge (snapping to 50%) or to another screen edge
  MouseArea {
    anchors.fill: parent
    enabled: foldPill.island && !foldPill.expanded
    acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
    property real pressX: 0
    property real pressY: 0
    property bool dragged: false
    onPressed: (mouse) => { pressX = mouse.x; pressY = mouse.y; dragged = false; hoverOpenTimer.stop() }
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
    onCanceled: {
      if (!dragged) return
      dragged = false
      root.foldDraggingBar = false
      root.foldDragEdge = ""
      root.foldLiveIslandOffset = -1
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

  // Glanceable Dynamic Island Surface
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

      // Left side: Album art (when playing, corners follow frames.rounding)
      Row {
        id: leftCluster
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
        spacing: 7

        Item {
          id: barArtWrap
          visible: foldPill.playing && foldPill.activitiesOn
          anchors.verticalCenter: parent.verticalCenter
          readonly property int artSz: Math.max(16, Math.round(foldPill.thickness * 0.62))
          readonly property int artRad: Math.min(Math.floor(artSz / 2), Math.max(0, root.foldRounding))
          width: artSz; height: artSz

          Rectangle {
            id: barArtMask
            anchors.fill: parent
            radius: barArtWrap.artRad
            color: "white"
            visible: false
            layer.enabled: true
            layer.smooth: true
          }

          Item {
            anchors.fill: parent
            layer.enabled: true
            layer.smooth: true
            layer.effect: MultiEffect {
              maskEnabled: true
              maskSource: barArtMask
              maskThresholdMin: 0.3
              maskSpreadAtMin: 0.3
            }
            Rectangle {
              anchors.fill: parent
              color: Qt.alpha(foldPill.accent, 0.28)
            }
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

          MouseArea {
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            onClicked: {
              if (foldPill.player && typeof foldPill.player.togglePlaying === "function")
                foldPill.player.togglePlaying()
            }
          }
        }

      }

      // Centre: Crisp Clock or Live Song Banner
      Text {
        id: title
        anchors.verticalCenter: parent.verticalCenter
        readonly property real startX: leftCluster.x + leftCluster.width + 9
        readonly property real endX: rightCluster.x - 9
        width: Math.max(0, Math.min(implicitWidth, endX - startX))
        x: Math.round(Math.max(startX, Math.min((parent.width - width) / 2, endX - width)))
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

      // Right side: Live 4-bar Equalizer when playing, or mute status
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

        // Subtle DND indicator icon when Do Not Disturb is active
        Text {
          visible: root.foldDnd && !foldPill.playing
          anchors.verticalCenter: parent.verticalCenter
          text: "󰂛"
          font.pixelSize: 11
          color: foldPill.accent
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
        text: foldPill.muted ? "󰖁" : (foldPill.level > 50 ? "󰕾" : "󰖀")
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