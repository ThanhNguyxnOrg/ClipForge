import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

ApplicationWindow {
    id: root
    visible: true
    width: 1200
    height: 820
    minimumWidth: 760
    minimumHeight: 520
    title: "ClipForge — Batch workspace"
    color: theme.canvas
    font.family: theme.sansFont
    font.pixelSize: 14

    Theme {
        id: theme
    }

    property int totalDone: 0
    property int totalCount: 0
    property bool submitted: false
    property bool cancellationRequested: false
    property bool stopped: false
    property bool hasError: false
    readonly property bool compact: height < 700 || width < 1000
    property string statusMessage: "Choose an input folder and a separate output folder."
    readonly property string stoppedFileMessage: "Stopped without a final result. This file may already have been written. Check the output folder before running again."
    readonly property bool inputMissing: submitted && inputDirField.text.trim().length === 0
    readonly property bool outputMissing: submitted && outputDirField.text.trim().length === 0

    component Caption: Label {
        textFormat: Text.PlainText
        color: theme.muted
        font.pixelSize: 13
    }

    component PlainTip: ToolTip {
        id: tip
        padding: 10
        implicitWidth: Math.min(root.width - 32, contentItem.implicitWidth + leftPadding + rightPadding)
        contentItem: Text {
            text: tip.text
            textFormat: Text.PlainText
            font: tip.font
            color: theme.ink
            wrapMode: Text.WrapAnywhere
        }
        background: Rectangle {
            color: theme.raised
            border.color: theme.border
            radius: theme.controlRadius
        }
    }

    component ActionButton: Button {
        id: control
        property bool primary: false
        implicitHeight: 44
        implicitWidth: Math.max(92, implicitContentWidth + 32)
        hoverEnabled: true
        leftPadding: 16
        rightPadding: 16
        opacity: enabled ? 1 : 0.45
        font.pixelSize: 14
        font.weight: Font.DemiBold
        contentItem: Text {
            text: control.text
            font: control.font
            color: control.primary ? theme.accentInk : theme.ink
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            radius: theme.controlRadius
            color: control.primary ? (control.down ? theme.accentPressed : control.hovered ? theme.accentHover : theme.accent) : (control.down ? theme.border : control.hovered ? theme.raised : theme.surface)
            border.width: control.visualFocus ? 2 : 1
            border.color: control.visualFocus ? theme.accent : control.primary ? "transparent" : theme.border
            Behavior on color {
                ColorAnimation {
                    duration: 120
                }
            }
        }
    }

    component PathField: TextField {
        id: control
        property bool invalid: false
        implicitHeight: 44
        leftPadding: 12
        rightPadding: 12
        font.pixelSize: 13
        font.family: theme.monoFont
        color: theme.ink
        placeholderTextColor: theme.muted
        selectionColor: theme.accent
        selectedTextColor: theme.accentInk
        selectByMouse: true
        background: Rectangle {
            radius: theme.controlRadius
            color: theme.canvas
            border.width: control.activeFocus ? 2 : 1
            border.color: control.invalid ? theme.danger : control.activeFocus ? theme.accent : theme.border
        }
    }

    component OptionCheck: CheckBox {
        id: control
        implicitHeight: 44
        spacing: 12
        hoverEnabled: true
        indicator: Rectangle {
            x: 0
            y: (control.height - height) / 2
            width: 20
            height: 20
            radius: 4
            color: control.checked ? theme.accent : theme.canvas
            border.color: control.visualFocus ? theme.accent : control.checked ? theme.accent : theme.muted
            border.width: control.visualFocus ? 2 : 1
            Text {
                anchors.centerIn: parent
                text: "✓"
                visible: control.checked
                color: theme.accentInk
                font.pixelSize: 15
                font.bold: true
            }
        }
        contentItem: Text {
            leftPadding: control.indicator.width + control.spacing
            text: control.text
            color: control.hovered ? theme.ink : theme.secondary
            font: control.font
            verticalAlignment: Text.AlignVCenter
        }
    }

    component SectionHeading: RowLayout {
        property string number
        property string title
        spacing: 12
        Caption {
            text: parent.number
            font.family: theme.monoFont
            color: theme.accent
        }
        Label {
            text: parent.title
            color: theme.ink
            font.pixelSize: 17
            font.weight: Font.DemiBold
        }
    }

    FolderDialog {
        id: inputDialog
        title: "Choose input folder"
        onAccepted: inputDirField.text = bridge.localFolderPath(selectedFolder)
    }
    FolderDialog {
        id: outputDialog
        title: "Choose output folder"
        onAccepted: outputDirField.text = bridge.localFolderPath(selectedFolder)
    }

    Connections {
        target: bridge
        function onTotalProgress(completed, total) {
            root.totalDone = completed;
            root.totalCount = total;
        }
        function onBatchFinished(ok, message) {
            root.stopped = root.cancellationRequested && !ok;
            root.cancellationRequested = false;
            root.hasError = !ok && !root.stopped;
            root.statusMessage = root.stopped ? "Batch stopped · Check the output folder; completed files are kept." : (ok ? "Batch finished · " : "Batch stopped · ") + message;
        }
        function onBatchError(message) {
            root.hasError = true;
            root.statusMessage = message;
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: root.compact ? 16 : 24
        spacing: root.compact ? 12 : 24

        RowLayout {
            spacing: 12
            Image {
                source: "qrc:/qt/qml/ClipForge/assets/clipforge-logo.svg"
                sourceSize.width: 36
                sourceSize.height: 36
                Layout.preferredWidth: 36
                Layout.preferredHeight: 36
                fillMode: Image.PreserveAspectFit
                Accessible.ignored: true
            }
            Label {
                text: "ClipForge"
                font.pixelSize: 21
                font.weight: Font.DemiBold
                color: theme.ink
            }
            Rectangle {
                implicitWidth: 1
                implicitHeight: 20
                color: theme.border
                Layout.leftMargin: 12
                Layout.rightMargin: 12
            }
            Caption {
                text: "Audio toolkit"
            }
            Item {
                Layout.fillWidth: true
            }
            Rectangle {
                implicitWidth: offlineLabel.implicitWidth + 24
                implicitHeight: 32
                radius: 16
                color: theme.surface
                border.color: theme.border
                Caption {
                    id: offlineLabel
                    anchors.centerIn: parent
                    text: "100% offline"
                    color: theme.secondary
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            ColumnLayout {
                spacing: 6
                Label {
                    text: "Batch workspace"
                    color: theme.ink
                    font.pixelSize: 30
                    font.weight: Font.DemiBold
                    font.letterSpacing: -0.7
                }
                Label {
                    text: "Normalize levels. Trim silence. Keep the originals."
                    visible: !root.compact
                    font.pixelSize: 14
                    color: theme.secondary
                }
            }
            Item {
                Layout.fillWidth: true
            }
            Caption {
                text: "WAV / PCM16 · PCM24 · Float32"
                visible: root.width >= 1100
                font.family: theme.monoFont
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: root.compact ? 12 : 16

            Rectangle {
                Layout.preferredWidth: root.width >= 1100 ? 336 : root.compact ? 280 : 300
                Layout.fillHeight: true
                radius: theme.panelRadius
                color: theme.surface
                border.color: theme.border
                ScrollView {
                    id: setupScroll
                    anchors.fill: parent
                    anchors.margins: 20
                    contentWidth: availableWidth
                    clip: true
                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                    ScrollBar.vertical.policy: ScrollBar.AlwaysOn
                    ColumnLayout {
                        width: setupScroll.availableWidth
                        spacing: 12
                        enabled: !bridge.running
                        opacity: enabled ? 1 : 0.55
                        SectionHeading {
                            number: "01"
                            title: "Folders"
                        }
                        Caption {
                            text: "Input folder"
                            Layout.topMargin: 8
                        }
                        PathField {
                            id: inputDirField
                            objectName: "inputDirField"
                            Layout.fillWidth: true
                            placeholderText: "Folder with WAV files"
                            Accessible.name: "Input folder"
                            invalid: root.inputMissing
                        }
                        Caption {
                            Layout.fillWidth: true
                            visible: root.inputMissing
                            text: "Choose an input folder."
                            color: theme.danger
                        }
                        ActionButton {
                            text: "Browse input…"
                            Layout.fillWidth: true
                            onClicked: inputDialog.open()
                        }
                        Caption {
                            text: "Output folder"
                            Layout.topMargin: 4
                        }
                        PathField {
                            id: outputDirField
                            objectName: "outputDirField"
                            Layout.fillWidth: true
                            placeholderText: "Separate destination folder"
                            Accessible.name: "Output folder"
                            invalid: root.outputMissing
                        }
                        Caption {
                            Layout.fillWidth: true
                            visible: root.outputMissing
                            text: "Choose an output folder."
                            color: theme.danger
                        }
                        ActionButton {
                            text: "Browse output…"
                            Layout.fillWidth: true
                            onClicked: outputDialog.open()
                        }
                        OptionCheck {
                            id: recursiveBox
                            text: "Include subfolders"
                            Layout.fillWidth: true
                        }
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: 1
                            color: theme.border
                            Layout.topMargin: 4
                            Layout.bottomMargin: 8
                        }
                        SectionHeading {
                            number: "02"
                            title: "Processing"
                        }
                        Caption {
                            text: "Operation"
                            Layout.topMargin: 8
                        }
                        ComboBox {
                            id: operationBox
                            objectName: "operationBox"
                            Layout.fillWidth: true
                            implicitHeight: 44
                            textRole: "label"
                            valueRole: "operation"
                            model: [
                                {
                                    label: "Normalize levels",
                                    operation: "normalize"
                                },
                                {
                                    label: "Trim silence",
                                    operation: "trim"
                                },
                                {
                                    label: "Normalize + trim",
                                    operation: "both"
                                }
                            ]
                            Accessible.name: "Operation"
                            leftPadding: 12
                            rightPadding: 32
                            contentItem: Text {
                                text: operationBox.displayText
                                font: operationBox.font
                                color: theme.ink
                                verticalAlignment: Text.AlignVCenter
                                elide: Text.ElideRight
                            }
                            indicator: Text {
                                x: operationBox.width - width - 12
                                y: (operationBox.height - height) / 2
                                text: "⌄"
                                color: theme.secondary
                                font.pixelSize: 18
                            }
                            background: Rectangle {
                                color: theme.canvas
                                radius: theme.controlRadius
                                border.color: operationBox.visualFocus ? theme.accent : theme.border
                                border.width: operationBox.visualFocus ? 2 : 1
                            }
                            delegate: ItemDelegate {
                                id: operationDelegate
                                required property var modelData
                                required property int index
                                width: operationBox.width - 8
                                implicitHeight: 44
                                highlighted: operationBox.highlightedIndex === index
                                contentItem: Text {
                                    text: modelData.label
                                    font: operationBox.font
                                    color: theme.ink
                                    verticalAlignment: Text.AlignVCenter
                                }
                                background: Rectangle {
                                    color: operationDelegate.highlighted ? theme.raised : "transparent"
                                    radius: theme.controlRadius
                                }
                            }
                            popup: Popup {
                                y: operationBox.height + 4
                                width: operationBox.width
                                padding: 4
                                implicitHeight: contentItem.implicitHeight + 8
                                contentItem: ListView {
                                    clip: true
                                    implicitHeight: contentHeight
                                    model: operationBox.popup.visible ? operationBox.delegateModel : null
                                    currentIndex: operationBox.highlightedIndex
                                }
                                background: Rectangle {
                                    color: theme.surface
                                    radius: theme.controlRadius
                                    border.color: theme.border
                                }
                            }
                        }
                        Caption {
                            Layout.fillWidth: true
                            text: operationBox.currentValue === "normalize" ? "Peak target: −1 dBFS" : operationBox.currentValue === "trim" ? "Silence threshold: −45 dBFS" : "Peak: −1 dBFS · Silence: −45 dBFS"
                            wrapMode: Text.WordWrap
                        }
                        OptionCheck {
                            id: dryRunBox
                            objectName: "dryRunBox"
                            text: "Dry run · don't write files"
                            Layout.fillWidth: true
                        }
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                radius: theme.panelRadius
                color: theme.surface
                border.color: theme.border
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: root.compact ? 16 : 20
                    spacing: root.compact ? 8 : 16
                    RowLayout {
                        Layout.fillWidth: true
                        SectionHeading {
                            number: "03"
                            title: "File queue"
                        }
                        Item {
                            Layout.fillWidth: true
                        }
                        Caption {
                            text: queueView.count + (queueView.count === 1 ? " file" : " files")
                            font.family: theme.monoFont
                        }
                    }
                    RowLayout {
                        visible: queueView.count > 0
                        Layout.fillWidth: true
                        Caption {
                            text: "Source file"
                            Layout.fillWidth: true
                        }
                        Caption {
                            text: "Status"
                            Layout.preferredWidth: 96
                        }
                    }
                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.minimumHeight: root.compact ? 80 : 120
                        ListView {
                            id: queueView
                            readonly property var selectedFile: currentItem
                            objectName: "queueView"
                            anchors.fill: parent
                            clip: true
                            spacing: 4
                            model: batchModel
                            currentIndex: -1
                            keyNavigationEnabled: true
                            activeFocusOnTab: count > 0
                            boundsBehavior: Flickable.StopAtBounds
                            ScrollBar.vertical: ScrollBar {
                                policy: ScrollBar.AsNeeded
                            }
                            delegate: ItemDelegate {
                                id: queueRow
                                required property int index
                                required property string fileName
                                required property string status
                                required property real progress
                                required property string errorMessage
                                readonly property string shortName: fileName.replace(/\\/g, "/").split("/").pop()
                                width: queueView.width - 12
                                height: 64
                                hoverEnabled: true
                                Accessible.name: shortName + ", " + theme.statusLabel(status)
                                Accessible.description: fileName
                                onClicked: {
                                    queueView.currentIndex = index;
                                    queueView.forceActiveFocus();
                                }
                                background: Rectangle {
                                    radius: theme.controlRadius
                                    color: queueRow.ListView.isCurrentItem ? theme.raised : queueRow.hovered ? theme.hover : "transparent"
                                    border.color: queueRow.ListView.isCurrentItem ? (queueView.activeFocus ? theme.accent : theme.border) : "transparent"
                                    Rectangle {
                                        width: 3
                                        height: 24
                                        anchors.left: parent.left
                                        anchors.verticalCenter: parent.verticalCenter
                                        radius: 1
                                        color: theme.accent
                                        visible: queueRow.ListView.isCurrentItem
                                    }
                                }
                                contentItem: RowLayout {
                                    spacing: 12
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 4
                                        Label {
                                            Layout.fillWidth: true
                                            text: queueRow.shortName
                                            textFormat: Text.PlainText
                                            color: theme.ink
                                            elide: Text.ElideMiddle
                                            font.weight: Font.Medium
                                        }
                                        Caption {
                                            Layout.fillWidth: true
                                            text: queueRow.fileName
                                            font.pixelSize: 12
                                            elide: Text.ElideMiddle
                                        }
                                    }
                                    Rectangle {
                                        Layout.preferredWidth: 96
                                        Layout.preferredHeight: 28
                                        radius: 6
                                        color: theme.statusGround(queueRow.status)
                                        Label {
                                            anchors.centerIn: parent
                                            text: theme.statusLabel(queueRow.status)
                                            font.pixelSize: 12
                                            color: theme.statusColor(queueRow.status)
                                        }
                                    }
                                }
                                PlainTip {
                                    objectName: "fileTooltip"
                                    visible: queueRow.hovered
                                    text: queueRow.fileName + (queueRow.errorMessage ? "\n\n" + queueRow.errorMessage : queueRow.status === "cancelled" ? "\n\n" + root.stoppedFileMessage : "")
                                    delay: 400
                                }
                            }
                        }
                        ColumnLayout {
                            anchors.centerIn: parent
                            width: Math.min(360, parent.width - 32)
                            spacing: 16
                            visible: queueView.count === 0
                            Row {
                                Layout.alignment: Qt.AlignHCenter
                                Layout.preferredHeight: 48
                                spacing: 5
                                Repeater {
                                    model: [12, 26, 42, 30, 48, 22, 36, 16, 28]
                                    Rectangle {
                                        required property int index
                                        required property int modelData
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 5
                                        height: modelData
                                        radius: 2
                                        color: index === 4 ? theme.accent : theme.border
                                    }
                                }
                            }
                            Label {
                                Layout.alignment: Qt.AlignHCenter
                                text: "No files in the queue"
                                font.pixelSize: 21
                                font.weight: Font.Medium
                                color: theme.ink
                            }
                            Label {
                                Layout.fillWidth: true
                                text: "Choose your folders and run a batch. Your WAV files and their results will appear here."
                                horizontalAlignment: Text.AlignHCenter
                                wrapMode: Text.WordWrap
                                lineHeight: 1.4
                                color: theme.secondary
                            }
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 1
                        color: theme.border
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Caption {
                            text: "File details"
                        }
                        Label {
                            objectName: "selectedFileName"
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: queueView.selectedFile ? queueView.selectedFile.shortName : "No file selected"
                            color: theme.ink
                            font.weight: Font.Medium
                            elide: Text.ElideMiddle
                        }
                        Label {
                            objectName: "selectedFileDetails"
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            Layout.maximumHeight: 72
                            text: queueView.selectedFile ? (queueView.selectedFile.errorMessage || (queueView.selectedFile.status === "cancelled" ? root.stoppedFileMessage : queueView.selectedFile.fileName)) : "Select a file to inspect its path or an error."
                            color: queueView.selectedFile && queueView.selectedFile.errorMessage ? theme.danger : theme.secondary
                            wrapMode: Text.WrapAnywhere
                            elide: Text.ElideRight
                            maximumLineCount: 3
                            font.pixelSize: 13
                            Accessible.description: queueView.selectedFile ? queueView.selectedFile.fileName : ""
                            PlainTip {
                                visible: detailsHover.hovered && queueView.currentIndex >= 0
                                text: queueView.selectedFile ? queueView.selectedFile.fileName : ""
                            }
                            HoverHandler {
                                id: detailsHover
                            }
                        }
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 16
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 8
                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        id: statusLine
                        objectName: "statusLine"
                        Layout.fillWidth: true
                        text: bridge.running ? (root.cancellationRequested ? "Stopping after the current file…" : "Processing your files…") : root.statusMessage
                        textFormat: Text.PlainText
                        color: root.hasError ? theme.danger : theme.secondary
                        font.pixelSize: 13
                        elide: Text.ElideRight
                        Accessible.name: text
                        PlainTip {
                            visible: statusHover.hovered
                            text: bridge.running ? (root.cancellationRequested ? "Stopping after the current file…" : "Processing your files…") : root.statusMessage
                        }
                        HoverHandler {
                            id: statusHover
                        }
                    }
                    Caption {
                        objectName: "batchCount"
                        text: root.stopped ? "Stopped" : root.totalDone + " / " + root.totalCount
                        font.family: theme.monoFont
                    }
                }
                ProgressBar {
                    Layout.fillWidth: true
                    from: 0
                    to: Math.max(1, root.totalCount)
                    value: root.totalDone
                    Accessible.name: "Batch progress"
                    background: Rectangle {
                        implicitHeight: 4
                        color: theme.border
                        radius: 2
                    }
                    contentItem: Item {
                        implicitHeight: 4
                        Rectangle {
                            width: parent.width * (root.totalCount > 0 ? root.totalDone / root.totalCount : 0)
                            height: parent.height
                            radius: 2
                            color: root.stopped ? theme.border : theme.accent
                        }
                    }
                }
            }
            ActionButton {
                id: cancelButton
                objectName: "cancelButton"
                text: root.cancellationRequested ? "Stopping…" : "Cancel"
                enabled: bridge.running && !root.cancellationRequested
                onClicked: {
                    root.cancellationRequested = true;
                    bridge.cancel();
                }
            }
            ActionButton {
                id: startButton
                objectName: "startButton"
                primary: true
                implicitWidth: 156
                text: bridge.running ? "Processing…" : dryRunBox.checked ? "Run dry batch" : "Run batch"
                enabled: !bridge.running
                onClicked: {
                    root.submitted = true;
                    if (root.inputMissing || root.outputMissing) {
                        root.hasError = true;
                        root.statusMessage = "Choose both folders before running a batch.";
                        if (root.inputMissing)
                            inputDirField.forceActiveFocus();
                        else
                            outputDirField.forceActiveFocus();
                        return;
                    }
                    root.hasError = false;
                    root.cancellationRequested = false;
                    root.stopped = false;
                    root.totalDone = 0;
                    root.totalCount = 0;
                    queueView.currentIndex = -1;
                    bridge.startBatch(inputDirField.text, outputDirField.text, operationBox.currentValue, -1.0, -45.0, recursiveBox.checked, dryRunBox.checked);
                }
            }
        }
    }
}
