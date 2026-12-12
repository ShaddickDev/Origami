import QtQuick
import SddmComponents 2.0

// Origami's login screen: a sheet of paper in the theme's colours, the
// time, and one field for the password. Up and down pick the user; F10
// picks the session.
Rectangle {
  id: root
  width: 1920
  height: 1080
  color: config.background || "#1a1b26"

  readonly property color ink: config.foreground || "#c0caf5"
  readonly property color accent: config.accent || "#7aa2f7"
  property int userIndex: userModel.lastIndex >= 0 ? userModel.lastIndex : 0
  property int sessionIndex: sessionModel.lastIndex >= 0 ? sessionModel.lastIndex : 0
  property string message: ""

  function userName() {
    var i = userModel.index(root.userIndex, 0)
    return userModel.data(i, Qt.UserRole + 1) || ""
  }
  function realName() {
    var i = userModel.index(root.userIndex, 0)
    return userModel.data(i, Qt.UserRole + 2) || root.userName()
  }
  function sessionName() {
    var i = sessionModel.index(root.sessionIndex, 0)
    return sessionModel.data(i, Qt.UserRole + 4) || ""
  }

  Connections {
    target: sddm
    function onLoginFailed() {
      root.message = "That password didn't work. Try again."
      password.text = ""
      shake.start()
    }
    function onLoginSucceeded() { root.message = "" }
  }

  // A soft light across the paper, in the accent.
  Rectangle {
    anchors.fill: parent
    gradient: Gradient {
      orientation: Gradient.Horizontal
      GradientStop { position: 0.0; color: Qt.rgba(root.accent.r, root.accent.g, root.accent.b, 0.10) }
      GradientStop { position: 0.6; color: "transparent" }
    }
  }

  Column {
    anchors.centerIn: parent
    spacing: 22

    Text {
      id: clock
      anchors.horizontalCenter: parent.horizontalCenter
      color: root.ink
      font.pixelSize: 96
      font.weight: Font.DemiBold
      text: Qt.formatTime(new Date(), "hh:mm")
      Timer {
        interval: 1000
        running: true
        repeat: true
        onTriggered: {
          var now = new Date()
          clock.text = Qt.formatTime(now, "hh:mm")
          dateText.text = Qt.formatDate(now, "dddd d MMMM")
        }
      }
    }
    Text {
      id: dateText
      anchors.horizontalCenter: parent.horizontalCenter
      color: Qt.rgba(root.ink.r, root.ink.g, root.ink.b, 0.7)
      font.pixelSize: 20
      text: Qt.formatDate(new Date(), "dddd d MMMM")
    }
    Item { width: 1; height: 26 }
    Text {
      anchors.horizontalCenter: parent.horizontalCenter
      color: root.ink
      font.pixelSize: 22
      font.weight: Font.DemiBold
      text: root.realName()
    }
    Rectangle {
      id: field
      anchors.horizontalCenter: parent.horizontalCenter
      width: 360
      height: 48
      radius: 6
      color: Qt.rgba(root.ink.r, root.ink.g, root.ink.b, 0.08)
      border.width: password.activeFocus ? 2 : 1
      border.color: password.activeFocus ? root.accent : Qt.rgba(root.ink.r, root.ink.g, root.ink.b, 0.35)
      SequentialAnimation on anchors.horizontalCenterOffset {
        id: shake
        running: false
        NumberAnimation { to: -12; duration: 50 }
        NumberAnimation { to: 10; duration: 60 }
        NumberAnimation { to: -6; duration: 50 }
        NumberAnimation { to: 0; duration: 40 }
      }
      TextInput {
        id: password
        anchors.fill: parent
        anchors.margins: 14
        verticalAlignment: TextInput.AlignVCenter
        horizontalAlignment: TextInput.AlignHCenter
        color: root.ink
        font.pixelSize: 18
        echoMode: TextInput.Password
        passwordCharacter: "●"
        focus: true
        clip: true
        onAccepted: sddm.login(root.userName(), password.text, root.sessionIndex)
        Keys.onUpPressed: if (userModel.count > 0) root.userIndex = (root.userIndex + userModel.count - 1) % userModel.count
        Keys.onDownPressed: if (userModel.count > 0) root.userIndex = (root.userIndex + 1) % userModel.count
        Keys.onPressed: function (event) {
          if (event.key === Qt.Key_F10) {
            root.sessionIndex = (root.sessionIndex + 1) % Math.max(1, sessionModel.count)
            event.accepted = true
          }
        }
      }
      Text {
        anchors.centerIn: parent
        visible: password.text.length === 0
        color: Qt.rgba(root.ink.r, root.ink.g, root.ink.b, 0.5)
        font.pixelSize: 16
        text: "Password"
      }
    }
    Text {
      anchors.horizontalCenter: parent.horizontalCenter
      color: root.accent
      font.pixelSize: 15
      text: root.message
      visible: text.length > 0
    }
  }

  Text {
    anchors.left: parent.left
    anchors.bottom: parent.bottom
    anchors.margins: 28
    color: Qt.rgba(root.ink.r, root.ink.g, root.ink.b, 0.6)
    font.pixelSize: 14
    text: root.sessionName() + (sessionModel.count > 1 ? "   ·   F10 for another session" : "")
  }
  Row {
    anchors.right: parent.right
    anchors.bottom: parent.bottom
    anchors.margins: 28
    spacing: 24
    Text {
      color: Qt.rgba(root.ink.r, root.ink.g, root.ink.b, 0.6)
      font.pixelSize: 14
      text: "Restart"
      visible: sddm.canReboot
      MouseArea { anchors.fill: parent; onClicked: sddm.reboot() }
    }
    Text {
      color: Qt.rgba(root.ink.r, root.ink.g, root.ink.b, 0.6)
      font.pixelSize: 14
      text: "Shut down"
      visible: sddm.canPowerOff
      MouseArea { anchors.fill: parent; onClicked: sddm.powerOff() }
    }
  }
}
