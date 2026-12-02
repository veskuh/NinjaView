pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtCore
import Kaakao

Item {
    id: panel

    required property var settings

    signal directorySelected(string name, string path, bool isPictures, bool isVideos, bool isSdCard)

    property bool blockNavigation: false

    readonly property alias currentIndex: sidebar.currentIndex
    readonly property alias sidebarModel: sidebarModel
    readonly property alias sidebar: sidebar

    function addFolder(path) {
        let newIdx = sidebarModel.addFolder(path)
        sidebar.currentIndex = newIdx
    }

    function ensureFolderInSidebar(localPath) {
        if (!localPath || localPath === "") return
        let normalize = function(p) {
            let s = String(p || "")
            if (s.startsWith("file://")) s = s.substring(7)
            while (s.length > 1 && s.endsWith("/")) s = s.substring(0, s.length - 1)
            return s
        }
        let targetNorm = normalize(localPath)
        for (let i = 0; i < sidebarModel.count; ++i) {
            let item = sidebarModel.get(i)
            if (item && item.path && normalize(item.path) === targetNorm) {
                return
            }
        }
        // Add without switching active selection away from the user's current view
        sidebarModel.addFolder(targetNorm)
    }

    function removeFolder(index) {
        sidebarModel.removeFolder(index)
        if (sidebar.currentIndex === index) {
            sidebar.currentIndex = 0
        }
    }

    function triggerFolderDialog() {
        folderDialog.open()
    }

    function triggerRemove(index) {
        if (index >= 0 && index < sidebarModel.count) {
            let item = sidebarModel.get(index)
            removeConfirmationDialog.targetIndex = index
            removeConfirmationDialog.folderName = item.name
            removeConfirmationDialog.open()
        }
    }

    function refreshSidebar() {
        panel.blockNavigation = true
        // Save current selection state
        let activePath = ""
        let activeName = ""
        let activeCategory = ""
        if (sidebar.currentIndex >= 0 && sidebar.currentIndex < sidebarModel.count) {
            let activeItem = sidebarModel.get(sidebar.currentIndex)
            activePath = activeItem.path || ""
            activeName = activeItem.name
            activeCategory = activeItem.category
        }

        // Reload
        sidebarModel.loadSidebar()

        // Restore selection index
        let newIndex = -1
        for (let i = 0; i < sidebarModel.count; ++i) {
            let item = sidebarModel.get(i)
            if (item.category === activeCategory && item.name === activeName && (item.path || "") === activePath) {
                newIndex = i
                break
            }
        }
        
        // Temporarily block current index change handler to prevent navigation triggers
        sidebar.currentIndex = newIndex
        panel.blockNavigation = false
    }

    Component.onCompleted: {
        sidebarModel.loadSidebar()
    }

    SidebarModel {
        id: sidebarModel
        settings: panel.settings
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Choose a folder to add to NinjaView")
        onAccepted: {
            panel.addFolder(selectedFolder.toString())
        }
    }

    KaakaoSheet {
        id: removeConfirmationDialog
        width: 400
        height: 170
        property int targetIndex: -1
        property string folderName: ""

        contentItem: Column {
            anchors.fill: parent
            anchors.margins: 16
            spacing: 12

            KaakaoLabel {
                text: qsTr("Remove Folder")
                font.weight: Font.Bold
                font.pixelSize: 14
                horizontalAlignment: Text.AlignHCenter
                width: parent.width
            }

            Row {
                width: parent.width
                spacing: 16
                
                Text {
                    text: "📁"
                    font.pixelSize: 36
                    verticalAlignment: Text.AlignTop
                }

                KaakaoLabel {
                    text: qsTr("Are you sure you want to remove \"%1\" from the sidebar?").arg(removeConfirmationDialog.folderName)
                    width: parent.width - 36 - 16
                    wrapMode: Text.WordWrap
                    verticalAlignment: Text.AlignTop
                    lineHeight: 1.15
                }
            }

            Item {
                width: 1
                height: 8
            }

            Row {
                anchors.right: parent.right
                spacing: 8
                
                KaakaoButton {
                    text: qsTr("Cancel")
                    onClicked: removeConfirmationDialog.close()
                }
                KaakaoButton {
                    text: qsTr("Remove")
                    highlighted: true
                    onClicked: {
                        if (removeConfirmationDialog.targetIndex >= 0) {
                            panel.removeFolder(removeConfirmationDialog.targetIndex)
                        }
                        removeConfirmationDialog.close()
                    }
                }
            }
        }
    }

    KaakaoMenu {
        id: sidebarContextMenu
        objectName: "sidebarContextMenu"
        property int targetIndex: -1
        
        KaakaoMenuItem {
            id: revealItem
            objectName: "revealItem"
            text: qsTr("Reveal in Finder")
            enabled: {
                if (sidebarContextMenu.targetIndex === 1) {
                    return volumeMonitor.sdCardPath !== ""
                }
                return true
            }
            onTriggered: {
                let index = sidebarContextMenu.targetIndex
                let item = sidebarModel.get(index)
                let path = ""
                if (index === 0) path = StandardPaths.writableLocation(StandardPaths.PicturesLocation)
                else if (index === 1) path = volumeMonitor.sdCardPath
                else path = item.path
                
                if (path !== "") fileActionService.showInFolder(path)
            }
        }
        
        MenuSeparator { }
        
        KaakaoMenuItem {
            id: removeItem
            objectName: "removeItem"
            text: qsTr("Remove Folder")
            enabled: {
                if (sidebarContextMenu.targetIndex < 0 || sidebarContextMenu.targetIndex >= sidebarModel.count) return false;
                let item = sidebarModel.get(sidebarContextMenu.targetIndex);
                return item.category === qsTr("Folders");
            }
            onTriggered: {
                let index = sidebarContextMenu.targetIndex
                panel.triggerRemove(index)
            }
        }
    }

    function handleDrop(url) {
        let path = url.toString()
        if (path.startsWith("file://")) {
            let extensions = [".jpg", ".jpeg", ".png", ".bmp", ".webp"]
            let lowerPath = path.toLowerCase()
            let isImage = false
            for (let ext of extensions) {
                if (lowerPath.endsWith(ext)) {
                    isImage = true
                    break
                }
            }

            if (isImage) {
                let parts = path.split("/")
                parts.pop() // remove filename
                path = parts.join("/")
            }
            
            panel.addFolder(path)
        }
    }

    KaakaoSidebar {
        id: sidebar
        objectName: "sidebar"
        anchors {
            top: parent.top
            left: parent.left
            right: parent.right
            bottom: statusBar.top
        }

        model: sidebarModel

        DropArea {
            anchors.fill: parent
            onDropped: (drop) => {
                if (drop.hasUrls) {
                    for (let url of drop.urls) {
                        panel.handleDrop(url)
                    }
                }
            }
        }

        onContextMenu: (index, pos) => {
            if (index < 0 || index >= sidebarModel.count) return
            let item = sidebarModel.get(index)
            if (item && item.category === qsTr("Folders")) {
                sidebarContextMenu.targetIndex = index
                sidebarContextMenu.popup(pos.x, pos.y)
            }
        }

        onCurrentIndexChanged: {
            if (panel.blockNavigation) return
            if (currentIndex < 0 || currentIndex >= sidebarModel.count) return
            
            let item = sidebarModel.get(currentIndex)
            let name = item.name
            let path = item.path || ""
            let isPictures = (name === qsTr("Pictures") || name === "Pictures")
            let isVideos = (name === qsTr("Videos") || name === "Videos")
            let isSdCard = (name === qsTr("SD Card") || name === "SD Card")
            
            panel.directorySelected(name, path, isPictures, isVideos, isSdCard)
        }
    }

    KaakaoStatusBar {
        id: statusBar
        objectName: "sidebarStatusBar"
        anchors {
            left: parent.left
            right: parent.right
            bottom: parent.bottom
        }
        height: 23
        leftPadding: 0
        rightPadding: 0
        spacing: 0
        border.width: 0
        color: Theme.sidebarBackground

        Rectangle {
            id: plusButton
            objectName: "plusButton"
            Layout.preferredWidth: 28
            Layout.preferredHeight: statusBar.height - 1
            Layout.alignment: Qt.AlignBottom
            color: plusMouse.pressed ? (Theme.isDarkMode ? "#55FFFFFF" : "#1A000000") :
                   plusMouse.containsMouse ? (Theme.isDarkMode ? "#33FFFFFF" : "#0D000000") : "transparent"
            
            Text {
                anchors.centerIn: parent
                text: "+"
                font.pixelSize: 16
                font.weight: Font.Light
                color: Theme.primaryText
            }
            
            MouseArea {
                id: plusMouse
                anchors.fill: parent
                hoverEnabled: true
                onClicked: panel.triggerFolderDialog()
                KaakaoToolTip { visible: plusMouse.containsMouse; text: qsTr("Add Folder") }
            }
        }

        Rectangle {
            Layout.preferredWidth: 1
            Layout.preferredHeight: statusBar.height - 1
            Layout.alignment: Qt.AlignBottom
            color: Theme.sidebarBorder
        }

        Rectangle {
            id: minusButton
            objectName: "minusButton"
            Layout.preferredWidth: 28
            Layout.preferredHeight: statusBar.height - 1
            Layout.alignment: Qt.AlignBottom
            readonly property bool isActive: {
                if (sidebar.currentIndex < 0 || sidebar.currentIndex >= sidebarModel.count) return false;
                let item = sidebarModel.get(sidebar.currentIndex);
                return item && item.category === qsTr("Folders");
            }
            opacity: isActive ? 1.0 : 0.4
            color: isActive && minusMouse.pressed ? (Theme.isDarkMode ? "#55FFFFFF" : "#1A000000") :
                   isActive && minusMouse.containsMouse ? (Theme.isDarkMode ? "#33FFFFFF" : "#0D000000") : "transparent"
            
            Text {
                anchors.centerIn: parent
                text: "−"
                font.pixelSize: 16
                font.weight: Font.Light
                color: Theme.primaryText
            }
            
            MouseArea {
                id: minusMouse
                anchors.fill: parent
                hoverEnabled: minusButton.isActive
                enabled: minusButton.isActive
                onClicked: {
                    if (minusButton.isActive) {
                        panel.triggerRemove(sidebar.currentIndex)
                    }
                }
                KaakaoToolTip { visible: minusMouse.containsMouse && minusButton.isActive; text: qsTr("Remove Folder") }
            }
        }

        Rectangle {
            Layout.preferredWidth: 1
            Layout.preferredHeight: statusBar.height - 1
            Layout.alignment: Qt.AlignBottom
            color: Theme.sidebarBorder
        }

        // Spacer to push everything to the left
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: statusBar.height - 1
            Layout.alignment: Qt.AlignBottom
        }
    }

    // Top separator line (separates sidebar list from status bar)
    Rectangle {
        id: sidebarFooterTopBorder
        anchors {
            top: statusBar.top
            left: statusBar.left
            right: statusBar.right
        }
        height: 1
        color: Theme.sidebarBorder
        z: 10
    }

    // Right separator line (aligns with sidebar's right border)
    Rectangle {
        id: sidebarFooterRightBorder
        anchors {
            top: statusBar.top
            bottom: statusBar.bottom
            right: statusBar.right
        }
        width: 1
        color: Theme.sidebarBorder
        z: 10
    }

    Connections {
        target: typeof exifDatabase !== 'undefined' ? exifDatabase : null
        function onTagsChanged() {
            panel.refreshSidebar()
        }
    }
}
