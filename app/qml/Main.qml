// Placeholder for the redesigned app: the Prism and a rail of the planned
// modules. The real design comes in phase 1 once the look is agreed.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: window
    width: 960
    height: 620
    visible: true
    title: "Origami"
    color: palette.window

    readonly property var modules: [
        "Bar", "Themes", "Wallpapers", "Glass", "Frame organiser",
        "Shell manager", "Lock screen", "Shortcuts", "Advanced"
    ]

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: 220
            color: Qt.darker(window.color, 1.08)

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 16
                spacing: 6

                Image {
                    source: "qrc:/qt/qml/Origami/icons/origami.svg"
                    sourceSize: Qt.size(56, 56)
                    Layout.alignment: Qt.AlignHCenter
                    Layout.bottomMargin: 12
                }

                Repeater {
                    model: window.modules
                    delegate: ItemDelegate {
                        required property string modelData
                        required property int index
                        text: modelData
                        Layout.fillWidth: true
                        highlighted: rail.current === index
                        onClicked: rail.current = index
                    }
                }

                Item { Layout.fillHeight: true }
            }
            QtObject { id: rail; property int current: 0 }
        }

        Label {
            Layout.fillWidth: true
            Layout.fillHeight: true
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            text: window.modules[rail.current] + "\n\nComing in the Origami rebuild"
            opacity: 0.7
        }
    }
}
