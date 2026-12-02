pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Kaakao
import NinjaView

KaakaoSheet {
    id: root

    width: 480
    implicitHeight: contentCol.implicitHeight + 32

    property var settings: null
    property var targetPaths: []
    property string destinationDir: ""
    property int folderScheme: 0
    property int conflictPolicy: 0
    property bool deleteOriginals: false

    property bool running: false
    property bool finished: false
    property int progressCompleted: 0
    property int progressTotal: 0
    property string currentFileName: ""
    property string summaryText: ""
    property string errorText: ""
    property string lastCompletedDestination: ""

    signal browseDestinationRequested()
    signal importCompleted(string destinationDir, var deletedOriginals)

    function openForPaths(paths) {
        targetPaths = paths || []
        running = false
        finished = false
        deleteOriginals = false
        progressCompleted = 0
        progressTotal = targetPaths.length
        currentFileName = ""
        summaryText = ""
        errorText = ""
        lastCompletedDestination = ""

        if (settings) {
            destinationDir = settings.lastImportDestination || ""
            folderScheme = settings.importFolderScheme !== undefined ? settings.importFolderScheme : 0
            conflictPolicy = settings.importConflictPolicy !== undefined ? settings.importConflictPolicy : 0
        }
        if (destinationDir === "" && typeof fileImportService !== "undefined" && fileImportService) {
            destinationDir = fileImportService.defaultPicturesPath()
        }

        schemeCombo.currentIndex = folderScheme
        conflictCombo.currentIndex = conflictPolicy
        root.open()
    }

    function startImport() {
        if (running || targetPaths.length === 0) return
        let dest = destinationField.text.trim()
        if (dest === "") {
            errorText = qsTr("Please select a destination folder.")
            return
        }

        destinationDir = dest
        folderScheme = schemeCombo.currentIndex
        conflictPolicy = conflictCombo.currentIndex

        if (settings) {
            settings.lastImportDestination = destinationDir
            settings.importFolderScheme = folderScheme
            settings.importConflictPolicy = conflictPolicy
        }

        running = true
        finished = false
        errorText = ""
        progressCompleted = 0
        progressTotal = targetPaths.length
        currentFileName = ""

        if (typeof fileImportService !== "undefined" && fileImportService) {
            fileImportService.importFiles(targetPaths, destinationDir, folderScheme, conflictPolicy, deleteOriginals)
        }
    }

    Connections {
        target: typeof fileImportService !== "undefined" ? fileImportService : null

        function onImportProgress(completed, total, currentFile) {
            if (!root.running) return
            root.progressCompleted = completed
            root.progressTotal = total
            root.currentFileName = currentFile
        }

        function onImportFinished(importedCount, skippedCount, failedCount, destinationDir, cancelled, deletedOriginals, errorMessage) {
            if (!root.running) return
            root.running = false
            root.finished = true
            root.lastCompletedDestination = destinationDir

            let parts = []
            parts.push(qsTr("Imported: %1").arg(importedCount))
            if (skippedCount > 0) parts.push(qsTr("Skipped: %1").arg(skippedCount))
            if (failedCount > 0) parts.push(qsTr("Failed: %1").arg(failedCount))

            if (cancelled) {
                root.summaryText = qsTr("Import cancelled. %1").arg(parts.join(", "))
            } else {
                root.summaryText = parts.join(", ")
            }
            root.errorText = errorMessage || ""

            if (importedCount > 0 || (deletedOriginals && deletedOriginals.length > 0)) {
                root.importCompleted(destinationDir, deletedOriginals)
            }
        }
    }

    contentItem: ColumnLayout {
        id: contentCol
        anchors.fill: parent
        anchors.margins: 16
        spacing: 12

        KaakaoLabel {
            text: qsTr("Import to Folder")
            font.weight: Font.Bold
            font.pixelSize: 14
            Layout.fillWidth: true
        }

        KaakaoLabel {
            objectName: "importSourceSummaryLabel"
            text: root.targetPaths.length === 1
                  ? qsTr("Import 1 item to a local folder.")
                  : qsTr("Import %1 items to a local folder.").arg(root.targetPaths.length)
            Layout.fillWidth: true
            visible: !root.running && !root.finished
        }

        // Destination folder row
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            visible: !root.running && !root.finished

            KaakaoLabel {
                text: qsTr("Destination:")
                Layout.preferredWidth: 100
            }

            KaakaoTextField {
                id: destinationField
                objectName: "importDestinationField"
                Layout.fillWidth: true
                text: root.destinationDir
                onTextEdited: {
                    root.destinationDir = text
                    root.errorText = ""
                }
            }

            KaakaoButton {
                objectName: "importBrowseButton"
                text: qsTr("Browse…")
                onClicked: root.browseDestinationRequested()
            }
        }

        // Subfolder organization row
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            visible: !root.running && !root.finished

            KaakaoLabel {
                text: qsTr("Subfolders:")
                Layout.preferredWidth: 100
            }

            KaakaoComboBox {
                id: schemeCombo
                objectName: "importSchemeCombo"
                Layout.fillWidth: true
                model: [
                    qsTr("None (Flat)"),
                    qsTr("By Date (YYYY-MM-DD)"),
                    qsTr("By Year / Month (YYYY/MM)")
                ]
            }
        }

        // Duplicate handling row
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            visible: !root.running && !root.finished

            KaakaoLabel {
                text: qsTr("Duplicates:")
                Layout.preferredWidth: 100
            }

            KaakaoComboBox {
                id: conflictCombo
                objectName: "importConflictCombo"
                Layout.fillWidth: true
                model: [
                    qsTr("Skip existing"),
                    qsTr("Keep both (rename)"),
                    qsTr("Overwrite")
                ]
            }
        }

        // Delete originals checkbox (always off by default)
        KaakaoCheckBox {
            id: deleteOriginalsCheckBox
            objectName: "importDeleteOriginalsCheckBox"
            text: qsTr("Delete originals after import")
            checked: root.deleteOriginals
            onToggled: root.deleteOriginals = checked
            visible: !root.running && !root.finished
        }

        // Progress UI
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6
            visible: root.running

            KaakaoLabel {
                text: qsTr("Importing %1 of %2…").arg(root.progressCompleted).arg(root.progressTotal)
                Layout.fillWidth: true
            }

            KaakaoProgressBar {
                Layout.fillWidth: true
                from: 0
                to: Math.max(1, root.progressTotal)
                value: root.progressCompleted
            }

            KaakaoLabel {
                text: root.currentFileName
                role: KaakaoLabel.Small
                elide: Text.ElideMiddle
                Layout.fillWidth: true
            }
        }

        // Completion UI
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6
            visible: root.finished

            KaakaoLabel {
                objectName: "importSummaryLabel"
                text: root.summaryText
                font.weight: Font.Medium
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
            }

            KaakaoLabel {
                text: root.lastCompletedDestination
                role: KaakaoLabel.Small
                elide: Text.ElideMiddle
                Layout.fillWidth: true
                visible: root.lastCompletedDestination !== ""
            }
        }

        // Error message
        KaakaoLabel {
            text: root.errorText
            color: "#D32F2F"
            font.pixelSize: 11
            visible: root.errorText !== ""
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
        }

        // Action buttons
        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            KaakaoButton {
                text: Qt.platform.os === "osx" ? qsTr("Reveal in Finder") : qsTr("Show in File Manager")
                visible: root.finished && root.lastCompletedDestination !== ""
                onClicked: {
                    if (typeof fileActionService !== "undefined" && fileActionService) {
                        fileActionService.showInFolder(root.lastCompletedDestination)
                    }
                }
            }

            Item { Layout.fillWidth: true }

            KaakaoButton {
                objectName: "importCancelButton"
                text: qsTr("Cancel")
                visible: !root.finished
                onClicked: {
                    if (root.running && typeof fileImportService !== "undefined" && fileImportService) {
                        fileImportService.cancelImport()
                    } else {
                        root.close()
                    }
                }
            }

            KaakaoButton {
                objectName: "importConfirmButton"
                text: qsTr("Import")
                highlighted: true
                visible: !root.running && !root.finished
                enabled: root.targetPaths.length > 0 && destinationField.text.trim().length > 0
                onClicked: root.startImport()
            }

            KaakaoButton {
                objectName: "importDoneButton"
                text: qsTr("Done")
                highlighted: true
                visible: root.finished
                onClicked: root.close()
            }
        }
    }
}
