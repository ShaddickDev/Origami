component FoldChoice: Rectangle {
  id: choice
  required property var pill
  property string label
  signal chosen()
  anchors.verticalCenter: parent.verticalCenter
  height: parent.height - 4
  radius: height / 2
  color: Qt.alpha(choice.pill.accent, hit.containsMouse ? 0.22 : 0)
  Text {
    anchors.centerIn: parent
    text: choice.label
    color: hit.containsMouse ? choice.pill.accent : choice.pill.ink
    font.family: choice.pill.family
    font.pixelSize: choice.label.length === 1 ? 18 : 12
    font.weight: Font.Medium
    fontSizeMode: Text.Fit
    width: parent.width - 4
    horizontalAlignment: Text.AlignHCenter
  }
  MouseArea {
    id: hit
    anchors.fill: parent
    hoverEnabled: true
    cursorShape: Qt.PointingHandCursor
    onClicked: choice.chosen()
  }
}
