// Embedded inside the installed Omarchy bar. Keep the native widgets mounted
// so shortcuts, popouts and tray items still work while the pill is compact.
Rectangle {
  id: foldPill
  property bool expanded: barWindow.foldRevealed
  property bool vertical: root.vertical
  property bool island: root.foldShape === "island"
  property color accent: Commons.Color.accent
  property color ink: root.themeForeground
  property string family: root.fontFamily
  property var player: root.foldMedia ? root.foldMedia.activePlayer : null
  property int level: root.foldVolume
  property bool muted: root.foldMuted
  property bool playing: !!player && !!player.isPlaying
  property string song: playing ? [player.trackArtist, player.trackTitle].filter(s => !!s).join("  ·  ") : ""
  property bool ready: false
  readonly property bool showingActivity: volumeTimer.running || songTimer.running
  readonly property bool volumeMode: volumeTimer.running
  readonly property bool songMode: !volumeMode && songTimer.running && song !== ""
  readonly property real span: vertical ? parent.height : parent.width
  readonly property real thickness: vertical ? parent.width : parent.height
  readonly property real compact: volumeMode ? 188 : songMode ? Math.min(360, title.implicitWidth + 72) : playing ? 104 : 84
  // Keep navigation and controls on separate views.
  property int page: -1
  readonly property bool browsing: expanded && page >= 0
  readonly property real nav: 32
  readonly property real limit: Math.min(460, span * 0.82)
  readonly property real menuSize: Math.min(306, limit)
  readonly property real contentLength: foldDeck.item?.groupLength ?? 0
  readonly property bool overflow: browsing && contentLength + nav + 24 > limit
  property real offset: 0
  property real extent: Math.min(limit, expanded ? Math.max(menuSize, contentLength + nav + 24) : compact)
  onExpandedChanged: if (!expanded) page = -1
  onPageChanged: offset = 0
  onContentLengthChanged: offset = 0
  Behavior on extent { enabled: foldPill.island; NumberAnimation { duration: 210; easing.type: Easing.OutCubic } }
  anchors.centerIn: parent
  width: vertical ? thickness : extent
  height: vertical ? extent : thickness
  radius: thickness / 2
  color: root.glassy ? root.glassBackground : root.background
  visible: island
  clip: true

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
    if (island && ready && level >= 0) volumeTimer.restart()
  }
  onLevelChanged: showVolume()
  onMutedChanged: showVolume()
  onSongChanged: {
    if (island && ready && song !== "") songTimer.restart()
    else songTimer.stop()
  }
  onIslandChanged: if (!island) { volumeTimer.stop(); songTimer.stop() }
  Timer { interval: 900; running: true; onTriggered: foldPill.ready = true }
  Timer { id: volumeTimer; interval: 1800 }
  Timer { id: songTimer; interval: 4000 }

  Item {
    anchors.centerIn: parent
    width: foldPill.extent
    height: foldPill.thickness
    rotation: foldPill.vertical ? (root.position === "left" ? -90 : 90) : 0
    clip: true
    opacity: foldPill.expanded ? 0 : 1
    Behavior on opacity { NumberAnimation { duration: 100 } }

    Row {
      anchors.centerIn: parent
      spacing: 11
      visible: !foldPill.volumeMode
      Row {
        anchors.verticalCenter: parent.verticalCenter
        spacing: 2
        height: 15
        Repeater {
          model: foldPill.playing ? 5 : 1
          Rectangle {
            id: waveBar
            required property int index
            width: foldPill.playing ? 3 : 6
            height: !foldPill.playing ? 6 : [4, 8, 13, 8, 4][index]
            anchors.verticalCenter: parent.verticalCenter
            radius: width / 2
            color: foldPill.accent
            SequentialAnimation on scale {
              running: foldPill.island && foldPill.playing && !foldPill.expanded && (!root.foldHide || foldPill.showingActivity)
              loops: Animation.Infinite
              NumberAnimation { to: 0.45; duration: 170 + index * 39; easing.type: Easing.InOutSine }
              NumberAnimation { to: 1.15; duration: 260 - index * 23; easing.type: Easing.InOutSine }
              onStopped: waveBar.scale = 1
            }
          }
        }
      }
      Text {
        id: title
        anchors.verticalCenter: parent.verticalCenter
        width: Math.max(0, Math.min(implicitWidth, foldPill.extent - 60))
        text: foldPill.songMode ? foldPill.song : Qt.formatTime(now, "hh:mm")
        property date now: new Date()
        Timer { interval: 1000; repeat: true; running: foldPill.island && !foldPill.expanded; onTriggered: title.now = new Date() }
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: foldPill.ink
        font.family: foldPill.family
        font.pixelSize: 13
        font.weight: Font.DemiBold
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
        color: foldPill.ink
      }
      Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        width: 100; height: 5; radius: 3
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
