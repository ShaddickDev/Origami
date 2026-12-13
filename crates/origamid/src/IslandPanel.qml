    // Popular-shell Dynamic Island Drop-Out Control Centre anchored flush to foldPill.
    // Pre-sized independent PopupWindow so barWindow never remaps or jitters Hyprland.
    PopupWindow {
      id: foldPanel
      visible: foldPill.island && barWindow.foldPanelOpen && !root.barHidden && !underFullscreen
      color: "transparent"
      implicitWidth: 436
      implicitHeight: 286

      readonly property bool scaleReady: visible && Math.round(devicePixelRatio * 120) === Math.round(barWindow.devicePixelRatio * 120)
      property bool revealed: false
      onVisibleChanged: {
        if (!visible) revealed = false
        else if (scaleReady) Qt.callLater(function() { if (foldPanel.visible) foldPanel.revealed = true })
      }
      onScaleReadyChanged: if (scaleReady && visible) Qt.callLater(function() { if (foldPanel.visible) foldPanel.revealed = true })

      anchor {
        window: barWindow
        adjustment: PopupAdjustment.Slide
        edges: Edges.Top | Edges.Left
        gravity: Edges.Bottom | Edges.Right
        rect.width: 1
        rect.height: 1
        onAnchoring: {
          const pw = foldPanel.implicitWidth
          const ph = foldPanel.implicitHeight
          let lx = foldPill.width / 2 - pw / 2
          let ly = foldPill.height + 6
          if (barWindow.surfaceEdge === "bottom") {
            ly = -ph - 6
          } else if (barWindow.surfaceEdge === "left") {
            lx = foldPill.width + 6
            ly = foldPill.height / 2 - ph / 2
          } else if (barWindow.surfaceEdge === "right") {
            lx = -pw - 6
            ly = foldPill.height / 2 - ph / 2
          }
          const pt = barWindow.contentItem.mapFromItem(foldPill, lx, ly)
          foldPanel.anchor.rect.x = Math.round(pt.x)
          foldPanel.anchor.rect.y = Math.round(pt.y)
        }
      }

      Rectangle {
        id: foldPanelCard
        anchors.fill: parent
        radius: 20
        color: root.foldGlass
            ? Qt.alpha(root.background, root.foldGlassStyle === "liquid"
                ? Math.max(0.68, root.foldGlassOpacity * 0.86)
                : Math.max(0.76, root.foldGlassOpacity))
            : root.background
        Behavior on color { ColorAnimation { duration: root.colorFadeDuration; easing.type: root.colorFadeEasing } }
        border.width: 1
        border.color: root.foldGlass && root.foldGlassStyle === "liquid"
            ? Qt.alpha("#ffffff", 0.22 + 0.28 * root.foldHighlights)
            : Qt.alpha(foldPill.ink, 0.22)
        opacity: foldPanel.revealed ? 1 : 0
        scale: foldPanel.revealed ? 1.0 : 0.94
        transformOrigin: barWindow.surfaceEdge === "bottom" ? Item.Bottom
            : barWindow.surfaceEdge === "left" ? Item.Left
            : barWindow.surfaceEdge === "right" ? Item.Right : Item.Top
        Behavior on opacity { NumberAnimation { duration: 170; easing.type: Easing.OutCubic } }
        Behavior on scale { NumberAnimation { duration: 210; easing.type: Easing.OutCubic } }
        clip: true

        // Subtle Apple Liquid Glass inner catchlight gradient
        Rectangle {
          anchors.fill: parent
          anchors.margins: 1
          radius: 19
          color: "transparent"
          visible: root.foldGlass && root.foldGlassStyle === "liquid"
          border.width: 1
          border.color: Qt.alpha("#ffffff", 0.08 + 0.14 * root.foldHighlights)
          gradient: Gradient {
            GradientStop { position: 0.0; color: Qt.alpha("#ffffff", 0.08 + 0.08 * root.foldHighlights) }
            GradientStop { position: 0.35; color: Qt.alpha("#ffffff", 0.0) }
            GradientStop { position: 1.0; color: Qt.alpha("#000000", 0.08) }
          }
        }

        HoverHandler { id: foldPanelHover }

        Column {
          anchors.fill: parent
          anchors.margins: 16
          spacing: 12

          // 1. Header: Origami Prism + Large Clock & Date + Native Widgets + Settings + Close
          Item {
            width: parent.width
            height: 40

            Row {
              anchors.left: parent.left
              anchors.verticalCenter: parent.verticalCenter
              spacing: 10
              Canvas {
                anchors.verticalCenter: parent.verticalCenter
                width: 24; height: 24
                property color tint: foldPill.accent
                onTintChanged: requestPaint()
                onPaint: {
                  const c = getContext("2d")
                  c.reset()
                  c.fillStyle = tint
                  c.beginPath(); c.moveTo(2,9); c.lineTo(8,3); c.lineTo(22,9); c.lineTo(12,22); c.fill()
                  c.fillStyle = "#65ffffff"
                  c.beginPath(); c.moveTo(8,3); c.lineTo(16,3); c.lineTo(22,9); c.lineTo(9,9); c.fill()
                  c.fillStyle = "#55000000"
                  c.beginPath(); c.moveTo(9,9); c.lineTo(22,9); c.lineTo(12,22); c.fill()
                }
              }
              Column {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 0
                property date now: new Date()
                Timer { interval: 1000; repeat: true; running: foldPanel.visible; onTriggered: parent.now = new Date() }
                Text {
                  text: Qt.formatTime(parent.now, root.foldClock24h ? "hh:mm" : "h:mm ap")
                  color: foldPill.ink
                  font.family: foldPill.family
                  font.pixelSize: 20
                  font.weight: Font.Bold
                }
                Text {
                  text: Qt.formatDate(parent.now, "ddd, d MMM")
                  color: Qt.alpha(foldPill.ink, 0.72)
                  font.family: foldPill.family
                  font.pixelSize: 11
                  font.weight: Font.Medium
                }
              }
            }

            Row {
              anchors.right: parent.right
              anchors.verticalCenter: parent.verticalCenter
              spacing: 6

              Rectangle {
                height: 28
                width: widgetsBtnLbl.implicitWidth + 18
                radius: 14
                color: Qt.alpha(foldPill.ink, widgetsBtnHover.hovered ? 0.18 : 0.10)
                border.width: 1
                border.color: Qt.alpha(foldPill.ink, 0.16)
                Text {
                  id: widgetsBtnLbl
                  anchors.centerIn: parent
                  text: "Widgets"
                  color: foldPill.ink
                  font.family: foldPill.family
                  font.pixelSize: 11
                  font.weight: Font.DemiBold
                }
                HoverHandler { id: widgetsBtnHover }
                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  onClicked: {
                    barWindow.foldPanelOpen = false
                    foldPill.foldWidgetMode = true
                    barWindow.foldRevealed = true
                  }
                }
              }

              Rectangle {
                width: 28; height: 28; radius: 14
                color: Qt.alpha(foldPill.ink, cfgHover.hovered ? 0.18 : 0.10)
                border.width: 1
                border.color: Qt.alpha(foldPill.ink, 0.16)
                Text {
                  anchors.centerIn: parent
                  text: "⚙"
                  color: foldPill.ink
                  font.pixelSize: 13
                }
                HoverHandler { id: cfgHover }
                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  onClicked: {
                    barWindow.foldPanelOpen = false
                    Quickshell.execDetached(["origami", "--page", "home"])
                  }
                }
              }

              Rectangle {
                width: 28; height: 28; radius: 14
                color: Qt.alpha(foldPill.ink, closeHover.hovered ? 0.18 : 0.10)
                border.width: 1
                border.color: Qt.alpha(foldPill.ink, 0.16)
                Text {
                  anchors.centerIn: parent
                  text: "×"
                  color: foldPill.ink
                  font.pixelSize: 14
                  font.weight: Font.Bold
                }
                HoverHandler { id: closeHover }
                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  onClicked: barWindow.foldPanelOpen = false
                }
              }
            }
          }

          // 2. Now Playing Media Card (Dynamic Island style)
          Rectangle {
            width: parent.width
            height: 70
            radius: 14
            color: Qt.alpha(foldPill.ink, 0.08)
            border.width: 1
            border.color: Qt.alpha(foldPill.ink, 0.12)

            Row {
              anchors.fill: parent
              anchors.margins: 9
              spacing: 11

              Rectangle {
                width: 52; height: 52; radius: 10
                color: Qt.alpha(foldPill.accent, 0.22)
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
                  font.pixelSize: 20
                }
              }

              Column {
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(80, parent.width - 52 - 114 - 22)
                spacing: 3
                Text {
                  width: parent.width
                  text: foldPill.trackTitle !== "" ? foldPill.trackTitle : "Nothing playing"
                  textFormat: Text.PlainText
                  elide: Text.ElideRight
                  color: foldPill.ink
                  font.family: foldPill.family
                  font.pixelSize: 13
                  font.weight: Font.DemiBold
                }
                Text {
                  width: parent.width
                  text: foldPill.trackArtist !== "" ? foldPill.trackArtist : "Start music or media to control it here"
                  textFormat: Text.PlainText
                  elide: Text.ElideRight
                  color: Qt.alpha(foldPill.ink, 0.68)
                  font.family: foldPill.family
                  font.pixelSize: 11
                }
              }

              Row {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6
                Repeater {
                  model: [
                    { icon: "⏮", act: "prev", primary: false },
                    { icon: foldPill.playing ? "⏸" : "▶", act: "toggle", primary: true },
                    { icon: "⏭", act: "next", primary: false }
                  ]
                  delegate: Rectangle {
                    required property var modelData
                    width: modelData.primary ? 34 : 30
                    height: width
                    radius: width / 2
                    anchors.verticalCenter: parent.verticalCenter
                    color: modelData.primary
                        ? foldPill.accent
                        : Qt.alpha(foldPill.ink, mHover.hovered ? 0.22 : 0.12)
                    Text {
                      anchors.centerIn: parent
                      text: modelData.icon
                      color: modelData.primary ? foldPill.onAccent : foldPill.ink
                      font.pixelSize: modelData.primary ? 13 : 11
                    }
                    HoverHandler { id: mHover }
                    MouseArea {
                      anchors.fill: parent
                      cursorShape: Qt.PointingHandCursor
                      onClicked: {
                        if (!foldPill.player) return
                        if (modelData.act === "toggle" && typeof foldPill.player.togglePlaying === "function")
                          foldPill.player.togglePlaying()
                        else if (modelData.act === "prev" && typeof foldPill.player.previous === "function")
                          foldPill.player.previous()
                        else if (modelData.act === "next" && typeof foldPill.player.next === "function")
                          foldPill.player.next()
                      }
                    }
                  }
                }
              }
            }
          }

          // 3. Interactive Volume Pill Slider (always WCAG-readable at any level 0..100%)
          Rectangle {
            width: parent.width
            height: 36
            radius: 14
            color: Qt.alpha(foldPill.ink, 0.08)
            border.width: 1
            border.color: Qt.alpha(foldPill.ink, 0.12)

            Row {
              anchors.fill: parent
              anchors.leftMargin: 10
              anchors.rightMargin: 12
              spacing: 10

              Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 24; height: 24; radius: 12
                color: foldPill.muted ? foldPill.accent : Qt.alpha(foldPill.ink, muteBtnHover.hovered ? 0.18 : 0.08)
                Text {
                  anchors.centerIn: parent
                  text: foldPill.muted ? "🔇" : (foldPill.level > 50 ? "🔊" : "🔉")
                  color: foldPill.muted ? foldPill.onAccent : foldPill.ink
                  font.pixelSize: 12
                }
                HoverHandler { id: muteBtnHover }
                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  onClicked: {
                    if (root.foldSink && root.foldSink.audio)
                      root.foldSink.audio.muted = !root.foldSink.audio.muted
                  }
                }
              }

              Item {
                id: volTrackWrap
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(80, parent.width - 24 - 44 - 20)
                height: 24

                Rectangle {
                  anchors.verticalCenter: parent.verticalCenter
                  width: parent.width
                  height: 8
                  radius: 4
                  color: Qt.alpha(foldPill.ink, 0.18)

                  Rectangle {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: parent.width * (foldPill.muted || foldPill.level < 0 ? 0 : Math.min(1, foldPill.level / 100.0))
                    radius: 4
                    color: foldPill.accent
                    Behavior on width { NumberAnimation { duration: 70 } }
                  }
                }

                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  function setFromX(mx) {
                    if (!root.foldSink || !root.foldSink.audio) return
                    const ratio = Math.max(0, Math.min(1, mx / Math.max(1, width)))
                    root.foldSink.audio.muted = false
                    root.foldSink.audio.volume = ratio
                  }
                  onPressed: (mouse) => setFromX(mouse.x)
                  onPositionChanged: (mouse) => { if (pressed) setFromX(mouse.x) }
                  onWheel: (wheel) => {
                    if (!root.foldSink || !root.foldSink.audio) return
                    const step = wheel.angleDelta.y > 0 ? 0.05 : -0.05
                    root.foldSink.audio.volume = Math.max(0, Math.min(1.5, root.foldSink.audio.volume + step))
                  }
                }
              }

              Text {
                anchors.verticalCenter: parent.verticalCenter
                width: 40
                horizontalAlignment: Text.AlignRight
                text: foldPill.muted ? "Muted" : (foldPill.level >= 0 ? foldPill.level + "%" : "—")
                color: foldPill.ink
                font.family: foldPill.family
                font.pixelSize: 12
                font.weight: Font.Bold
              }
            }
          }

          // 4. Quick Toggles & Popular-Shell Actions (2×4 grid)
          Grid {
            width: parent.width
            columns: 4
            rowSpacing: 8
            columnSpacing: 8
            Repeater {
              model: [
                { label: foldPill.muted ? "Unmute" : "Mute", active: foldPill.muted, cmd: "mute" },
                { label: "Night Light", active: false, cmd: "omarchy-toggle-nightlight" },
                { label: "Stay Awake", active: false, cmd: "omarchy-toggle-idle" },
                { label: "DND", active: false, cmd: "omarchy-toggle-notification-silencing" },
                { label: "Screenshot", active: false, cmd: "omarchy-capture-screenshot" },
                { label: "Themes", active: false, cmd: "origami-themes" },
                { label: "Menu", active: false, cmd: "omarchy-menu" },
                { label: "Lock", active: false, cmd: "omarchy-apply-lock" }
              ]
              delegate: Rectangle {
                required property var modelData
                width: (parent.width - 24) / 4
                height: 34
                radius: 11
                color: modelData.active
                    ? foldPill.accent
                    : Qt.alpha(foldPill.ink, tileHover.hovered ? 0.18 : 0.09)
                border.width: 1
                border.color: modelData.active
                    ? Qt.alpha(foldPill.accent, 0.9)
                    : Qt.alpha(foldPill.ink, 0.12)
                Behavior on color { ColorAnimation { duration: 120 } }
                Text {
                  anchors.centerIn: parent
                  text: modelData.label
                  color: modelData.active ? foldPill.onAccent : foldPill.ink
                  font.family: foldPill.family
                  font.pixelSize: 11
                  font.weight: Font.DemiBold
                }
                HoverHandler { id: tileHover }
                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  onClicked: {
                    if (modelData.cmd === "mute") {
                      if (root.foldSink && root.foldSink.audio)
                        root.foldSink.audio.muted = !root.foldSink.audio.muted
                    } else if (modelData.cmd === "origami-themes") {
                      barWindow.foldPanelOpen = false
                      Quickshell.execDetached(["origami", "--page", "appearance"])
                    } else {
                      if (modelData.cmd === "omarchy-capture-screenshot" || modelData.cmd === "omarchy-menu" || modelData.cmd === "omarchy-apply-lock")
                        barWindow.foldPanelOpen = false
                      Quickshell.execDetached([modelData.cmd])
                    }
                  }
                }
              }
            }
          }
        }
      }
    }
