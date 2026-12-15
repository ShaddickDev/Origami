    // Seamlessly Expanding Dynamic Island — Samsung One UI Pull-Down Quick Panel
    // Morphs continuously from foldPill's exact bezel-flush Notch geometry (with concave
    // shoulder fillets) into an expanded One UI shade without resizing barWindow or
    // shifting Hyprland windows. Hosts inline Themes/Wallpapers and Media/Audio Output pickers.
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

      // Active sub-view inside the expanded Island: "main" | "themes" | "media"
      property string viewMode: "main"
      property string themesTab: "themes" // "themes" | "wallpapers"
      property var themeEntries: []
      property var wallpaperEntries: []
      property var audioSinkRows: []
      property var mediaPlayerRows: []
      property string currentThemeName: ""

      // Continuous morph progress: 0 = exact resting Notch pill, 1 = expanded One UI shade
      property real morphTarget: 0
      property real morph: morphTarget
      Behavior on morph {
        NumberAnimation {
          duration: foldPanel.morphTarget > 0.5 ? 260 : 210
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

      // Geometry math: exact continuous interpolation between resting Notch and expanded One UI Pull-Down
      readonly property real screenW: width > 0 ? width : (barWindow.screen ? barWindow.screen.width : 1920)
      readonly property real screenH: height > 0 ? height : (barWindow.screen ? barWindow.screen.height : 1080)
      readonly property string edge: barWindow.surfaceEdge
      readonly property int shoulder: foldPill.shoulder

      readonly property real restX: edge === "left" ? 0 : (edge === "right" ? Math.max(0, screenW - foldPill.width) : foldPill.x)
      readonly property real restY: edge === "top" ? 0 : (edge === "bottom" ? Math.max(0, screenH - foldPill.height) : foldPill.y)
      readonly property real restW: foldPill.width
      readonly property real restH: foldPill.height

      readonly property real targetW: Math.min(420, Math.max(320, screenW - (shoulder + 12) * 2))
      readonly property real targetH: Math.min(
          viewMode === "main" ? 396 : 434,
          Math.max(320, screenH - (shoulder + 12) * 2))
      property real liveTargetH: targetH
      Behavior on liveTargetH {
        enabled: foldPanel.morph > 0.85
        NumberAnimation { duration: 190; easing.type: Easing.OutCubic }
      }

      readonly property real expX: {
        const pad = shoulder + 6
        if (edge === "left") return 0
        if (edge === "right") return Math.max(0, screenW - targetW)
        const centered = restX + restW / 2 - targetW / 2
        return Math.max(pad, Math.min(Math.max(pad, screenW - targetW - pad), Math.round(centered)))
      }
      readonly property real expY: {
        const pad = shoulder + 6
        if (edge === "top") return 0
        if (edge === "bottom") return Math.max(0, screenH - liveTargetH)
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

      // Single unified Noctalia-style custom-curved expanding Island Canvas (ZERO separate edge lines!)
      Canvas {
        id: morphNotchCanvas
        readonly property bool horiz: foldPanel.edge === "top" || foldPanel.edge === "bottom"
        readonly property int c: foldPanel.shoulder
        x: horiz ? foldSheet.x - c : foldSheet.x
        y: horiz ? foldSheet.y : foldSheet.y - c
        width: horiz ? foldSheet.width + c * 2 : foldSheet.width
        height: horiz ? foldSheet.height : foldSheet.height + c * 2

        readonly property string e: foldPanel.edge
        readonly property real bw: foldSheet.width
        readonly property real bh: foldSheet.height
        readonly property real r: foldSheet.outerRad
        readonly property color fillC: foldSheet.sheetColor
        readonly property bool liq: root.foldGlass && root.foldGlassStyle === "liquid"
        readonly property real hi: root.foldHighlights

        onEChanged: requestPaint()
        onCChanged: requestPaint()
        onBwChanged: requestPaint()
        onBhChanged: requestPaint()
        onRChanged: requestPaint()
        onFillCChanged: requestPaint()
        onLiqChanged: requestPaint()
        onHiChanged: requestPaint()
        onVisibleChanged: if (visible) requestPaint()

        onPaint: {
          if (width <= 0 || height <= 0) return
          root.foldDrawNotch(getContext("2d"), e, bw, bh, c, r, fillC, liq, hi)
        }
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

      // Unified Expanding Island Content Frame (transparent; painted by morphNotchCanvas above)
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
                ? Math.max(0.68, root.foldGlassOpacity * 0.86)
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

        // Expanded One UI Content Container (fades smoothly as the Island finishes opening)
        Item {
          id: shadeContent
          anchors.horizontalCenter: parent.horizontalCenter
          y: foldPanel.edge === "bottom" ? 0 : Math.max(0, foldSheet.height - foldPanel.liveTargetH)
          width: foldPanel.targetW
          height: foldPanel.liveTargetH
          opacity: Math.max(0, Math.min(1, (foldPanel.morph - 0.18) / 0.62))
          enabled: foldPanel.morph > 0.5

          // ================================================================
          // VIEW A: SAMSUNG ONE UI QUICK PANEL PULL-DOWN ("main")
          // ================================================================
          Item {
            anchors.fill: parent
            anchors.leftMargin: 18
            anchors.rightMargin: 18
            anchors.topMargin: 14
            anchors.bottomMargin: 10
            visible: foldPanel.viewMode === "main"

            Column {
              width: parent.width
              spacing: 14

              // 1. One UI Status Header: Animated Origami PrismMark Diamond + Time/Date + Utility Icons
              Item {
                width: parent.width
                height: 44

                Row {
                  anchors.left: parent.left
                  anchors.verticalCenter: parent.verticalCenter
                  spacing: 11

                  // Exact port of Origami's animated rotating opal PrismMark diamond (app/src/prismmark.cpp)
                  Canvas {
                    id: origamiPrism
                    anchors.verticalCenter: parent.verticalCenter
                    width: 30; height: 30
                    property real rot: 0.35
                    property real colorPhase: 0.0
                    property real sheen: 0.2
                    property real boost: 0.0
                    property real flash: 0.0
                    readonly property bool lightTheme: root.foldLum(root.background) > 0.42
                    readonly property color outlineColor: foldPill.ink

                    function flap() {
                      if (root.foldMotion === "off") return
                      boost = Math.min(4.8, boost + 3.0)
                      flash = Math.min(1.0, flash + 0.85)
                      requestPaint()
                    }

                    Timer {
                      interval: 33
                      repeat: true
                      running: foldPanel.visible && foldPanel.viewMode === "main" &&
                               (root.foldMotion === "full" || origamiPrism.boost > 0.002 || origamiPrism.flash > 0.002)
                      onTriggered: {
                        const dt = 0.033
                        const full = root.foldMotion === "full"
                        const base = full ? 0.54 : 0
                        origamiPrism.rot = (origamiPrism.rot + (base + origamiPrism.boost) * dt) % (2 * Math.PI)
                        origamiPrism.colorPhase = (origamiPrism.colorPhase + ((full ? 0.13 : 0) + origamiPrism.boost * 0.06) * dt) % 1.0
                        origamiPrism.sheen = (origamiPrism.sheen + ((full ? 0.26 : 0) + origamiPrism.boost * 0.12) * dt) % 1.0
                        origamiPrism.boost = origamiPrism.boost > 0.002 ? origamiPrism.boost * Math.exp(-dt * 3.6) : 0
                        origamiPrism.flash = origamiPrism.flash > 0.002 ? origamiPrism.flash * Math.exp(-dt * 4.2) : 0
                        origamiPrism.requestPaint()
                      }
                    }

                    onOutlineColorChanged: requestPaint()
                    onVisibleChanged: if (visible) requestPaint()

                    onPaint: {
                      const ctx = getContext("2d")
                      ctx.reset()
                      const kOpal = [
                        [174, 0.86, 0.72], [198, 0.90, 0.70], [228, 0.86, 0.68], [268, 0.84, 0.70],
                        [318, 0.86, 0.72], [350, 0.84, 0.76], [38, 0.86, 0.74], [174, 0.86, 0.72]
                      ]
                      function opal(t, satScale, lightShift, alpha) {
                        t = ((t % 1.0) + 1.0) % 1.0
                        const last = kOpal.length - 1
                        const pos = t * last
                        const i = Math.min(Math.floor(pos), last - 1)
                        const f = pos - i
                        const a = kOpal[i], b = kOpal[i + 1]
                        let dh = b[0] - a[0]
                        if (dh > 180) dh -= 360
                        if (dh < -180) dh += 360
                        const h = (((a[0] + dh * f) % 360) + 360) % 360
                        const sat = Math.max(0.25, Math.min(0.98, (a[1] + (b[1] - a[1]) * f) * satScale))
                        const l = Math.max(0.26, Math.min(0.94, a[2] + (b[2] - a[2]) * f + lightShift - (lightTheme ? 0.08 : 0)))
                        return "hsla(" + h.toFixed(1) + "," + (sat * 100).toFixed(1) + "%," + (l * 100).toFixed(1) + "%," + alpha.toFixed(3) + ")"
                      }

                      const side = Math.min(width, height)
                      const s = side / 32.0
                      const step = Math.PI / 3
                      const r = ((rot % step) + step) % step
                      const lift = 1 + flash * 0.055
                      const floatY = Math.sin(rot * 2) * 0.35

                      ctx.save()
                      ctx.translate(width / 2, height / 2 + floatY * s)
                      ctx.scale(s * lift, s * lift)
                      ctx.translate(-16, -16)

                      const cx = 16, crownY = 4.2, midCrownY = 8.4, girdleY = 12.6, midPavY = 19.8, culetY = 28.8
                      const crownW = 8.6, midCrownW = 11.4, girdleW = 13.8, midPavW = 7.6
                      const tShift = colorPhase

                      // Soft pearly glow
                      const glow = ctx.createRadialGradient(cx, 15.5, 2.0, cx, 15.5, 14.8)
                      glow.addColorStop(0, opal(0.14 + tShift, 1.0, 0.05, 0.24 + flash * 0.16))
                      glow.addColorStop(0.55, opal(0.56 + tShift, 0.95, -0.04, 0.10))
                      glow.addColorStop(1, "rgba(0,0,0,0)")
                      ctx.fillStyle = glow
                      ctx.fillRect(0, 0, 32, 32)

                      function traceOutline() {
                        ctx.beginPath()
                        ctx.moveTo(cx - crownW, crownY)
                        ctx.lineTo(cx + crownW, crownY)
                        ctx.lineTo(cx + girdleW, girdleY)
                        ctx.lineTo(cx, culetY)
                        ctx.lineTo(cx - girdleW, girdleY)
                        ctx.closePath()
                      }

                      ctx.save()
                      traceOutline()
                      ctx.clip()

                      function tri(ax, ay, bx, by, cxp, cyp, tA, tB, lit, depth) {
                        const g = ctx.createLinearGradient(ax, ay, cxp, cyp)
                        const top = (lit - 0.45) * 0.26 - depth * 0.16 + 0.06 + flash * 0.05
                        const bottom = (lit - 0.45) * 0.22 - depth * 0.22 - 0.04
                        g.addColorStop(0, opal(tA, 0.96, top, 0.97))
                        g.addColorStop(1, opal(tB, 1.0, bottom, 0.97))
                        ctx.fillStyle = g
                        ctx.beginPath()
                        ctx.moveTo(ax, ay)
                        ctx.lineTo(bx, by)
                        ctx.lineTo(cxp, cyp)
                        ctx.closePath()
                        ctx.fill()
                      }

                      const creases = []
                      const ridges = []
                      const half = Math.PI / 2
                      for (let k = -2; k <= 2; ++k) {
                        const raw0 = -half + r + k * step
                        const raw1 = raw0 + step
                        if (raw1 <= -half + 0.001 || raw0 >= half - 0.001) continue
                        const a0 = Math.max(-half, raw0), a1 = Math.min(half, raw1)
                        const mid = Math.max(-half, Math.min(half, (raw0 + raw1) / 2))
                        const u0 = Math.sin(a0), u1 = Math.sin(a1), um = Math.sin(mid)
                        if (raw0 > -half && raw0 < half) ridges.push(raw0)
                        const t0x = cx + u0 * crownW, t1x = cx + u1 * crownW
                        const g0x = cx + u0 * girdleW, g1x = cx + u1 * girdleW
                        const cmx = cx + um * midCrownW, pmx = cx + um * midPavW
                        const lit = Math.max(0, Math.cos(mid + 0.36))
                        const litL = Math.max(0, Math.cos(mid + 0.62))
                        const litR = Math.max(0, Math.cos(mid + 0.08))
                        const t = (um + 1) * 0.32 + tShift
                        tri(t0x, crownY, t1x, crownY, cmx, midCrownY, t - 0.06, t + 0.08, Math.min(1, lit + 0.30), 0.0)
                        tri(t0x, crownY, cmx, midCrownY, g0x, girdleY, t + 0.08, t + 0.24, Math.min(1, litL + 0.14), 0.10)
                        tri(t1x, crownY, g1x, girdleY, cmx, midCrownY, t + 0.20, t + 0.36, Math.max(0.14, litR), 0.16)
                        tri(g0x, girdleY, cmx, midCrownY, g1x, girdleY, t + 0.30, t + 0.46, Math.min(1, lit + 0.08), 0.12)
                        tri(g0x, girdleY, g1x, girdleY, pmx, midPavY, t + 0.12, t + 0.30, Math.min(1, lit + 0.12), 0.16)
                        tri(g0x, girdleY, pmx, midPavY, cx, culetY, t + 0.34, t + 0.52, Math.max(0.08, litL * 0.72), 0.44)
                        tri(pmx, midPavY, g1x, girdleY, cx, culetY, t - 0.10, t + 0.14, Math.max(0.12, litR * 0.84), 0.30)
                        if (Math.cos(mid) > 0.08) {
                          creases.push([t0x, crownY, cmx, midCrownY], [t1x, crownY, cmx, midCrownY],
                                       [g0x, girdleY, cmx, midCrownY], [g1x, girdleY, cmx, midCrownY],
                                       [g0x, girdleY, pmx, midPavY], [g1x, girdleY, pmx, midPavY],
                                       [pmx, midPavY, cx, culetY])
                        }
                      }

                      // Glossy sweeping reflection + secondary streak
                      const x1 = -12 + sheen * 56
                      const sweep = ctx.createLinearGradient(x1 - 8.5, 2, x1 + 8.5, 24)
                      sweep.addColorStop(0, "rgba(255,255,255,0)")
                      sweep.addColorStop(0.30, opal(0.12 + tShift, 1.0, 0.16, 0.24 + flash * 0.18))
                      sweep.addColorStop(0.50, "rgba(255,255,255," + Math.min(1, 0.64 + flash * 0.24).toFixed(3) + ")")
                      sweep.addColorStop(0.70, opal(0.64 + tShift, 1.0, 0.16, 0.22 + flash * 0.16))
                      sweep.addColorStop(1, "rgba(255,255,255,0)")
                      ctx.fillStyle = sweep
                      ctx.fillRect(0, 0, 32, 32)

                      const x2 = -10 + ((sheen + 0.48) % 1.0) * 52
                      const streak = ctx.createLinearGradient(x2 - 3.6, 3, x2 + 3.6, 22)
                      streak.addColorStop(0, "rgba(255,255,255,0)")
                      streak.addColorStop(0.5, "rgba(255,255,255," + (0.34 + flash * 0.18).toFixed(3) + ")")
                      streak.addColorStop(1, "rgba(255,255,255,0)")
                      ctx.fillStyle = streak
                      ctx.fillRect(0, 0, 32, 32)

                      // Facet fold lines
                      ctx.strokeStyle = lightTheme ? "rgba(255,255,255,0.58)" : "rgba(255,255,255,0.52)"
                      ctx.lineWidth = 0.68
                      ctx.lineCap = "round"
                      ctx.lineJoin = "round"
                      ctx.beginPath()
                      ctx.moveTo(cx - girdleW, girdleY)
                      ctx.lineTo(cx + girdleW, girdleY)
                      for (let i = 0; i < ridges.length; ++i) {
                        const u = Math.sin(ridges[i])
                        ctx.moveTo(cx + u * crownW, crownY)
                        ctx.lineTo(cx + u * girdleW, girdleY)
                        ctx.lineTo(cx, culetY)
                      }
                      for (let j = 0; j < creases.length; ++j) {
                        const l = creases[j]
                        ctx.moveTo(l[0], l[1])
                        ctx.lineTo(l[2], l[3])
                      }
                      ctx.stroke()
                      ctx.restore()

                      // Crisp outer diamond outline
                      traceOutline()
                      ctx.strokeStyle = Qt.alpha(outlineColor, lightTheme ? 0.72 : 0.86)
                      ctx.lineWidth = 1.25
                      ctx.lineCap = "round"
                      ctx.lineJoin = "round"
                      ctx.stroke()

                      // Ridge star sparkles
                      for (let i = 0; i < ridges.length; ++i) {
                        const spark = Math.pow(Math.max(0, Math.cos(ridges[i] + 0.42)), 10.0)
                        if (spark <= 0.04) continue
                        const sx = cx + Math.sin(ridges[i]) * girdleW
                        const sy = girdleY
                        const arm = (1.6 + 2.4 * spark) * (1 + flash * 0.35)
                        const waist = arm * 0.23
                        ctx.fillStyle = "rgba(255,255,255," + Math.min(1, spark * (0.95 + flash * 0.25)).toFixed(3) + ")"
                        ctx.beginPath()
                        ctx.moveTo(sx, sy - arm)
                        ctx.lineTo(sx + waist, sy - waist)
                        ctx.lineTo(sx + arm, sy)
                        ctx.lineTo(sx + waist, sy + waist)
                        ctx.lineTo(sx, sy + arm)
                        ctx.lineTo(sx - waist, sy + waist)
                        ctx.lineTo(sx - arm, sy)
                        ctx.lineTo(sx - waist, sy - waist)
                        ctx.closePath()
                        ctx.fill()
                      }
                      ctx.restore()
                    }

                    MouseArea {
                      anchors.fill: parent
                      hoverEnabled: true
                      cursorShape: Qt.PointingHandCursor
                      onEntered: origamiPrism.flap()
                      onClicked: origamiPrism.flap()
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
                      font.pixelSize: 21
                      font.weight: Font.Bold
                    }
                    Text {
                      text: Qt.formatDate(parent.now, "dddd, d MMM")
                      color: Qt.alpha(foldPill.ink, 0.68)
                      font.family: foldPill.family
                      font.pixelSize: 11
                      font.weight: Font.Medium
                    }
                  }
                }

                // Minimal One UI borderless header icon buttons
                Row {
                  anchors.right: parent.right
                  anchors.verticalCenter: parent.verticalCenter
                  spacing: 6

                  Repeater {
                    model: [
                      { icon: "󰏘", tip: "Themes", act: "themes" },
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
                          if (modelData.act === "themes") {
                            foldPanel.viewMode = "themes"
                          } else if (modelData.act === "widgets") {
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

              // 2. Signature Samsung One UI Circular Quick Settings Tiles (live synced!)
              Row {
                width: parent.width
                Repeater {
                  model: [
                    { icon: foldPill.muted ? "󰖁" : "󰕾", label: foldPill.muted ? "Muted" : "Sound", active: !foldPill.muted, act: "mute" },
                    { icon: "󰔎", label: "Night Light", active: root.foldNightlightOn, act: "nightlight" },
                    { icon: "", label: "Stay Awake", active: root.foldStayAwake, act: "idle" },
                    { icon: "󰂛", label: "Do Not Disturb", active: root.foldDnd, act: "dnd" }
                  ]
                  delegate: Item {
                    required property var modelData
                    width: parent.width / 4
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
                            if (modelData.act === "mute") {
                              if (root.foldSink && root.foldSink.audio)
                                root.foldSink.audio.muted = !root.foldSink.audio.muted
                            } else if (modelData.act === "nightlight") {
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

              // 3. One UI Thick Full-Pill Volume Slider + Media Output Switcher Pill
              Column {
                width: parent.width
                spacing: 8

                // Signature One UI full-pill slider (track & fill share radius = height/2, icon inside)
                Item {
                  width: parent.width
                  height: 36

                  Rectangle {
                    id: volPillTrack
                    anchors.fill: parent
                    radius: height / 2
                    color: Qt.alpha(foldPill.ink, 0.12)
                    clip: true

                    readonly property real ratio: foldPill.muted || foldPill.level < 0
                        ? 0 : Math.min(1, Math.max(0, foldPill.level / 100.0))

                    Rectangle {
                      anchors.left: parent.left
                      anchors.top: parent.top
                      anchors.bottom: parent.bottom
                      width: Math.max(parent.ratio > 0.01 ? parent.height : 0, parent.width * parent.ratio)
                      radius: height / 2
                      color: foldPill.accent
                      Behavior on width { NumberAnimation { duration: 65 } }
                    }

                    Text {
                      anchors.left: parent.left
                      anchors.leftMargin: 13
                      anchors.verticalCenter: parent.verticalCenter
                      text: foldPill.muted ? "󰖁" : (foldPill.level > 50 ? "󰕾" : "󰖀")
                      color: volPillTrack.ratio > 0.06 ? foldPill.onAccent : foldPill.ink
                      font.pixelSize: 15
                    }

                    Text {
                      anchors.right: parent.right
                      anchors.rightMargin: 14
                      anchors.verticalCenter: parent.verticalCenter
                      text: foldPill.muted ? "Muted" : (foldPill.level >= 0 ? foldPill.level + "%" : "—")
                      color: volPillTrack.ratio > 0.86 ? foldPill.onAccent : foldPill.ink
                      font.family: foldPill.family
                      font.pixelSize: 12
                      font.weight: Font.Bold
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
                }

                // One UI "Media output" tonal pill -> opens inline Audio Output & Player Picker
                Rectangle {
                  width: parent.width
                  height: 30
                  radius: 15
                  color: Qt.alpha(foldPill.ink, outHover.hovered ? 0.14 : 0.07)
                  Behavior on color { ColorAnimation { duration: 120 } }

                  Row {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 7

                    Text {
                      anchors.verticalCenter: parent.verticalCenter
                      text: "󰓃"
                      color: foldPill.accent
                      font.pixelSize: 13
                    }
                    Text {
                      anchors.verticalCenter: parent.verticalCenter
                      width: parent.width - 54
                      elide: Text.ElideRight
                      text: "Media output  ·  " + foldPanel.currentSinkLabel
                      textFormat: Text.PlainText
                      color: Qt.alpha(foldPill.ink, 0.86)
                      font.family: foldPill.family
                      font.pixelSize: 11
                      font.weight: Font.Medium
                    }
                    Text {
                      anchors.verticalCenter: parent.verticalCenter
                      text: "›"
                      color: Qt.alpha(foldPill.ink, 0.58)
                      font.pixelSize: 14
                      font.weight: Font.Bold
                    }
                  }
                  HoverHandler { id: outHover }
                  MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: foldPanel.viewMode = "media"
                  }
                }
              }

              // 4. Borderless Tonal Now Playing Strip (Album art corners strictly follow frames.rounding!)
              Rectangle {
                width: parent.width
                height: 70
                radius: 18
                color: Qt.alpha(foldPill.ink, 0.07)

                Row {
                  anchors.fill: parent
                  anchors.margins: 9
                  spacing: 12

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
                    width: Math.max(80, parent.width - 52 - 108 - 24)
                    spacing: 2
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
                      text: foldPill.trackArtist !== "" ? foldPill.trackArtist : "Tap Media output to switch devices"
                      textFormat: Text.PlainText
                      elide: Text.ElideRight
                      color: Qt.alpha(foldPill.ink, 0.66)
                      font.family: foldPill.family
                      font.pixelSize: 11
                    }
                  }

                  Row {
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 4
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
                }
              }

              // 5. Borderless One UI Quick Action Pill Strip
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

            // One UI bottom pull-up collapse handle
            Item {
              width: 72; height: 14
              anchors.horizontalCenter: parent.horizontalCenter
              anchors.bottom: parent.bottom
              Rectangle {
                anchors.centerIn: parent
                width: 38; height: 4; radius: 2
                color: Qt.alpha(foldPill.ink, handleHover.hovered ? 0.55 : 0.28)
                Behavior on color { ColorAnimation { duration: 120 } }
              }
              HoverHandler { id: handleHover }
              MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: foldPanel.closePanel()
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
                          text: modelData.playing ? "▶" : "♪"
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