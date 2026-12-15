    PanelWindow {
      id: foldPanel
      screen: barWindow.screen
      visible: foldPill.island && (barWindow.foldPanelOpen || morph > 0.005) && !root.barHidden && !underFullscreen
      color: "transparent"
      exclusionMode: ExclusionMode.Ignore
      WlrLayershell.namespace: "origami-bar"
      WlrLayershell.layer: WlrLayer.Overlay
      WlrLayershell.keyboardFocus: barWindow.foldPanelOpen ? WlrKeyboardFocus.OnDemand : WlrKeyboardFocus.None

      anchors {
        top: true
        bottom: true
        left: true
        right: true
      }

      // While open, full screen catches outside clicks to dismiss; while collapsing,
      // only the shrinking sheet takes input so desktop clicks work immediately.
      mask: Region {
        item: barWindow.foldPanelOpen ? null : foldSheet
        width: barWindow.foldPanelOpen ? foldPanel.screenW : foldSheet.width
        height: barWindow.foldPanelOpen ? foldPanel.screenH : foldSheet.height
      }

      Binding {
        target: barWindow
        property: "foldMorphActive"
        value: foldPanel.visible
      }

      // Active sub-view inside the expanded Island: "main" | "controls" | "themes" | "media"
      property string viewMode: "main"
      property string themesTab: "themes" // "themes" | "wallpapers"
      property var themeEntries: []
      property var wallpaperEntries: []
      property var audioSinkRows: []
      property var mediaPlayerRows: []
      property string currentThemeName: ""

      property real morphTarget: 0
      property real morph: morphTarget
      Behavior on morph {
        NumberAnimation {
          duration: foldPanel.morphTarget > 0.5 ? 300 : 210
          easing.type: Easing.OutCubic
        }
      }

      readonly property bool openNow: foldPill.island && barWindow.foldPanelOpen && !root.barHidden && !underFullscreen
      onOpenNowChanged: {
        if (openNow) {
          viewMode = "main"
          refreshAudioAndMedia()
          Qt.callLater(function() {
            if (foldPanel.openNow) {
              foldPanel.morphTarget = 1
              foldKeyCatcher.forceActiveFocus()
              if (root.foldIslandAction === "hover" && !sheetHover.hovered)
                hoverCloseTimer.restart()
            }
          })
        } else {
          hoverCloseTimer.stop()
          if (barWindow.foldPanelOpen) closePanel()
          morphTarget = 0
        }
      }
      onViewModeChanged: {
        if (viewMode === "themes") refreshThemes()
        else if (viewMode === "media") refreshAudioAndMedia()
      }

      function closePanel() {
        barWindow.foldPanelOpen = false
      }

      function refreshThemes() {
        if (!themeCatalogProc.running) themeCatalogProc.running = true
      }

      function refreshAudioAndMedia() {
        const sinks = []
        const rawNodes = Pipewire.nodes ? Pipewire.nodes.values : []
        const defId = root.foldSink ? root.foldSink.id : -1
        for (let i = 0; i < rawNodes.length; ++i) {
          const n = rawNodes[i]
          if (!n || !n.isSink || n.isStream || n.id === undefined || n.id === null) continue
          const nm = String(n.name || "")
          if (nm.indexOf("omarchy_speaker_tuning") === 0) continue
          const lbl = String(n.nickname || n.description || nm || ("Output " + n.id))
          sinks.push({ id: n.id, name: nm, label: lbl, active: n.id === defId })
        }
        audioSinkRows = sinks

        const players = []
        const src = root.foldMedia && Array.isArray(root.foldMedia.sourcePlayers) ? root.foldMedia.sourcePlayers : []
        const activeKey = root.foldMedia && foldPill.player ? String(root.foldMedia.playerKey(foldPill.player) || "") : ""
        for (let j = 0; j < src.length; ++j) {
          const p = src[j]
          if (!p) continue
          const key = root.foldMedia ? String(root.foldMedia.playerKey(p) || "") : String(j)
          const identity = String(p.identity || p.desktopEntry || "Player")
          const title = String(p.trackTitle || "")
          const artist = String(p.trackArtist || "")
          const subtitle = [artist, title].filter(s => !!s).join(" · ")
          players.push({
            key: key,
            identity: identity,
            subtitle: subtitle || "Idle",
            playing: !!p.isPlaying,
            active: key !== "" && key === activeKey
          })
        }
        mediaPlayerRows = players
      }

      function selectAudioSink(row) {
        if (!row) return
        const rawNodes = Pipewire.nodes ? Pipewire.nodes.values : []
        for (let i = 0; i < rawNodes.length; ++i) {
          const n = rawNodes[i]
          if (n && n.id === row.id && String(n.name || "") === row.name) {
            Pipewire.preferredDefaultAudioSink = n
            break
          }
        }
        if (row.id !== undefined && row.name)
          Quickshell.execDetached(["omarchy-audio-output-set-default", String(row.id), String(row.name)])
        const updated = []
        for (let k = 0; k < audioSinkRows.length; ++k) {
          const r = audioSinkRows[k]
          updated.push({ id: r.id, name: r.name, label: r.label, active: r.id === row.id && r.name === row.name })
        }
        audioSinkRows = updated
      }

      readonly property string currentSinkLabel: {
        if (!root.foldSink) return "Default output"
        return String(root.foldSink.nickname || root.foldSink.description || root.foldSink.name || "Default output")
      }

      // Fast local scanner for installed Omarchy themes (with colors.toml swatches) + current wallpapers
      Process {
        id: themeCatalogProc
        command: [
          "python3", "-c",
          "import os,json,re\n"
          + "home=os.path.expanduser('~')\n"
          + "om=os.environ.get('OMARCHY_PATH','/usr/share/omarchy')\n"
          + "cf=os.path.join(home,'.local/state/omarchy/current/theme.name')\n"
          + "cur=open(cf).read().strip() if os.path.isfile(cf) else ''\n"
          + "bl=os.path.join(home,'.local/state/omarchy/current/background')\n"
          + "cbg=os.path.realpath(bl) if os.path.exists(bl) else ''\n"
          + "dirs={}\n"
          + "for b in [os.path.join(om,'themes'),os.path.join(home,'.config/omarchy/themes')]:\n"
          + "  if not os.path.isdir(b): continue\n"
          + "  for n in sorted(os.listdir(b)):\n"
          + "    p=os.path.join(b,n)\n"
          + "    if os.path.isdir(p): dirs[n]=p\n"
          + "themes=[]\n"
          + "for sl in sorted(dirs):\n"
          + "  p=dirs[sl]\n"
          + "  lbl=' '.join(w.capitalize() for w in sl.split('-'))\n"
          + "  act=(lbl.lower()==cur.lower() or sl.lower()==cur.lower())\n"
          + "  if os.path.isfile(os.path.join(p,'hardware')) and not act: continue\n"
          + "  bg,fg,acc='#181825','#cdd6f4','#89b4fa'\n"
          + "  ct=os.path.join(p,'colors.toml')\n"
          + "  if os.path.isfile(ct):\n"
          + "    t=open(ct,errors='ignore').read()\n"
          + "    for k,i in [('background',0),('foreground',1),('accent',2)]:\n"
          + "      m=re.search(r'^\\s*'+k+r'\\s*=\\s*[\\x27\"]([^\\x27\"]+)',t,re.M)\n"
          + "      if m:\n"
          + "        if i==0: bg=m.group(1)\n"
          + "        elif i==1: fg=m.group(1)\n"
          + "        else: acc=m.group(1)\n"
          + "  themes.append({'slug':sl,'name':lbl,'bg':bg,'fg':fg,'accent':acc,'active':act})\n"
          + "cdir=os.path.realpath(os.path.join(home,'.local/state/omarchy/current/theme'))\n"
          + "seen=set(); bgs=[]\n"
          + "for bd in [os.path.join(cdir,'backgrounds'),os.path.join(home,'.config/omarchy/backgrounds')]:\n"
          + "  if not os.path.isdir(bd): continue\n"
          + "  for fn in sorted(os.listdir(bd)):\n"
          + "    fp=os.path.realpath(os.path.join(bd,fn))\n"
          + "    if fp in seen or not os.path.isfile(fp): continue\n"
          + "    if fn.lower().endswith(('.png','.jpg','.jpeg','.webp')):\n"
          + "      seen.add(fp)\n"
          + "      bgs.append({'path':fp,'name':os.path.splitext(fn)[0],'active':fp==cbg})\n"
          + "print(json.dumps({'current':cur,'themes':themes,'wallpapers':bgs}))"
        ]
        stdout: StdioCollector {
          waitForEnd: true
          onStreamFinished: {
            try {
              const parsed = JSON.parse(text)
              foldPanel.currentThemeName = String(parsed.current || "")
              foldPanel.themeEntries = Array.isArray(parsed.themes) ? parsed.themes : []
              foldPanel.wallpaperEntries = Array.isArray(parsed.wallpapers) ? parsed.wallpapers : []
            } catch (err) {
              console.warn("Origami island theme catalog", err)
            }
          }
        }
      }

      readonly property real screenW: width > 0 ? width : (barWindow.screen ? barWindow.screen.width : 1920)
      readonly property real screenH: height > 0 ? height : (barWindow.screen ? barWindow.screen.height : 1080)
      readonly property string edge: barWindow.surfaceEdge
      readonly property int gap: barWindow.foldEdgeGap

      readonly property real restX: edge === "left" ? gap : (edge === "right" ? Math.max(0, screenW - gap - foldPill.width) : foldPill.x)
      readonly property real restY: edge === "top" ? gap : (edge === "bottom" ? Math.max(0, screenH - gap - foldPill.height) : foldPill.y)
      readonly property real restW: foldPill.width
      readonly property real restH: foldPill.height

      readonly property real targetW: Math.min(520, Math.max(320, screenW - (gap + 12) * 2))
      readonly property real targetH: Math.min(
          viewMode === "main" ? 116 : viewMode === "controls" ? 202 : 434,
          Math.max(320, screenH - (gap + 12) * 2))
      property real liveTargetH: targetH
      Behavior on liveTargetH {
        enabled: foldPanel.morph > 0.85
        NumberAnimation { duration: 190; easing.type: Easing.OutCubic }
      }

      readonly property real expX: {
        const pad = gap + 6
        if (edge === "left") return gap
        if (edge === "right") return Math.max(0, screenW - gap - targetW)
        const centered = restX + restW / 2 - targetW / 2
        return Math.max(pad, Math.min(Math.max(pad, screenW - targetW - pad), Math.round(centered)))
      }
      readonly property real expY: {
        const pad = gap + 6
        if (edge === "top") return gap
        if (edge === "bottom") return Math.max(0, screenH - gap - liveTargetH)
        const centered = restY + restH / 2 - liveTargetH / 2
        return Math.max(pad, Math.min(Math.max(pad, screenH - liveTargetH - pad), Math.round(centered)))
      }

      // Keyboard focus target (Esc navigates back from inline picker, or collapses Island)
      Item {
        id: foldKeyCatcher
        anchors.fill: parent
        focus: true
        Keys.onEscapePressed: {
          if (foldPanel.viewMode !== "main") foldPanel.viewMode = "main"
          else foldPanel.closePanel()
        }
      }

      // Outside-click backdrop dismiss
      MouseArea {
        anchors.fill: parent
        enabled: barWindow.foldPanelOpen
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onPressed: foldPanel.closePanel()
      }

      Rectangle {
        anchors.fill: foldSheet
        radius: foldSheet.outerRad
        color: foldSheet.sheetColor
        border.width: root.foldGlass ? 1 : 0
        border.color: Qt.alpha(foldPill.ink, 0.06 + root.foldHighlights * 0.08)
      }

      // Hover-to-collapse grace timer when Island behaviour is set to "hover"
      Timer {
        id: hoverCloseTimer
        interval: 380
        onTriggered: {
          if (root.foldIslandAction === "hover" && barWindow.foldPanelOpen && !sheetHover.hovered)
            foldPanel.closePanel()
        }
      }

      Item {
        id: foldSheet
        x: foldPanel.restX + (foldPanel.expX - foldPanel.restX) * foldPanel.morph
        y: foldPanel.restY + (foldPanel.expY - foldPanel.restY) * foldPanel.morph
        width: foldPanel.restW + (foldPanel.targetW - foldPanel.restW) * foldPanel.morph
        height: foldPanel.restH + (foldPanel.liveTargetH - foldPanel.restH) * foldPanel.morph

        readonly property real targetOuterRad: Math.max(foldPill.outerRadius, Math.min(28, root.foldIslandRadius + 10))
        readonly property real outerRad: foldPill.outerRadius + (targetOuterRad - foldPill.outerRadius) * foldPanel.morph

        readonly property real restAlpha: foldPill.color.a
        readonly property real expAlpha: root.foldGlass
            ? (root.foldGlassStyle === "liquid"
                ? Math.max(0.86, root.foldGlassOpacity)
                : root.foldGlassStyle === "clear" ? Math.max(0.58, root.foldGlassOpacity * 0.76) : Math.max(0.78, root.foldGlassOpacity))
            : 1.0
        readonly property color sheetColor: Qt.alpha(root.background, restAlpha + (expAlpha - restAlpha) * foldPanel.morph)
        clip: true

        HoverHandler {
          id: sheetHover
          onHoveredChanged: {
            if (root.foldIslandAction !== "hover") return
            if (hovered) hoverCloseTimer.stop()
            else if (barWindow.foldPanelOpen) hoverCloseTimer.restart()
          }
        }

        // Absorb clicks inside the expanded shade so backdrop MouseArea doesn't close it
        MouseArea {
          anchors.fill: parent
          acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
        }

        Item {
          id: shadeContent
          anchors.horizontalCenter: parent.horizontalCenter
          y: foldPanel.edge === "bottom" ? 0 : Math.max(0, foldSheet.height - foldPanel.liveTargetH)
          width: foldPanel.targetW
          height: foldPanel.liveTargetH
          opacity: Math.max(0, Math.min(1, (foldPanel.morph - 0.18) / 0.62))
          enabled: foldPanel.morph > 0.5

          Column {
            anchors.centerIn: parent
            width: parent.width - 32
            visible: foldPanel.viewMode === "main"
            spacing: 6
            Row {
              width: parent.width
              height: 52
              spacing: 10
              // Album Art with true MultiEffect rounded-corner mask following frames.rounding
              Item {
                id: panelArtWrap
                width: 52; height: 52
                readonly property int artRad: Math.min(26, Math.max(0, root.foldRounding))

                Rectangle {
                  id: panelArtMask
                  anchors.fill: parent
                  radius: panelArtWrap.artRad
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
                    maskSource: panelArtMask
                    maskThresholdMin: 0.3
                    maskSpreadAtMin: 0.3
                  }
                  Rectangle {
                    anchors.fill: parent
                    color: Qt.alpha(foldPill.accent, 0.22)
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
                    font.pixelSize: 20
                  }
                }

                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  onClicked: foldPanel.viewMode = "media"
                }
              }

              Column {
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(0, parent.width - 52 - 34 - 20 - (foldPill.player ? 112 : 0))
                property date now: new Date()
                Timer { interval: 1000; repeat: true; running: foldPanel.visible && !foldPill.player; onTriggered: parent.now = new Date() }
                spacing: 2
                Text {
                  width: parent.width
                  text: foldPill.trackTitle || Qt.formatTime(parent.now, root.foldClock24h ? "hh:mm" : "h:mm ap")
                  textFormat: Text.PlainText
                  elide: Text.ElideRight
                  color: foldPill.ink
                  font.family: foldPill.family
                  font.pixelSize: 13
                  font.weight: Font.DemiBold
                }
                Text {
                  width: parent.width
                  text: foldPill.trackArtist || Qt.formatDate(parent.now, "dddd, d MMM")
                  textFormat: Text.PlainText
                  elide: Text.ElideRight
                  color: Qt.alpha(foldPill.ink, 0.66)
                  font.family: foldPill.family
                  font.pixelSize: 11
                }
              }
              Row {
                anchors.verticalCenter: parent.verticalCenter
                visible: !!foldPill.player
                spacing: 4
                Repeater {
                  model: [
                    { icon: "󰒮", act: "prev", primary: false },
                    { icon: foldPill.playing ? "󰏤" : "󰐊", act: "toggle", primary: true },
                    { icon: "󰒭", act: "next", primary: false }
                  ]
                  delegate: Rectangle {
                    required property var modelData
                    width: modelData.primary ? 34 : 30
                    height: width
                    radius: width / 2
                    anchors.verticalCenter: parent.verticalCenter
                    color: modelData.primary
                        ? foldPill.accent
                        : Qt.alpha(foldPill.ink, mHover.hovered ? 0.18 : 0.0)
                    Behavior on color { ColorAnimation { duration: 110 } }
                    Text {
                      anchors.centerIn: parent
                      text: modelData.icon
                      color: modelData.primary ? foldPill.onAccent : foldPill.ink
                      font.pixelSize: modelData.primary ? 13 : 12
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
              Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 34; height: 34; radius: 17
                color: Qt.alpha(foldPill.ink, controlsHover.hovered ? 0.18 : 0.09)
                Text { anchors.centerIn: parent; text: "󰒓"; color: foldPill.ink; font.pixelSize: 16 }
                HoverHandler { id: controlsHover }
                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  onClicked: foldPanel.viewMode = "controls"
                }
              }
            }
            Row {
              width: parent.width
              height: 30
              spacing: 10
              Text {
                width: 30; height: 30
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                text: foldPill.muted ? "󰖁" : "󰕾"
                color: foldPill.ink
                font.pixelSize: 16
                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  onClicked: if (root.foldSink && root.foldSink.audio)
                    root.foldSink.audio.muted = !root.foldSink.audio.muted
                }
              }
              Item {
                width: parent.width - 30 - 40 - outputButton.width - 30
                height: parent.height
                readonly property real level: foldPill.muted ? 0 : Math.max(0, Math.min(1, foldPill.level / 100))
                Rectangle {
                  anchors.verticalCenter: parent.verticalCenter
                  width: parent.width; height: 6; radius: 3
                  color: Qt.alpha(foldPill.ink, 0.18)
                  Rectangle {
                    width: parent.width * parent.parent.level
                    height: parent.height; radius: 3
                    color: foldPill.ink
                  }
                }
                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  function setFromX(mx) {
                    if (!root.foldSink || !root.foldSink.audio) return
                    const r = Math.max(0, Math.min(1, mx / Math.max(1, width)))
                    root.foldSink.audio.muted = false
                    root.foldSink.audio.volume = r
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
                width: 40; anchors.verticalCenter: parent.verticalCenter
                text: foldPill.level >= 0 ? foldPill.level + "%" : "—"
                color: foldPill.ink; font.family: foldPill.family; font.pixelSize: 11
              }
              Rectangle {
                id: outputButton
                width: Math.min(154, parent.width * 0.32)
                height: 30; radius: 15
                color: Qt.alpha(foldPill.ink, outHover.hovered ? 0.16 : 0.08)
                Text {
                  anchors.centerIn: parent
                  width: parent.width - 20
                  horizontalAlignment: Text.AlignHCenter
                  elide: Text.ElideRight
                  textFormat: Text.PlainText
                  text: foldPanel.currentSinkLabel + "  ›"
                  color: foldPill.ink; font.family: foldPill.family; font.pixelSize: 11
                }
                HoverHandler { id: outHover }
                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  onClicked: foldPanel.viewMode = "media"
                }
              }
            }
          }

          Item {
            anchors.fill: parent
            anchors.leftMargin: 18
            anchors.rightMargin: 18
            anchors.topMargin: 14
            anchors.bottomMargin: 10
            visible: foldPanel.viewMode === "controls"

            Column {
              width: parent.width
              spacing: 14

              Item {
                width: parent.width
                height: 44
                Text {
                  anchors.verticalCenter: parent.verticalCenter
                  text: "‹  Controls"
                  color: foldPill.ink
                  font.pixelSize: 15
                  MouseArea {
                    anchors.fill: parent
                    anchors.margins: -8
                    cursorShape: Qt.PointingHandCursor
                    onClicked: foldPanel.viewMode = "main"
                  }
                }
                // Per-monitor Workspace Pills (displays 1..10 slot on every monitor, never 11..20)
                Row {
                  anchors.horizontalCenter: parent.horizontalCenter
                  anchors.verticalCenter: parent.verticalCenter
                  spacing: 7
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
                        text: foldPill.wsSlotLabel(modelData)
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
                Row {
                  anchors.right: parent.right
                  anchors.verticalCenter: parent.verticalCenter
                  spacing: 6

                  Repeater {
                    model: [
                      { icon: "󰕮", tip: "Widgets", act: "widgets" },
                      { icon: "⚙", tip: "Settings", act: "settings" }
                    ]
                    delegate: Rectangle {
                      required property var modelData
                      width: 32; height: 32; radius: 16
                      color: Qt.alpha(foldPill.ink, hdrHover.hovered ? 0.16 : 0.08)
                      Behavior on color { ColorAnimation { duration: 120 } }
                      Text {
                        anchors.centerIn: parent
                        text: modelData.icon
                        color: foldPill.ink
                        font.pixelSize: 14
                      }
                      HoverHandler { id: hdrHover }
                      MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                          if (modelData.act === "widgets") {
                            foldPanel.closePanel()
                            foldPill.foldWidgetMode = true
                            barWindow.foldRevealed = true
                          } else if (modelData.act === "settings") {
                            foldPanel.closePanel()
                            Quickshell.execDetached(["origami", "--page", "home"])
                          }
                        }
                      }
                    }
                  }
                }
              }
              Row {
                width: parent.width
                Repeater {
                  model: [
                    { icon: "󰔎", label: "Night Light", active: root.foldNightlightOn, act: "nightlight" },
                    { icon: "", label: "Stay Awake", active: root.foldStayAwake, act: "idle" },
                    { icon: "󰂛", label: "Do Not Disturb", active: root.foldDnd, act: "dnd" }
                  ]
                  delegate: Item {
                    required property var modelData
                    width: parent.width / 3
                    height: 68

                    Column {
                      anchors.centerIn: parent
                      spacing: 6

                      Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: 46; height: 46; radius: 23
                        color: modelData.active
                            ? foldPill.accent
                            : Qt.alpha(foldPill.ink, qsHover.hovered ? 0.18 : 0.11)
                        scale: qsArea.pressed ? 0.92 : 1.0
                        Behavior on color { ColorAnimation { duration: 140 } }
                        Behavior on scale { NumberAnimation { duration: 100; easing.type: Easing.OutCubic } }

                        Text {
                          anchors.centerIn: parent
                          text: modelData.icon
                          color: modelData.active ? foldPill.onAccent : foldPill.ink
                          font.pixelSize: 18
                        }

                        HoverHandler { id: qsHover }
                        MouseArea {
                          id: qsArea
                          anchors.fill: parent
                          cursorShape: Qt.PointingHandCursor
                          onClicked: {
                            if (modelData.act === "nightlight") {
                              root.foldToggleNightlight()
                            } else if (modelData.act === "idle") {
                              root.foldToggleIdle()
                            } else if (modelData.act === "dnd") {
                              root.foldToggleDnd()
                            }
                          }
                        }
                      }

                      Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: 84
                        horizontalAlignment: Text.AlignHCenter
                        elide: Text.ElideRight
                        text: modelData.label
                        color: Qt.alpha(foldPill.ink, modelData.active ? 0.96 : 0.74)
                        font.family: foldPill.family
                        font.pixelSize: 10
                        font.weight: modelData.active ? Font.DemiBold : Font.Medium
                      }
                    }
                  }
                }
              }

              Row {
                width: parent.width
                spacing: 8
                Repeater {
                  model: [
                    { icon: "󰏘", label: "Themes", cmd: "inline-themes" },
                    { icon: "󰄀", label: "Shot", cmd: "omarchy-capture-screenshot" },
                    { icon: "󰍜", label: "Menu", cmd: "omarchy-menu" },
                    { icon: "󰌾", label: "Lock", cmd: "omarchy-system-lock" }
                  ]
                  delegate: Rectangle {
                    required property var modelData
                    width: (parent.width - 24) / 4
                    height: 34
                    radius: 17
                    color: Qt.alpha(foldPill.ink, actHover.hovered ? 0.16 : 0.08)
                    Behavior on color { ColorAnimation { duration: 120 } }
                    Row {
                      anchors.centerIn: parent
                      spacing: 5
                      Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData.icon
                        color: foldPill.ink
                        font.pixelSize: 12
                      }
                      Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData.label
                        color: foldPill.ink
                        font.family: foldPill.family
                        font.pixelSize: 11
                        font.weight: Font.DemiBold
                      }
                    }
                    HoverHandler { id: actHover }
                    MouseArea {
                      anchors.fill: parent
                      cursorShape: Qt.PointingHandCursor
                      onClicked: {
                        if (modelData.cmd === "inline-themes") {
                          foldPanel.viewMode = "themes"
                        } else {
                          foldPanel.closePanel()
                          Quickshell.execDetached([modelData.cmd])
                        }
                      }
                    }
                  }
                }
              }
            }
          }

          // ================================================================
          // VIEW B: INLINE THEMES & WALLPAPERS PICKER ("themes")
          // ================================================================
          Item {
            anchors.fill: parent
            anchors.leftMargin: 18
            anchors.rightMargin: 18
            anchors.topMargin: 14
            anchors.bottomMargin: 12
            visible: foldPanel.viewMode === "themes"

            // Header: Back + Segmented Themes/Wallpapers Pill + Full App Button
            Item {
              id: themesHdr
              width: parent.width
              height: 36

              Rectangle {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                height: 30; width: 66; radius: 15
                color: Qt.alpha(foldPill.ink, tBackHover.hovered ? 0.16 : 0.08)
                Text {
                  anchors.centerIn: parent
                  text: "‹ Back"
                  color: foldPill.ink
                  font.family: foldPill.family
                  font.pixelSize: 12
                  font.weight: Font.DemiBold
                }
                HoverHandler { id: tBackHover }
                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  onClicked: foldPanel.viewMode = "main"
                }
              }

              // Segmented pill switcher: Themes | Wallpapers
              Rectangle {
                anchors.centerIn: parent
                height: 30
                width: 176
                radius: 15
                color: Qt.alpha(foldPill.ink, 0.09)
                Row {
                  anchors.fill: parent
                  anchors.margins: 3
                  Repeater {
                    model: [
                      { id: "themes", label: "Themes" },
                      { id: "wallpapers", label: "Wallpapers" }
                    ]
                    delegate: Rectangle {
                      required property var modelData
                      readonly property bool selected: foldPanel.themesTab === modelData.id
                      width: parent.width / 2
                      height: parent.height
                      radius: height / 2
                      color: selected ? foldPill.accent : "transparent"
                      Behavior on color { ColorAnimation { duration: 130 } }
                      Text {
                        anchors.centerIn: parent
                        text: modelData.label
                        color: selected ? foldPill.onAccent : Qt.alpha(foldPill.ink, 0.78)
                        font.family: foldPill.family
                        font.pixelSize: 11
                        font.weight: Font.DemiBold
                      }
                      MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: foldPanel.themesTab = modelData.id
                      }
                    }
                  }
                }
              }

              Rectangle {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: 30; height: 30; radius: 15
                color: Qt.alpha(foldPill.ink, openAppHover.hovered ? 0.16 : 0.08)
                Text {
                  anchors.centerIn: parent
                  text: "↗"
                  color: foldPill.ink
                  font.pixelSize: 13
                }
                HoverHandler { id: openAppHover }
                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  onClicked: {
                    foldPanel.closePanel()
                    Quickshell.execDetached(["origami", "--page", "appearance"])
                  }
                }
              }
            }

            // Themes list
            Flickable {
              anchors.top: themesHdr.bottom
              anchors.topMargin: 10
              anchors.left: parent.left
              anchors.right: parent.right
              anchors.bottom: parent.bottom
              visible: foldPanel.themesTab === "themes"
              clip: true
              contentHeight: themeCol.implicitHeight
              boundsBehavior: Flickable.StopAtBounds

              Column {
                id: themeCol
                width: parent.width
                spacing: 6

                Repeater {
                  model: foldPanel.themeEntries
                  delegate: Rectangle {
                    required property var modelData
                    width: themeCol.width
                    height: 40
                    radius: 14
                    color: modelData.active
                        ? Qt.alpha(foldPill.accent, 0.22)
                        : Qt.alpha(foldPill.ink, thRowHover.hovered ? 0.13 : 0.06)
                    Behavior on color { ColorAnimation { duration: 110 } }

                    Row {
                      anchors.fill: parent
                      anchors.leftMargin: 12
                      anchors.rightMargin: 12
                      spacing: 10

                      // 3-dot palette swatch
                      Row {
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: -4
                        Rectangle { width: 15; height: 15; radius: 7.5; color: modelData.bg; border.width: 1; border.color: Qt.alpha(foldPill.ink, 0.22) }
                        Rectangle { width: 15; height: 15; radius: 7.5; color: modelData.fg; border.width: 1; border.color: Qt.alpha(foldPill.ink, 0.22) }
                        Rectangle { width: 15; height: 15; radius: 7.5; color: modelData.accent; border.width: 1; border.color: Qt.alpha(foldPill.ink, 0.22) }
                      }

                      Text {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - 82
                        elide: Text.ElideRight
                        text: modelData.name
                        textFormat: Text.PlainText
                        color: foldPill.ink
                        font.family: foldPill.family
                        font.pixelSize: 12
                        font.weight: modelData.active ? Font.Bold : Font.Medium
                      }

                      Text {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: modelData.active
                        text: "✓"
                        color: foldPill.accent
                        font.pixelSize: 14
                        font.weight: Font.Bold
                      }
                    }

                    HoverHandler { id: thRowHover }
                    MouseArea {
                      anchors.fill: parent
                      cursorShape: Qt.PointingHandCursor
                      onClicked: {
                        Quickshell.execDetached(["omarchy-theme-set", modelData.name])
                        const next = []
                        for (let i = 0; i < foldPanel.themeEntries.length; ++i) {
                          const e = foldPanel.themeEntries[i]
                          next.push({ slug: e.slug, name: e.name, bg: e.bg, fg: e.fg, accent: e.accent, active: e.slug === modelData.slug })
                        }
                        foldPanel.themeEntries = next
                        wpRefreshTimer.restart()
                      }
                    }
                  }
                }
              }
            }

            Timer {
              id: wpRefreshTimer
              interval: 700
              onTriggered: if (foldPanel.visible && foldPanel.viewMode === "themes") foldPanel.refreshThemes()
            }

            // Wallpapers 2-column visual grid (thumbnails clipped to frames.rounding)
            Flickable {
              anchors.top: themesHdr.bottom
              anchors.topMargin: 10
              anchors.left: parent.left
              anchors.right: parent.right
              anchors.bottom: parent.bottom
              visible: foldPanel.themesTab === "wallpapers"
              clip: true
              contentHeight: wpGrid.implicitHeight + 8
              boundsBehavior: Flickable.StopAtBounds

              Text {
                anchors.centerIn: parent
                visible: foldPanel.wallpaperEntries.length === 0
                text: "No wallpapers in this theme"
                color: Qt.alpha(foldPill.ink, 0.62)
                font.family: foldPill.family
                font.pixelSize: 12
              }

              Grid {
                id: wpGrid
                width: parent.width
                columns: 2
                rowSpacing: 8
                columnSpacing: 8

                Repeater {
                  model: foldPanel.wallpaperEntries
                  delegate: Item {
                    id: wpTile
                    required property var modelData
                    width: (wpGrid.width - 8) / 2
                    height: 92
                    readonly property int tileRad: Math.min(20, Math.max(0, root.foldRounding))

                    Rectangle {
                      id: wpMask
                      anchors.fill: parent
                      radius: wpTile.tileRad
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
                        maskSource: wpMask
                        maskThresholdMin: 0.3
                        maskSpreadAtMin: 0.3
                      }
                      Rectangle {
                        anchors.fill: parent
                        color: Qt.alpha(foldPill.ink, 0.10)
                      }
                      Image {
                        anchors.fill: parent
                        source: "file://" + modelData.path
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        sourceSize.width: 240
                        sourceSize.height: 140
                      }
                    }

                    Rectangle {
                      anchors.fill: parent
                      radius: wpTile.tileRad
                      color: "transparent"
                      border.width: modelData.active ? 2 : 0
                      border.color: foldPill.accent
                    }

                    Rectangle {
                      visible: modelData.active
                      anchors.top: parent.top
                      anchors.right: parent.right
                      anchors.margins: 6
                      width: 20; height: 20; radius: 10
                      color: foldPill.accent
                      Text {
                        anchors.centerIn: parent
                        text: "✓"
                        color: foldPill.onAccent
                        font.pixelSize: 11
                        font.weight: Font.Bold
                      }
                    }

                    MouseArea {
                      anchors.fill: parent
                      cursorShape: Qt.PointingHandCursor
                      onClicked: {
                        Quickshell.execDetached(["omarchy-theme-bg-set", modelData.path])
                        const next = []
                        for (let i = 0; i < foldPanel.wallpaperEntries.length; ++i) {
                          const w = foldPanel.wallpaperEntries[i]
                          next.push({ path: w.path, name: w.name, active: w.path === modelData.path })
                        }
                        foldPanel.wallpaperEntries = next
                      }
                    }
                  }
                }
              }
            }
          }

          // ================================================================
          // VIEW C: INLINE MEDIA & AUDIO OUTPUT PICKER ("media")
          // ================================================================
          Item {
            anchors.fill: parent
            anchors.leftMargin: 18
            anchors.rightMargin: 18
            anchors.topMargin: 14
            anchors.bottomMargin: 12
            visible: foldPanel.viewMode === "media"

            Item {
              id: mediaHdr
              width: parent.width
              height: 36

              Rectangle {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                height: 30; width: 66; radius: 15
                color: Qt.alpha(foldPill.ink, mBackHover.hovered ? 0.16 : 0.08)
                Text {
                  anchors.centerIn: parent
                  text: "‹ Back"
                  color: foldPill.ink
                  font.family: foldPill.family
                  font.pixelSize: 12
                  font.weight: Font.DemiBold
                }
                HoverHandler { id: mBackHover }
                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  onClicked: foldPanel.viewMode = "main"
                }
              }

              Text {
                anchors.centerIn: parent
                text: "Media & Output"
                color: foldPill.ink
                font.family: foldPill.family
                font.pixelSize: 13
                font.weight: Font.Bold
              }

              Rectangle {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: 30; height: 30; radius: 15
                color: Qt.alpha(foldPill.ink, refHover.hovered ? 0.16 : 0.08)
                Text {
                  anchors.centerIn: parent
                  text: "↻"
                  color: foldPill.ink
                  font.pixelSize: 14
                }
                HoverHandler { id: refHover }
                MouseArea {
                  anchors.fill: parent
                  cursorShape: Qt.PointingHandCursor
                  onClicked: foldPanel.refreshAudioAndMedia()
                }
              }
            }

            Flickable {
              anchors.top: mediaHdr.bottom
              anchors.topMargin: 10
              anchors.left: parent.left
              anchors.right: parent.right
              anchors.bottom: parent.bottom
              clip: true
              contentHeight: mediaPickerCol.implicitHeight + 8
              boundsBehavior: Flickable.StopAtBounds

              Column {
                id: mediaPickerCol
                width: parent.width
                spacing: 8

                Text {
                  text: "AUDIO OUTPUT"
                  color: Qt.alpha(foldPill.ink, 0.56)
                  font.family: foldPill.family
                  font.pixelSize: 10
                  font.weight: Font.Bold
                  font.letterSpacing: 0.8
                }

                Repeater {
                  model: foldPanel.audioSinkRows
                  delegate: Rectangle {
                    required property var modelData
                    width: mediaPickerCol.width
                    height: 42
                    radius: 14
                    color: modelData.active
                        ? Qt.alpha(foldPill.accent, 0.22)
                        : Qt.alpha(foldPill.ink, sinkHover.hovered ? 0.13 : 0.06)
                    Behavior on color { ColorAnimation { duration: 110 } }

                    Row {
                      anchors.fill: parent
                      anchors.leftMargin: 12
                      anchors.rightMargin: 12
                      spacing: 10

                      Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 26; height: 26; radius: 13
                        color: modelData.active ? foldPill.accent : Qt.alpha(foldPill.ink, 0.11)
                        Text {
                          anchors.centerIn: parent
                          text: "󰓃"
                          color: modelData.active ? foldPill.onAccent : foldPill.ink
                          font.pixelSize: 13
                        }
                      }

                      Text {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - 66
                        elide: Text.ElideRight
                        text: modelData.label
                        textFormat: Text.PlainText
                        color: foldPill.ink
                        font.family: foldPill.family
                        font.pixelSize: 12
                        font.weight: modelData.active ? Font.Bold : Font.Medium
                      }

                      Text {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: modelData.active
                        text: "✓"
                        color: foldPill.accent
                        font.pixelSize: 14
                        font.weight: Font.Bold
                      }
                    }

                    HoverHandler { id: sinkHover }
                    MouseArea {
                      anchors.fill: parent
                      cursorShape: Qt.PointingHandCursor
                      onClicked: foldPanel.selectAudioSink(modelData)
                    }
                  }
                }

                Item { width: 1; height: 4 }

                Text {
                  text: "MEDIA PLAYERS"
                  color: Qt.alpha(foldPill.ink, 0.56)
                  font.family: foldPill.family
                  font.pixelSize: 10
                  font.weight: Font.Bold
                  font.letterSpacing: 0.8
                }

                Text {
                  visible: foldPanel.mediaPlayerRows.length === 0
                  text: "No active media players"
                  color: Qt.alpha(foldPill.ink, 0.60)
                  font.family: foldPill.family
                  font.pixelSize: 12
                }

                Repeater {
                  model: foldPanel.mediaPlayerRows
                  delegate: Rectangle {
                    required property var modelData
                    width: mediaPickerCol.width
                    height: 48
                    radius: 14
                    color: modelData.active
                        ? Qt.alpha(foldPill.accent, 0.22)
                        : Qt.alpha(foldPill.ink, plHover.hovered ? 0.13 : 0.06)
                    Behavior on color { ColorAnimation { duration: 110 } }

                    Row {
                      anchors.fill: parent
                      anchors.leftMargin: 12
                      anchors.rightMargin: 12
                      spacing: 10

                      Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 28; height: 28; radius: 14
                        color: modelData.active ? foldPill.accent : Qt.alpha(foldPill.ink, 0.11)
                        Text {
                          anchors.centerIn: parent
                          text: modelData.playing ? "󰐊" : "♪"
                          color: modelData.active ? foldPill.onAccent : foldPill.ink
                          font.pixelSize: 12
                        }
                      }

                      Column {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - 68
                        spacing: 1
                        Text {
                          width: parent.width
                          elide: Text.ElideRight
                          text: modelData.identity
                          textFormat: Text.PlainText
                          color: foldPill.ink
                          font.family: foldPill.family
                          font.pixelSize: 12
                          font.weight: modelData.active ? Font.Bold : Font.DemiBold
                        }
                        Text {
                          width: parent.width
                          elide: Text.ElideRight
                          text: modelData.subtitle
                          textFormat: Text.PlainText
                          color: Qt.alpha(foldPill.ink, 0.66)
                          font.family: foldPill.family
                          font.pixelSize: 10
                        }
                      }

                      Text {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: modelData.active
                        text: "✓"
                        color: foldPill.accent
                        font.pixelSize: 14
                        font.weight: Font.Bold
                      }
                    }

                    HoverHandler { id: plHover }
                    MouseArea {
                      anchors.fill: parent
                      cursorShape: Qt.PointingHandCursor
                      onClicked: {
                        if (root.foldMedia && typeof root.foldMedia.selectPlayer === "function")
                          root.foldMedia.selectPlayer(modelData.key)
                        foldPanel.refreshAudioAndMedia()
                        foldPanel.viewMode = "main"
                      }
                    }
                  }
                }
              }
            }
          }
        }
      }
    }