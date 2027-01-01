// Connects the note store to the Google Drive backup. The work is done in src/drive.cpp.
import QtQuick
import "../native"

QtObject {
    id: backup
    required property var store
    signal trouble(string message)
    signal notice(string message)

    property int _ticket: 0
    property Connections _notes: Connections {
        target: backup.store
        function onSaved() {
            Drive.noteSaved();
        }
    }
    property Connections _drive: Connections {
        target: Drive
        function onTrouble(message) {
            backup.trouble(message);
        }
        function onRestored(notes) {
            backup.store.adopt(notes);
        }
        function onRestoreFinished(notes, images, failed) {
            if (failed < 0)
                backup.trouble("Restoring stopped half way. What arrived is kept; restore again for the rest.");
            else if (failed > 0)
                backup.trouble("Restored " + notes + " notes and " + images + " images, but " + failed + " files could not be restored.");
            else
                backup.notice(notes || images ? "Restored " + notes + " notes and " + images + " images." : "Nothing was missing, so nothing was restored.");
        }
    }
    Component.onCompleted: _ticket = Drive.start(store.dataDir, store.stateDir)
    Component.onDestruction: Drive.stop(_ticket)
}
