import QtQuick 2.0
import Sailfish.Silica 1.0
import io.thp.pyotherside 1.5

ApplicationWindow {
    id: app
    initialPage: Component {
        Page {
            id: page
            property string mode: "text"
            property bool busy: false
            property string statusText: "Choose Text, URL, or Erase, then tap Write."
            property bool statusOk: false
            property bool statusErr: false

            Python {
                id: py
                Component.onCompleted: {
                    addImportPath('/usr/share/dubai-nfc-writer')
                    importModule('nfc_writer', function() {})
                    setHandler('progress', function(msg) {
                        page.statusText = msg
                    })
                }
            }

            SilicaFlickable {
                anchors.fill: parent
                contentHeight: col.height + Theme.paddingLarge * 2

                Column {
                    id: col
                    width: parent.width
                    spacing: Theme.paddingMedium

                    PageHeader {
                        title: "NFC Writer"
                        description: "Type 2 tags (NTAG / Ultralight)"
                    }

                    ComboBox {
                        label: "Record type"
                        currentIndex: 0
                        enabled: !page.busy
                        menu: ContextMenu {
                            MenuItem { text: "Text"; onClicked: page.mode = "text" }
                            MenuItem { text: "URL"; onClicked: page.mode = "url" }
                            MenuItem { text: "Erase tag"; onClicked: page.mode = "erase" }
                        }
                    }

                    TextArea {
                        id: inputField
                        width: parent.width
                        visible: page.mode !== "erase"
                        enabled: !page.busy
                        label: page.mode === "url" ? "URL (e.g. https://jolla.com)" : "Text"
                        placeholderText: page.mode === "url" ? "https://example.com" : "Hello from Sailfish OS!"
                        inputMethodHints: page.mode === "url" ? (Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText) : Qt.ImhNone
                        EnterKey.enabled: text.length > 0
                        EnterKey.onClicked: focus = false
                    }

                    Row {
                        anchors.horizontalCenter: parent.horizontalCenter
                        spacing: Theme.paddingLarge

                        Button {
                            text: page.busy ? "Waiting..." : "Write to tag"
                            enabled: !page.busy
                            onClicked: {
                                page.busy = true
                                page.statusOk = false
                                page.statusErr = false
                                page.statusText = "Hold NFC tag to phone..."
                                py.call('nfc_writer.write_tag', [page.mode, inputField.text, 30], function(res) {
                                    page.busy = false
                                    if (res && res.ok) {
                                        page.statusOk = true
                                        page.statusText = res.message
                                    } else {
                                        page.statusErr = true
                                        page.statusText = (res && res.error) ? res.error : "Write failed."
                                    }
                                })
                            }
                        }

                        Button {
                            text: "Cancel"
                            visible: page.busy
                            onClicked: py.call('nfc_writer.cancel', [], function() {})
                        }
                    }

                    BusyIndicator {
                        anchors.horizontalCenter: parent.horizontalCenter
                        size: BusyIndicatorSize.Medium
                        running: page.busy
                        visible: page.busy
                    }

                    Label {
                        x: Theme.horizontalPageMargin
                        width: parent.width - 2 * Theme.horizontalPageMargin
                        wrapMode: Text.WordWrap
                        horizontalAlignment: Text.AlignHCenter
                        font.pixelSize: Theme.fontSizeSmall
                        color: page.statusOk ? "#4ade80" : (page.statusErr ? "#f87171" : Theme.secondaryHighlightColor)
                        text: page.statusText
                    }
                }
            }
        }
    }
}
