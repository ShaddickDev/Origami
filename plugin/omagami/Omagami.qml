import QtQuick
import Quickshell
import Quickshell.Io

// Omagami's service, one for the whole shell. It draws nothing. Origami
// itself runs outside the shell (the origami app and origamid): when it isn't
// installed yet, this builds it from the plugin's own copy of the repo, in a
// terminal so it can be watched. When the service goes away it starts
// `leave`, which takes Origami away again only if the plugin was removed.
Item {
  id: root
  visible: false

  property var shell: null

  readonly property string home: Quickshell.env("HOME")
  readonly property string stateDir: (Quickshell.env("XDG_STATE_HOME") || (home + "/.local/state")) + "/origami-omagami"
  // This file's folder, as a path: <plugin>/plugin/omagami.
  readonly property string here: decodeURIComponent(Qt.resolvedUrl(".").toString().replace(/^file:\/\//, "")).replace(/\/$/, "")

  // Installed by a package, or by this plugin before: nothing to do.
  Process {
    id: check
    command: ["sh", "-c", "command -v origamid >/dev/null || [ -x \"$HOME/.local/bin/origamid\" ]"]
    onExited: (code) => {
      if (code !== 0)
        Quickshell.execDetached(["xdg-terminal-exec", "--", "bash", root.here + "/install"])
    }
  }

  Component.onCompleted: check.running = true
  Component.onDestruction: Quickshell.execDetached(["setsid", "-f", root.stateDir + "/leave"])
}
