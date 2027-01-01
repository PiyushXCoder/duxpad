// The Google Drive part of the settings page.
import QtQuick
import qs.Common
import qs.DCommon.Widgets
import qs.Modules.Settings.Widgets
import "../native"

SettingsCard {
    id: card
    title: "Google Drive backup"
    visible: Drive.running

    readonly property bool connected: !["unavailable", "off", "signingIn", "expired"].includes(Drive.state)
    property bool listing: false // the user asked for the list of backups

    function when(ms) {
        const d = new Date(ms);
        return d.toDateString() === new Date().toDateString() ? "today at " + d.toLocaleTimeString(Qt.locale(), Locale.ShortFormat) : d.toLocaleString(Qt.locale(), Locale.ShortFormat);
    }
    function status() {
        switch (Drive.state) {
        case "unavailable":
            return "Not available in this build of Duxpad. The README explains how to add a Google client";
        case "off":
            return "Copies your notes and images to your own Google Drive. Duxpad can only see files it made there";
        case "signingIn":
            return "Finish signing in in your browser";
        case "expired":
            return "Not backing up";
        case "working":
            return Drive.pending > 0 ? "Backing up, " + Drive.pending + " to go" : "Backing up";
        case "restoring":
            return "Restoring notes";
        }
        return Drive.lastBackup > 0 ? "Last backup " + when(Drive.lastBackup) : "No backup yet";
    }

    Connections {
        target: Drive
        function onOpenPage(url) {
            Qt.openUrlExternally(url);
        }
    }

    SettingsRow {
        title: card.connected || Drive.state === "expired" ? Drive.account || "Google Drive" : "Google account"
        subtitle: card.status()

        Row {
            spacing: Theme.spacingS
            DButton {
                visible: Drive.state === "off" || Drive.state === "expired"
                text: Drive.state === "off" ? "Sign in" : "Sign in again"
                onClicked: Drive.connectAccount()
            }
            DButton {
                visible: Drive.state === "signingIn"
                text: "Cancel"
                variant: "tonal"
                onClicked: Drive.cancelConnect()
            }
            DButton {
                visible: card.connected
                enabled: Drive.state === "ready" || Drive.state === "waiting"
                text: "Back up now"
                variant: "tonal"
                onClicked: Drive.backUpNow()
            }
        }
    }
    SettingsNoteRow {
        visible: Drive.message !== ""
        text: Drive.message
    }
    SettingsNoteRow {
        visible: card.connected && !Drive.inKeyring
        noteIconName: "key"
        text: "No system keyring was found, so the Google sign-in is kept in a file only your user can read"
    }
    SettingsRow {
        visible: card.connected
        title: "Restore notes"
        subtitle: "Brings back notes and images missing on this computer. Nothing is overwritten: a note that differs comes back as a copy"

        DButton {
            text: "Choose backup"
            variant: "tonal"
            enabled: Drive.state !== "restoring"
            onClicked: {
                card.listing = true;
                Drive.findBackups();
            }
        }
    }
    SettingsNoteRow {
        visible: card.connected && card.listing && Drive.computers.length === 0 && Drive.message === ""
        noteIconName: "cloud"
        tint: Theme.surfaceVariantText
        tintBackground: "transparent"
        text: "No backups found yet"
    }
    Repeater {
        model: card.connected && card.listing ? Drive.computers : []
        SettingsRow {
            required property var modelData
            title: modelData.name + (modelData.here ? " (this computer)" : "")
            subtitle: "Since " + new Date(modelData.since).toLocaleDateString(Qt.locale(), Locale.ShortFormat)

            DButton {
                text: "Restore"
                enabled: Drive.state === "ready" || Drive.state === "working"
                onClicked: {
                    card.listing = false;
                    Drive.restore(modelData.id);
                }
            }
        }
    }
    SettingsRow {
        visible: card.connected || Drive.state === "expired"
        title: "Disconnect"
        subtitle: "Stops backing up and forgets the sign-in. The copies in your Drive stay there"

        DButton {
            text: "Disconnect"
            variant: "text"
            danger: true
            onClicked: {
                card.listing = false;
                Drive.disconnectAccount();
            }
        }
    }
}
