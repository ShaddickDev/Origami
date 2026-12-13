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

  // Start the session service at login even when no helper is installed.
  // Never undo the explicit off switch when the host reloads.
  Process {
    id: activate
    command: ["sh", "-c", 'test -f "${XDG_STATE_HOME:-$HOME/.local/state}/origami/disabled.json" || exec busctl --user call org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus StartServiceByName su io.github.shaddickdev.Origami 0']
  }
  Process {
    id: check
    command: ["sh", "-c", "command -v origamid >/dev/null || [ -x \"$HOME/.local/bin/origamid\" ]"]
    onExited: (code) => {
      if (code !== 0)
        Quickshell.execDetached(["xdg-terminal-exec", "--", "bash", root.here + "/install"])
      else activate.running = true
    }
  }

  Component.onCompleted: check.running = true
  Component.onDestruction: Quickshell.execDetached(["setsid", "-f", root.stateDir + "/leave"])
}
