import QtQuick

// Omagami's service, one for the whole shell. Origami itself runs outside the
// shell (the origami app and origamid); this is where the plugin will keep
// Omarchy's menus, OSD and theme in step with it. It draws nothing.
Item {
  id: root
  visible: false

  property var shell: null
}
