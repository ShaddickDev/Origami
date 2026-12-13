//! Adapt the installed shell's bar, keeping its widget host and gestures.
//! Only the local copy is changed. The module ledger owns all three files.
use crate::{
    ctx::Ctx,
    error::{fail, At, Result},
    ledger::Store,
};
use serde_json::json;
use std::{fs, path::Path};

const SETTINGS: &str = r#"
  readonly property var foldMedia: shell && typeof shell.firstPartyServiceFor === "function"
      ? shell.firstPartyServiceFor("omarchy.media") : null
  readonly property var foldSink: foldShape === "island" ? Pipewire.defaultAudioSink : null
  PwObjectTracker { objects: root.foldSink ? [root.foldSink] : [] }
  readonly property int foldVolume: foldSink?.audio ? Math.round(foldSink.audio.volume * 100) : -1
  readonly property bool foldMuted: !!foldSink?.audio?.muted
  property string foldShape: "strip"
  property bool foldHide: false
  FileView {
    path: (Quickshell.env("XDG_CONFIG_HOME") || root.home + "/.config") + "/origami/settings.json"
    watchChanges: true
    printErrors: false
    onFileChanged: reload()
    onLoaded: {
      try {
        const settings = JSON.parse(text())
        root.foldShape = settings["bar.style"] || "strip"
        root.foldHide = settings["bar.autohide"] === true
      } catch (error) { console.warn("Origami bar settings", error) }
    }
  }
"#;

const REVEAL: &str = r#"
    Region { id: foldInput; item: foldPill }
    property bool foldRevealed: false
    readonly property bool foldHeld: foldHover.hovered || dragActive || !!root.activePopout
    onFoldHeldChanged: {
      if (foldHeld) { foldDelay.stop(); foldRevealed = true }
      else foldDelay.restart()
    }
    Timer { id: foldDelay; interval: 500; onTriggered: barWindow.foldRevealed = barWindow.foldHeld }
    HoverHandler { id: foldHover; parent: barStrip; blocking: false }
    readonly property int foldOffset: root.barHidden ? -surfaceThickness :
        root.foldHide && !foldRevealed && !(foldPill.island && foldPill.showingActivity) ? 3 - surfaceThickness : 0
"#;

fn style(source: &str) -> String {
    let loader = "sourceComponent: root.vertical ? verticalBar : horizontalBar";
    let mask = "mask: underFullscreen && !dragActive ? noInputRegion : null";
    if ![loader, mask, "id: barStrip", "id: barWindow", "id: root"]
        .iter()
        .all(|hook| source.contains(hook))
    {
        return source.to_owned();
    }
    let mut qml = format!("import Quickshell.Services.Pipewire\n{source}")
        .replacen(mask, "mask: underFullscreen && !dragActive ? noInputRegion : foldPill.island ? foldInput : null", 1)
        .replacen("anchors.fill: parent\n        sourceComponent: root.vertical ? verticalBar : horizontalBar",
            r#"id: foldDeck
        readonly property bool folded: foldPill.island
        readonly property real room: Math.max(0, foldPill.extent - foldPill.nav - 16 - (foldPill.overflow ? foldPill.nav : 0))
        readonly property real travel: Math.max(0, foldPill.contentLength + 16 - room)
        width: folded && !root.vertical ? room : parent.width
        height: folded && root.vertical ? room : parent.height
        x: folded && !root.vertical ? foldPill.x + foldPill.nav + 6 : 0
        y: folded && root.vertical ? foldPill.y + foldPill.nav + 6 : 0
        clip: folded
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
        .replacen("id: barStrip\n", &format!("id: barStrip\n{}", include_str!("Island.qml")), 1)
        .replacen("id: root\n", &format!("id: root\n{SETTINGS}{}", include_str!("FoldChoice.qml")), 1)
        .replacen("id: barWindow\n", &format!("id: barWindow\n{REVEAL}"), 1)
        .replace(
            "exclusiveZone: surfaceThickness",
            "exclusiveZone: root.foldHide ? 0 : surfaceThickness",
        )
        .replace(
            "root.barHidden && barWindow.surfaceEdge",
            "barWindow.surfaceEdge",
        )
        .replace(
            "? -barWindow.surfaceThickness : 0",
            "? barWindow.foldOffset : 0",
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
    let fill = "color: root.transparent ? \"transparent\" : (root.glassy ? root.glassBackground : root.background)";
    qml = qml.replacen(
        fill,
        &format!(
            r#"{fill}
        visible: root.foldShape !== "island"
        radius: root.foldShape === "floating" ? 7 : 0
        anchors.leftMargin: !root.vertical && radius ? 6 : 0
        anchors.rightMargin: anchors.leftMargin
        anchors.topMargin: root.vertical && radius ? 6 : 0
        anchors.bottomMargin: anchors.topMargin
        border.width: radius && !root.transparent ? 1 : 0
        border.color: Qt.alpha(root.foreground, 0.25)"#
        ),
        1,
    );
    qml
}

pub fn install(ctx: &Ctx, store: &mut Store, edge: &str) -> Result<()> {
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
    for (name, data) in [
        ("BarModel.js", fs::read(&model).at(&model)?),
        (
            "Bar.qml",
            style(&fs::read_to_string(&qml).at(&qml)?).into_bytes(),
        ),
        ("manifest.json", serde_json::to_vec_pretty(&manifest)?),
    ] {
        store.write_file("origami.bar", &dir.join(name), &data, 0o644)?;
    }
    let shell = ctx.expand("~/.config/omarchy/shell.json")?;
    store.json_set("origami.bar", &shell, "/bar/position", json!(edge))?;
    store.json_set("origami.bar", &shell, "/bar/id", json!("origami.bar"))
}
